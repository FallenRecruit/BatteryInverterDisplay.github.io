// Clock.cpp
#include "Clock.h"

#include <stdlib.h>
#include <time.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"

namespace {

const char*  TAG_CLOCK = "clock";
const char*  TIME_SERVER = "pool.ntp.org";
const time_t EARLIEST_REAL_TIME = 1735689600;     // 2025-01-01; anything earlier is not set

void onTimeReceived(struct timeval*) {
    ESP_LOGI(TAG_CLOCK, "Time received from the internet");
}

// Starting (or restarting) only once there is an address avoids a long first retry delay
void onGotAddress(void*, esp_event_base_t, int32_t, void*) {
    if (esp_netif_sntp_start() != ESP_OK) ESP_LOGE(TAG_CLOCK, "Time sync did not start");
}

}  // namespace

void clockStart(const Settings& s) {
    setenv("TZ", settingsTimeZoneRule(s.timeZone), 1);
    tzset();
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(TIME_SERVER);
    config.wait_for_sync = false;                 // clockNow() checks instead
    config.start = false;                         // started by onGotAddress()
    config.sync_cb = onTimeReceived;
    if (esp_netif_sntp_init(&config) != ESP_OK
        || esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onGotAddress, nullptr, nullptr) != ESP_OK) {
        ESP_LOGE(TAG_CLOCK, "Time sync could not be set up");
    }
}

void clockRequestSync() {
    esp_sntp_restart();                           // false (ignored) when sync was never started
}

bool clockNow(uint32_t& day, uint16_t& minuteOfDay) {
    time_t now = time(nullptr);
    if (now < EARLIEST_REAL_TIME) return false;
    struct tm local;
    localtime_r(&now, &local);
    day = (uint32_t)((local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday);
    minuteOfDay = (uint16_t)(local.tm_hour * 60 + local.tm_min);
    return true;
}
