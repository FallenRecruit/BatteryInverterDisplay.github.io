// WifiTest.cpp - all WiFi and NVS work runs in its own task on core 0
#include "WifiTest.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"

namespace {

const char* TAG_WIFI = "wifi_test";
const char* NVS_NAMESPACE = "stage1";
const int64_t RETRY_US = 5 * 1000 * 1000;
const int FLASH_WRITE_COUNT = 20;

enum Mode : uint8_t { MODE_OFF = 0, MODE_AP = 1, MODE_HOME = 2 };

struct Message {
    WifiTestCommand command;
    char ssid[33];
    char pass[65];
};

QueueHandle_t  s_queue;
portMUX_TYPE   s_statusMux = portMUX_INITIALIZER_UNLOCKED;
WifiTestStatus s_status = {"WiFi: off", "", ""};   // protected by s_statusMux

volatile Mode s_mode = MODE_OFF;
volatile bool s_retryWanted = false;
bool s_initialised = false;
bool s_started = false;
char s_ssid[33] = "";
char s_pass[65] = "";

void setText(char* field, size_t size, const char* text) {
    portENTER_CRITICAL(&s_statusMux);
    strlcpy(field, text, size);
    portEXIT_CRITICAL(&s_statusMux);
}
void setState(const char* text) {
    setText(s_status.state, sizeof(s_status.state), text);
    ESP_LOGI(TAG_WIFI, "%s", text);
}
void setEvent(const char* text) {
    setText(s_status.event, sizeof(s_status.event), text);
    ESP_LOGI(TAG_WIFI, "%s", text);
}

bool ok(esp_err_t err, const char* what) {
    if (err == ESP_OK) return true;
    char buf[96];
    snprintf(buf, sizeof(buf), "%s failed: %s", what, esp_err_to_name(err));
    setEvent(buf);
    return false;
}

// ---- NVS -------------------------------------------------------------------

void loadSettings() {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return;   // nothing saved yet
    uint8_t mode = MODE_OFF;
    size_t ssidLen = sizeof(s_ssid), passLen = sizeof(s_pass);
    nvs_get_u8(h, "mode", &mode);
    nvs_get_str(h, "ssid", s_ssid, &ssidLen);
    nvs_get_str(h, "pass", s_pass, &passLen);
    nvs_close(h);
    s_mode = mode <= MODE_HOME ? (Mode)mode : MODE_OFF;
    setText(s_status.savedSsid, sizeof(s_status.savedSsid), s_ssid);
}

void saveSettings() {
    nvs_handle_t h;
    if (!ok(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h), "Open settings")) return;
    nvs_set_u8(h, "mode", s_mode);
    nvs_set_str(h, "ssid", s_ssid);
    nvs_set_str(h, "pass", s_pass);
    ok(nvs_commit(h), "Save settings");
    nvs_close(h);
}

void runFlashWrites() {
    nvs_handle_t h;
    if (!ok(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h), "Open settings")) return;
    uint32_t total = 0;
    nvs_get_u32(h, "writes", &total);
    setEvent("Writing to flash...");
    bool good = true;
    for (int i = 0; i < FLASH_WRITE_COUNT && good; i++) {
        good = ok(nvs_set_u32(h, "writes", ++total), "Flash write") && ok(nvs_commit(h), "Flash commit");
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    nvs_close(h);
    if (!good) return;
    char buf[96];
    snprintf(buf, sizeof(buf), "Flash writes done (%u total)", (unsigned)total);
    setEvent(buf);
}

// ---- WiFi ------------------------------------------------------------------

void onWifiEvent(void*, esp_event_base_t base, int32_t id, void* data) {
    char buf[96];
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* got = (ip_event_got_ip_t*)data;
        snprintf(buf, sizeof(buf), "WiFi: connected, IP " IPSTR, IP2STR(&got->ip_info.ip));
        s_retryWanted = false;
        setState(buf);
    } else if (id == WIFI_EVENT_STA_START && s_mode == MODE_HOME) {
        ok(esp_wifi_connect(), "Connect");
    } else if (id == WIFI_EVENT_STA_DISCONNECTED && s_mode == MODE_HOME) {
        s_retryWanted = true;
        setState("WiFi: not connected, retrying");
    } else if (id == WIFI_EVENT_AP_STACONNECTED) {
        setEvent("A device joined the setup network");
    } else if (id == WIFI_EVENT_AP_STADISCONNECTED) {
        setEvent("A device left the setup network");
    } else if (id == WIFI_EVENT_SCAN_DONE) {
        uint16_t count = 0;
        esp_wifi_scan_get_ap_num(&count);
        esp_wifi_clear_ap_list();                  // only the count is needed; frees the results
        snprintf(buf, sizeof(buf), "Scan done: %u networks", count);
        setEvent(buf);
    }
}

void initWifiOnce() {
    if (s_initialised) return;
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&config));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));   // we store credentials ourselves
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onWifiEvent, nullptr, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onWifiEvent, nullptr, nullptr));
    s_initialised = true;
}

void stopWifi() {
    s_retryWanted = false;
    if (!s_started) return;
    ok(esp_wifi_stop(), "Stop WiFi");
    s_started = false;
}

void startAp() {
    wifi_config_t config = {};
    strlcpy((char*)config.ap.ssid, TEST_AP_SSID, sizeof(config.ap.ssid));
    strlcpy((char*)config.ap.password, TEST_AP_PASSWORD, sizeof(config.ap.password));
    config.ap.ssid_len = strlen(TEST_AP_SSID);
    config.ap.channel = 1;
    config.ap.max_connection = 4;
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;

    // APSTA so that scanning works while the access point is up
    if (!ok(esp_wifi_set_mode(WIFI_MODE_APSTA), "Set mode")) return;
    if (!ok(esp_wifi_set_config(WIFI_IF_AP, &config), "AP config")) return;
    if (!ok(esp_wifi_start(), "Start AP")) return;
    s_started = true;
    setState("WiFi: setup network " TEST_AP_SSID " (password " TEST_AP_PASSWORD ")");
}

void startHome() {
    wifi_config_t config = {};
    // These fields are fixed-size and need no terminator when completely full
    memcpy(config.sta.ssid, s_ssid, strnlen(s_ssid, sizeof(config.sta.ssid)));
    memcpy(config.sta.password, s_pass, strnlen(s_pass, sizeof(config.sta.password)));

    if (!ok(esp_wifi_set_mode(WIFI_MODE_STA), "Set mode")) return;
    if (!ok(esp_wifi_set_config(WIFI_IF_STA, &config), "WiFi config")) return;
    setState("WiFi: connecting to home network");
    if (!ok(esp_wifi_start(), "Start WiFi")) return;
    s_started = true;
}

void applyMode(Mode mode) {
    s_mode = MODE_OFF;                  // stops event handlers reacting during the change
    stopWifi();
    s_mode = mode;
    if (mode == MODE_OFF) {
        setState("WiFi: off");
        return;
    }
    initWifiOnce();
    if (mode == MODE_AP) startAp();
    else                 startHome();
}

void changeMode(Mode mode) {
    setEvent("");
    applyMode(mode);
    saveSettings();                     // the same mode is restored at the next boot
}

void useNewNetwork(const Message& m) {
    bool sameNetwork = strcmp(m.ssid, s_ssid) == 0;
    if (m.pass[0] != '\0' || !sameNetwork) strlcpy(s_pass, m.pass, sizeof(s_pass));
    strlcpy(s_ssid, m.ssid, sizeof(s_ssid));
    setText(s_status.savedSsid, sizeof(s_status.savedSsid), s_ssid);
    changeMode(MODE_HOME);
}

void handle(const Message& m) {
    switch (m.command) {
        case CMD_WIFI_OFF:     changeMode(MODE_OFF); break;
        case CMD_SETUP_AP:     changeMode(MODE_AP); break;
        case CMD_HOME_WIFI:
            if (s_ssid[0] == '\0') setEvent("Enter a network name, then press Connect");
            else changeMode(MODE_HOME);
            break;
        case CMD_NEW_NETWORK:
            if (m.ssid[0] == '\0') setEvent("Enter a network name first");
            else useNewNetwork(m);
            break;
        case CMD_SCAN:
            if (!s_started) setEvent("Turn WiFi on before scanning");
            else if (ok(esp_wifi_scan_start(nullptr, false), "Scan")) setEvent("Scanning...");
            break;
        case CMD_FLASH_WRITES: runFlashWrites(); break;
    }
}

void wifiTask(void*) {
    loadSettings();
    if (s_mode != MODE_OFF) applyMode(s_mode);

    int64_t lastRetry = 0;
    Message m;
    for (;;) {
        if (xQueueReceive(s_queue, &m, pdMS_TO_TICKS(500)) == pdTRUE) handle(m);
        if (s_retryWanted && esp_timer_get_time() - lastRetry >= RETRY_US) {
            lastRetry = esp_timer_get_time();
            s_retryWanted = false;
            ok(esp_wifi_connect(), "Reconnect");
        }
    }
}

}  // namespace

void wifiTestStart() {
    s_queue = xQueueCreate(4, sizeof(Message));
    configASSERT(s_queue);
    BaseType_t created = xTaskCreatePinnedToCore(wifiTask, "wifi_test", 6 * 1024, nullptr, 3, nullptr, 0);
    configASSERT(created == pdPASS);
}

void wifiTestSend(WifiTestCommand command, const char* ssid, const char* pass) {
    Message m = {};
    m.command = command;
    strlcpy(m.ssid, ssid, sizeof(m.ssid));
    strlcpy(m.pass, pass, sizeof(m.pass));
    if (xQueueSend(s_queue, &m, 0) != pdTRUE) setEvent("Busy, try again");
}

void wifiTestGetStatus(WifiTestStatus& out) {
    portENTER_CRITICAL(&s_statusMux);
    out = s_status;
    portEXIT_CRITICAL(&s_statusMux);
}
