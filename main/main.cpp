// main.cpp - start-up order and periodic memory log
#include "Board.h"
#include "Clock.h"
#include "NetManager.h"
#include "OtaOnline.h"
#include "OtaUI.h"
#include "OtaUpdate.h"
#include "PollTask.h"
#include "Settings.h"
#include "UI.h"
#include "WebConfig.h"

#include <string.h>
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#if !CONFIG_SPIRAM_XIP_FROM_PSRAM || CONFIG_ESP32S3_DATA_CACHE_LINE_SIZE != 64 || !CONFIG_LCD_RGB_RESTART_IN_VSYNC
#error "Screen stability settings are missing: delete sdkconfig and rebuild from sdkconfig.defaults"
#endif

static const char* TAG_MAIN = "main";

static void initNvs() {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

static void logData() {
    InverterData d;
    pollTaskGetData(d);
    char remaining[16];
    formatTimeRemaining(remaining, sizeof(remaining), d.hoursToFullOrEmpty);
    ESP_LOGI(TAG_MAIN, "Data '%s': solar %.2f load %.2f grid %.2f batt %.2f kW, SoC %.1f%%, time %s",
             d.status, d.solarKw, d.loadKw, d.gridKw, d.batteryKw, d.socPct, remaining);
}

static void loadSettings() {
    bool good = settingsLoad();
    ESP_LOGI(TAG_MAIN, "Settings: %s, device '%s', inverter %s, poll %us, battery %.1f kWh",
             good ? "loaded" : "NVS FAILED, using defaults", g_settings.deviceName,
             inverterTypeName(g_settings.inverterType), (unsigned)g_settings.pollSeconds,
             g_settings.batteryCapacityKwh);
}

// One-time move of the network saved by the stage 1-3 test code into Settings.
// The old copy is erased only after the new one is saved. Nothing is logged but the outcome.
static void migrateTestWifi() {
    nvs_handle_t h;
    if (nvs_open("stage1", NVS_READWRITE, &h) != ESP_OK) return;

    uint8_t mode = 0;
    char ssid[sizeof(g_settings.wifiSsid)] = "";
    char pass[sizeof(g_settings.wifiPass)] = "";
    size_t ssidSize = sizeof(ssid), passSize = sizeof(pass);
    bool usedHomeWifi = nvs_get_u8(h, "mode", &mode) == ESP_OK && mode == 2
                     && nvs_get_str(h, "ssid", ssid, &ssidSize) == ESP_OK && ssid[0] != '\0'
                     && nvs_get_str(h, "pass", pass, &passSize) == ESP_OK;
    if (usedHomeWifi) {
        strlcpy(g_settings.wifiSsid, ssid, sizeof(g_settings.wifiSsid));
        strlcpy(g_settings.wifiPass, pass, sizeof(g_settings.wifiPass));
        bool saved = settingsSave();
        if (saved) {
            nvs_erase_all(h);
            nvs_commit(h);
        }
        ESP_LOGI(TAG_MAIN, "Moving the saved WiFi network into settings: %s", saved ? "done" : "FAILED");
    }
    nvs_close(h);
}

static void logMemory() {
    ESP_LOGI(TAG_MAIN, "Free KB: internal %u (min %u), PSRAM %u",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024),
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}

extern "C" void app_main(void) {
    ESP_LOGI(TAG_MAIN, "Cache line %d bytes, XIP from PSRAM on, screen init on core %d",
             CONFIG_ESP32S3_DATA_CACHE_LINE_SIZE, xPortGetCoreID());
    initNvs();
    otaBegin();                        // early: a new version's trial time limit starts here
    otaOnlineInit();
    loadSettings();
    migrateTestWifi();
    boardInit();
    if (!pollTaskStart()) ESP_LOGE(TAG_MAIN, "Poll task did not start");

    if (lvgl_port_lock(-1)) {
        uiInit();
        otaUiInit();                   // after the screens: it covers them when needed
        // inside the lock: the IO expander shares the I2C bus used by the LVGL task
        boardSetBacklightPct(g_settings.backlightPct);
        lvgl_port_unlock();
    }
    logMemory();                       // heap after building the dashboard
    netBegin(g_settings);              // before the web server: it starts the TCP/IP stack
    clockStart(g_settings);            // needs the TCP/IP stack
    // A new version can only be kept once the screen and the web page (the way to update) work
    if (webConfigStart()) otaSetHealthy();
    else ESP_LOGE(TAG_MAIN, "Web server did not start");

    for (;;) {
        logMemory();
        logData();
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}
