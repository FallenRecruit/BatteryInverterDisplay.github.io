// NetManager.cpp
#include "NetManager.h"
#include "CaptiveDns.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"

namespace {

const char* TAG_NET = "net";

const uint32_t CONNECT_TIMEOUT_MS = 20000;
const int64_t  AP_RETRY_US        = 180LL * 1000 * 1000;   // how often setup mode retries the saved network
const int64_t  RETRY_US           = 5 * 1000 * 1000;
const int64_t  SCAN_TIMEOUT_US    = 15 * 1000 * 1000;
const EventBits_t BIT_CONNECTED   = 1 << 0;

enum ScanPhase : uint8_t { PHASE_IDLE, PHASE_RUNNING, PHASE_READY };

portMUX_TYPE s_infoMux = portMUX_INITIALIZER_UNLOCKED;
NetInfo      s_info = {NET_CONNECTING, false, "", "--"};   // protected by s_infoMux

EventGroupHandle_t s_events;
SemaphoreHandle_t  s_scanMutex;
ScanPhase          s_scanPhase = PHASE_IDLE;              // these four: s_scanMutex
int64_t            s_scanStarted = 0;
NetNetwork         s_scanResults[NET_SCAN_MAX];
int                s_scanCount = 0;

wifi_config_t s_staConfig;
char          s_savedSsid[33] = "";                      // empty: stay in setup mode
bool          s_apEnabled = true;                        // false: the setup network never starts
volatile bool s_stationWanted = false;                   // false stops all reconnecting

void updateInfo(NetMode mode, bool connected, const char* ip) {
    portENTER_CRITICAL(&s_infoMux);
    s_info.mode = mode;
    s_info.connected = connected;
    strlcpy(s_info.ip, ip, sizeof(s_info.ip));
    portEXIT_CRITICAL(&s_infoMux);
}

void setSsid(const char* ssid) {
    portENTER_CRITICAL(&s_infoMux);
    strlcpy(s_info.ssid, ssid, sizeof(s_info.ssid));
    portEXIT_CRITICAL(&s_infoMux);
}

// Runs in the event task
void storeScanResults() {
    static wifi_ap_record_t records[NET_SCAN_MAX];        // static: too big for this stack
    uint16_t count = NET_SCAN_MAX;
    if (esp_wifi_scan_get_ap_records(&count, records) != ESP_OK) count = 0;

    xSemaphoreTake(s_scanMutex, portMAX_DELAY);
    s_scanCount = 0;
    for (int i = 0; i < count; i++) {
        const char* ssid = (const char*)records[i].ssid;
        if (ssid[0] == '\0') continue;                    // hidden network
        bool seen = false;                                // one name, several access points
        for (int j = 0; j < s_scanCount; j++) {
            if (strcmp(s_scanResults[j].ssid, ssid) == 0) seen = true;
        }
        if (seen) continue;
        NetNetwork& n = s_scanResults[s_scanCount++];
        strlcpy(n.ssid, ssid, sizeof(n.ssid));
        n.rssi = records[i].rssi;
        n.open = records[i].authmode == WIFI_AUTH_OPEN;
    }
    s_scanPhase = PHASE_READY;
    xSemaphoreGive(s_scanMutex);
}

void onEvent(void*, esp_event_base_t base, int32_t id, void* data) {
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        if (!s_stationWanted) return;
        ip_event_got_ip_t* got = (ip_event_got_ip_t*)data;
        char ip[16];
        snprintf(ip, sizeof(ip), IPSTR, IP2STR(&got->ip_info.ip));
        updateInfo(NET_STA, true, ip);
        xEventGroupSetBits(s_events, BIT_CONNECTED);
        ESP_LOGI(TAG_NET, "Connected, IP %s", ip);
    } else if (id == WIFI_EVENT_STA_CONNECTED) {
        const wifi_event_sta_connected_t* c = (const wifi_event_sta_connected_t*)data;
        ESP_LOGI(TAG_NET, "Joined access point %02x:%02x:%02x:%02x:%02x:%02x on channel %u",
                 c->bssid[0], c->bssid[1], c->bssid[2], c->bssid[3], c->bssid[4], c->bssid[5], (unsigned)c->channel);
    } else if (id == WIFI_EVENT_STA_DISCONNECTED && s_stationWanted) {
        const wifi_event_sta_disconnected_t* d = (const wifi_event_sta_disconnected_t*)data;
        xEventGroupClearBits(s_events, BIT_CONNECTED);
        NetInfo info;
        netGetInfo(info);
        bool wasUp = info.connected;
        updateInfo(info.mode, false, "--");
        if (wasUp) {
            // An established link dropped (the router moved us, or the signal faded): join again at once,
            // rather than waiting for the slow retry loop. The scan then picks the strongest access point.
            ESP_LOGW(TAG_NET, "Connection lost from %02x:%02x:%02x:%02x:%02x:%02x (reason %u, signal %d dBm), joining again",
                     d->bssid[0], d->bssid[1], d->bssid[2], d->bssid[3], d->bssid[4], d->bssid[5],
                     (unsigned)d->reason, (int)d->rssi);
            esp_wifi_connect();
        }
    } else if (id == WIFI_EVENT_SCAN_DONE) {
        storeScanResults();
    }
}

void initWifi() {
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t* sta = esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();                   // default AP address is 192.168.4.1
    ESP_ERROR_CHECK(esp_netif_set_hostname(sta, "inverter-display"));

    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&config));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));   // credentials live in Settings
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onEvent, nullptr, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onEvent, nullptr, nullptr));
}

bool startStation() {
    s_stationWanted = true;
    return esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK
        && esp_wifi_set_config(WIFI_IF_STA, &s_staConfig) == ESP_OK
        && esp_wifi_start() == ESP_OK
        && esp_wifi_set_ps(WIFI_PS_NONE) == ESP_OK;   // mains powered; power save delays replies
}

void startAp() {
    s_stationWanted = false;                              // retries would move the AP off its channel
    esp_wifi_stop();                                      // harmless if never started

    wifi_config_t config = {};
    strlcpy((char*)config.ap.ssid, NET_AP_SSID, sizeof(config.ap.ssid));
    strlcpy((char*)config.ap.password, NET_AP_PASSWORD, sizeof(config.ap.password));
    config.ap.ssid_len = strlen(NET_AP_SSID);
    config.ap.channel = 1;
    config.ap.max_connection = 4;
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;

    // APSTA: the station side stays idle but is needed for scanning
    bool ok = esp_wifi_set_mode(WIFI_MODE_APSTA) == ESP_OK
           && esp_wifi_set_config(WIFI_IF_AP, &config) == ESP_OK
           && esp_wifi_start() == ESP_OK;

    setSsid(NET_AP_SSID);
    updateInfo(NET_AP, false, ok ? NET_AP_IP_TEXT : "--");
    ESP_LOGI(TAG_NET, "Setup AP %s", ok ? "started" : "FAILED");
    if (ok && !captiveDnsStart()) ESP_LOGE(TAG_NET, "Captive DNS failed to start");
}

// Setup network off and nothing to join: WiFi stays on (in station mode) only so scans work
void startIdleStation() {
    s_stationWanted = false;
    bool ok = esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK && esp_wifi_start() == ESP_OK;
    updateInfo(NET_OFF, false, "--");
    ESP_LOGI(TAG_NET, "No network saved and the setup network is off: %s", ok ? "WiFi idle" : "WiFi FAILED");
}

// Waits for the first connection, retrying every few seconds
bool connectFirstTime() {
    if (!startStation()) return false;
    int64_t start = esp_timer_get_time();
    while (esp_timer_get_time() - start < (int64_t)CONNECT_TIMEOUT_MS * 1000) {
        esp_wifi_connect();                               // returns an error if already trying
        EventBits_t bits = xEventGroupWaitBits(s_events, BIT_CONNECTED, pdFALSE, pdTRUE,
                                               pdMS_TO_TICKS(5000));
        if (bits & BIT_CONNECTED) return true;
    }
    return false;
}

// If the station list cannot be read, assume somebody is there
bool setupNetworkInUse() {
    wifi_sta_list_t stations = {};
    return esp_wifi_ap_get_sta_list(&stations) != ESP_OK || stations.num > 0;
}

// Setup mode with a saved network: the router may only have been slow to start, so try it
// again now and then. Never while a device is on the setup network, and only after it has
// been free for the whole interval. Returns once connected.
void retryFromSetupMode() {
    int64_t quietSince = esp_timer_get_time();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (setupNetworkInUse()) {
            quietSince = esp_timer_get_time();
            continue;
        }
        if (esp_timer_get_time() - quietSince < AP_RETRY_US) continue;

        ESP_LOGI(TAG_NET, "Trying the saved network again");
        esp_wifi_stop();
        xEventGroupClearBits(s_events, BIT_CONNECTED);
        setSsid(s_savedSsid);
        updateInfo(NET_CONNECTING, false, "--");
        if (connectFirstTime()) return;
        startAp();
        quietSince = esp_timer_get_time();
    }
}

void netTask(void*) {
    bool haveNetwork = s_savedSsid[0] != '\0';
    if (!haveNetwork || !connectFirstTime()) {
        if (s_apEnabled) {
            startAp();
            if (!haveNetwork) vTaskDelete(nullptr);
            retryFromSetupMode();
        } else if (!haveNetwork) {
            startIdleStation();
            vTaskDelete(nullptr);
        }
        // otherwise the saved network did not answer: keep trying below, and never open the AP
    }
    int64_t lastRetry = 0;
    for (;;) {                                            // reconnect if the link drops
        vTaskDelay(pdMS_TO_TICKS(500));
        if (xEventGroupGetBits(s_events) & BIT_CONNECTED) continue;
        if (esp_timer_get_time() - lastRetry >= RETRY_US) {
            lastRetry = esp_timer_get_time();
            esp_wifi_connect();
        }
    }
}

}  // namespace

void netBegin(const Settings& s) {
    // These fields are fixed-size and need no terminator when completely full
    memset(&s_staConfig, 0, sizeof(s_staConfig));
    memcpy(s_staConfig.sta.ssid, s.wifiSsid, strnlen(s.wifiSsid, sizeof(s_staConfig.sta.ssid)));
    memcpy(s_staConfig.sta.password, s.wifiPass, strnlen(s.wifiPass, sizeof(s_staConfig.sta.password)));
    // Several access points may share one network name. The default "fast scan" joins the FIRST one it finds,
    // which can be the far one; scanning every channel and sorting by signal joins the strongest.
    s_staConfig.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    s_staConfig.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    strlcpy(s_savedSsid, s.wifiSsid, sizeof(s_savedSsid));
    s_apEnabled = s.apEnabled != 0;
    setSsid(s_savedSsid);

    s_events = xEventGroupCreate();
    s_scanMutex = xSemaphoreCreateMutex();
    configASSERT(s_events && s_scanMutex);
    initWifi();                                           // done here so sockets work on return
    BaseType_t created = xTaskCreatePinnedToCore(netTask, "net", 4 * 1024, nullptr, 3, nullptr, 0);
    configASSERT(created == pdPASS);
}

void netGetInfo(NetInfo& out) {
    portENTER_CRITICAL(&s_infoMux);
    out = s_info;
    portEXIT_CRITICAL(&s_infoMux);
}

NetScanState netScan(NetNetwork* out, int& count) {
    count = 0;
    NetScanState state = NET_SCAN_RUNNING;
    xSemaphoreTake(s_scanMutex, portMAX_DELAY);
    if (s_scanPhase == PHASE_READY) {
        memcpy(out, s_scanResults, sizeof(NetNetwork) * s_scanCount);
        count = s_scanCount;
        s_scanPhase = PHASE_IDLE;                         // next call starts a fresh scan
        state = NET_SCAN_DONE;
    } else if (s_scanPhase == PHASE_RUNNING) {
        if (esp_timer_get_time() - s_scanStarted > SCAN_TIMEOUT_US) {
            s_scanPhase = PHASE_IDLE;
            state = NET_SCAN_FAILED;
        }
    } else if (esp_wifi_scan_start(nullptr, false) == ESP_OK) {
        s_scanPhase = PHASE_RUNNING;
        s_scanStarted = esp_timer_get_time();
    } else {
        state = NET_SCAN_FAILED;
    }
    xSemaphoreGive(s_scanMutex);
    return state;
}
