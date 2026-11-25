// main.cpp - stage 3: dashboard with simulated data
#include "Board.h"
#include "PollTask.h"
#include "Settings.h"
#include "UI.h"
#include "WifiTest.h"

#include "esp_log.h"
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
    loadSettings();
    boardInit();
    if (!pollTaskStart()) ESP_LOGE(TAG_MAIN, "Poll task did not start");

    if (lvgl_port_lock(-1)) {
        uiInit();
        lvgl_port_unlock();
    }
    logMemory();                       // heap after building the dashboard
    wifiTestStart();

    for (;;) {
        logMemory();
        logData();
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}
