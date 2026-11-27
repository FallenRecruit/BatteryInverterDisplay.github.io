// PollTask.cpp
#include "PollTask.h"
#include "Clock.h"
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static SemaphoreHandle_t s_mutex = nullptr;
static InverterData      s_data;          // protected by s_mutex
static EnergyView        s_energy;        // protected by s_mutex

static void publish(const InverterData& d) {
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        s_data = d;
        xSemaphoreGive(s_mutex);
    }
}

// ---- Today's energy ------------------------------------------------------

static const int64_t ENERGY_INTERVAL_S = 60;
static const char*   ENERGY_NVS = "energy";

// A different inverter (type, address or choice of grid counters) must not reuse another's baseline
static uint32_t sourceId(const Settings& s) {
    uint32_t hash = 2166136261u;                      // FNV-1a
    auto mix = [&hash](const void* data, size_t size) {
        for (size_t i = 0; i < size; i++) hash = (hash ^ ((const uint8_t*)data)[i]) * 16777619u;
    };
    mix(&s.inverterType, sizeof(s.inverterType));
    if (s.inverterType != INV_SIM) {
        if (s.modbusLink == MODBUS_LINK_RS485) {       // TCP keeps its earlier identity
            mix(&s.modbusLink, sizeof(s.modbusLink));
        } else {
            mix(s.inverterIp, strlen(s.inverterIp));
            mix(&s.inverterPort, sizeof(s.inverterPort));
        }
        mix(&s.modbusUnitId, sizeof(s.modbusUnitId));
    }
    if (s.inverterType == INV_GOODWE) mix(&s.goodweGrid, sizeof(s.goodweGrid));
    // three-phase keeps its earlier identity, so today's starting values survive the update
    if (s.inverterType == INV_DEYE && s.deyePhase == DEYE_SINGLE_PHASE) {
        mix(&s.deyePhase, sizeof(s.deyePhase));
    }
    return hash;
}

static void loadBaseline(EnergyDayState& state) {
    nvs_handle_t h;
    if (nvs_open(ENERGY_NVS, NVS_READONLY, &h) != ESP_OK) return;
    size_t size = sizeof(state.baseline);
    state.haveBaseline = nvs_get_blob(h, "base", &state.baseline, &size) == ESP_OK
                      && size == sizeof(state.baseline);
    nvs_close(h);
}

// Called only when the baseline changes (normally once a day), to spare the flash
static void saveBaseline(const EnergyBaseline& baseline) {
    nvs_handle_t h;
    bool good = nvs_open(ENERGY_NVS, NVS_READWRITE, &h) == ESP_OK;
    if (good) {
        good = nvs_set_blob(h, "base", &baseline, sizeof(baseline)) == ESP_OK && nvs_commit(h) == ESP_OK;
        nvs_close(h);
    }
    if (!good) ESP_LOGE("energy", "Could not save today's starting values");
}

static void publishEnergy(const EnergyView& view) {
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        s_energy = view;
        xSemaphoreGive(s_mutex);
    }
}

struct EnergyTracker {
    EnergyDayState day = {};
    EnergyView     view = {ENERGY_WAITING_CLOCK, false, {}, 0, 0, ""};
    uint32_t       viewDay = 0;
    int64_t        nextReadSecond = 0;
};

// inverterOk: the power poll just succeeded, so the connection is worth using
static void updateEnergy(EnergyTracker& t, InverterDriver& drv, uint32_t source, bool inverterOk) {
    if (t.view.state == ENERGY_NOT_AVAILABLE) return;
    uint32_t today;
    uint16_t minute;
    if (!clockNow(today, minute)) return;
    if (t.view.state == ENERGY_WAITING_CLOCK) t.view.state = ENERGY_WAITING_DATA;
    if (t.view.haveTotals && t.viewDay != today) {    // never show yesterday as today
        t.view.haveTotals = false;
        t.view.state = ENERGY_WAITING_DATA;
        t.nextReadSecond = 0;
    }

    int64_t second = esp_timer_get_time() / 1000000;
    if (inverterOk && second >= t.nextReadSecond) {
        t.nextReadSecond = second + ENERGY_INTERVAL_S;
        EnergyCounters counters;
        char reason[sizeof(t.view.status)] = "";
        EnergyResult result = drv.readEnergy(counters, reason, sizeof(reason));
        // the read can take seconds: take the date again
        if (result == ENERGY_OK && clockNow(today, minute)) {
            second = esp_timer_get_time() / 1000000;
            if (energyDayUpdate(t.day, counters, today, minute, second, source, t.view.today)) {
                saveBaseline(t.day.baseline);
            }
            t.viewDay = today;
            t.view.state = ENERGY_READY;
            t.view.haveTotals = true;
            t.view.sinceMinute = t.day.baseline.sinceMinute;
            t.view.updatedMillis = inverterMillis();
            t.view.status[0] = '\0';
        } else if (result == ENERGY_FAILED) {
            strlcpy(t.view.status, reason, sizeof(t.view.status));
        } else if (result == ENERGY_UNSUPPORTED) {
            t.view.state = ENERGY_NOT_AVAILABLE;
        }
    }
    publishEnergy(t.view);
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

    static EnergyTracker energy;
    loadBaseline(energy.day);
    const uint32_t source = sourceId(cfg);

    for (;;) {
        bool ok = drv->poll(local);
        if (ok) {
            local.valid = true;
            local.lastOkMillis = inverterMillis();
            local.batteryAvgKw = battAvg.add(local.batteryKw);
            local.hoursToFullOrEmpty = computeTimeRemaining(
                local.socPct, local.batteryAvgKw, cfg.batteryCapacityKwh,
                cfg.minSocPct, cfg.maxSocPct);
        }
        publish(local);                         // on failure: last good values + new status text
        updateEnergy(energy, *drv, source, ok);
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

void pollTaskGetEnergy(EnergyView& out) {
    if (s_mutex && xSemaphoreTake(s_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        out = s_energy;
        xSemaphoreGive(s_mutex);
    } else {
        out = {ENERGY_WAITING_DATA, false, {}, 0, 0, ""};
    }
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
