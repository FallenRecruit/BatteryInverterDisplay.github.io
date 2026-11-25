// PollTask.cpp
#include "PollTask.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static SemaphoreHandle_t s_mutex = nullptr;
static InverterData      s_data;          // protected by s_mutex

static void publish(const InverterData& d) {
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        s_data = d;
        xSemaphoreGive(s_mutex);
    }
}

static void pollTaskFunc(void* param) {
    (void)param;
    const Settings cfg = g_settings;            // snapshot; settings changes apply after reboot
    InverterDriver* drv = inverterCreate(cfg);

    InverterData local;
    inverterDataInit(local);
    MovingAverage battAvg;

    if (!drv) {
        inverterSetStatus(local, "No driver");
        publish(local);
        for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    }

    for (;;) {
        if (drv->poll(local)) {
            local.valid = true;
            local.lastOkMillis = inverterMillis();
            float smoothed = battAvg.add(local.batteryKw);
            local.hoursToFullOrEmpty = computeTimeRemaining(
                local.socPct, smoothed, cfg.batteryCapacityKwh, cfg.minSocPct, cfg.maxSocPct);
        }
        publish(local);                         // on failure: last good values + new status text
        vTaskDelay(pdMS_TO_TICKS((uint32_t)cfg.pollSeconds * 1000U));
    }
}

bool pollTaskStart() {
    if (s_mutex) return true;                   // already started
    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) return false;
    inverterDataInit(s_data);

    BaseType_t ok = xTaskCreatePinnedToCore(pollTaskFunc, "poll", 10 * 1024, nullptr, 1, nullptr, 0);
    return ok == pdPASS;
}

void pollTaskGetData(InverterData& out) {
    if (s_mutex && xSemaphoreTake(s_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        out = s_data;
        xSemaphoreGive(s_mutex);
    } else {
        inverterDataInit(out);
        inverterSetStatus(out, "Data busy");
    }
}
