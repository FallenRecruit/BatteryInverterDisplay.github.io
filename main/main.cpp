// main.cpp - stage 1: screen stability test
#include "Board.h"
#include "StabilityUI.h"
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
    boardInit();

    if (lvgl_port_lock(-1)) {
        stabilityUiInit();
        lvgl_port_unlock();
    }
    wifiTestStart();

    for (;;) {
        logMemory();
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}
