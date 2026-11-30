// Inverter.h - data model, driver interface, time-remaining helpers
//
// Sign conventions (used everywhere):
//   gridKw:    + = importing from grid, - = exporting
//   batteryKw: + = charging,            - = discharging
//   solarKw >= 0, loadKw >= 0
#ifndef INVERTER_H
#define INVERTER_H

#include "Settings.h"
#include "esp_timer.h"

// Milliseconds since boot (wraps after about 49 days)
inline uint32_t inverterMillis() {
    return (uint32_t)(esp_timer_get_time() / 1000);
}

// The inverter's own on-grid / off-grid or working state
enum GridMode : uint8_t {
    GRID_MODE_NONE,          // this driver does not report it
    GRID_MODE_WAIT,
    GRID_MODE_ON_GRID,
    GRID_MODE_OFF_GRID,
    GRID_MODE_FAULT,
    GRID_MODE_UPDATING,
    GRID_MODE_SELF_TEST,
    GRID_MODE_UNKNOWN        // a value the driver has no meaning for
};

// "On Grid", "Off Grid", ...; empty for GRID_MODE_NONE
const char* gridModeText(GridMode mode);

struct InverterData {
    float    gridKw;
    float    solarKw;
    float    batteryKw;
    float    loadKw;
    float    socPct;
    float    hoursToFullOrEmpty;   // < 0 means idle / unknown
    float    batteryAvgKw;         // the smoothed batteryKw the time is based on
    GridMode gridMode;
    bool     valid;                // false until the first successful poll
    uint32_t lastOkMillis;
    char     status[32];           // "OK", "Connecting", "Modbus error 0x0B", ...
};

// The inverter's own all-time energy counters, in kWh
enum EnergyIndex { ENERGY_SOLAR, ENERGY_HOME, ENERGY_CHARGED, ENERGY_DISCHARGED,
                   ENERGY_IMPORTED, ENERGY_EXPORTED, ENERGY_COUNT };

struct EnergyCounters {
    double kwh[ENERGY_COUNT];
};

enum EnergyResult : uint8_t { ENERGY_OK, ENERGY_FAILED, ENERGY_UNSUPPORTED };

void inverterDataInit(InverterData& d);
void inverterSetStatus(InverterData& d, const char* text);

// Contract for drivers: on failure, set d.status, leave the other fields at their
// last good values and return false. On success, fill every field and return true.
class InverterDriver {
public:
    virtual ~InverterDriver() {}
    virtual bool poll(InverterData& d) = 0;
    virtual const char* name() = 0;

    // Fills every counter and returns ENERGY_OK, or returns ENERGY_FAILED with a reason in
    // 'status' (32 bytes). Called from the same task as poll(), only after a good poll().
    virtual EnergyResult readEnergy(EnergyCounters& out, char* status, size_t statusSize) {
        (void)out; (void)status; (void)statusSize;
        return ENERGY_UNSUPPORTED;
    }
};

// Factory. The caller owns the returned object (delete it). Returns nullptr on bad type.
InverterDriver* inverterCreate(const Settings& s);

// One factory per driver, each defined in its own Inv*.cpp file.
InverterDriver* createSimDriver(const Settings& s);
InverterDriver* createDeyeDriver(const Settings& s);
InverterDriver* createGoodweDriver(const Settings& s);
InverterDriver* createSigenergyDriver(const Settings& s);

// Hours until full (charging) or until minSoc (discharging). Returns -1 when idle/unknown.
float computeTimeRemaining(float socPct, float batteryKw, float capacityKwh,
                           float minSocPct, float maxSocPct);

// "2h 15m", "45m", or "Idle" when hours < 0.
void formatTimeRemaining(char* buf, size_t bufLen, float hours);

enum BatteryState : uint8_t { BATTERY_IDLE, BATTERY_CHARGING, BATTERY_DISCHARGING,
                              BATTERY_FULL, BATTERY_EMPTY };

// Agrees with hoursToFullOrEmpty: both come from the smoothed battery power
BatteryState batteryState(const InverterData& d);

// 5-sample moving average (used to smooth batteryKw before computing time remaining).
class MovingAverage {
public:
    MovingAverage() : _n(0), _idx(0) { for (int i = 0; i < SIZE; i++) _buf[i] = 0.0f; }
    float add(float v) {
        _buf[_idx] = v;
        _idx = (uint8_t)((_idx + 1) % SIZE);
        if (_n < SIZE) _n++;
        float sum = 0.0f;
        for (uint8_t i = 0; i < _n; i++) sum += _buf[i];
        return sum / _n;
    }
    void reset() { _n = 0; _idx = 0; }
private:
    static const uint8_t SIZE = 5;
    float   _buf[SIZE];
    uint8_t _n;
    uint8_t _idx;
};

#endif
