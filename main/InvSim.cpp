// InvSim.cpp - simulation driver: slowly changing, physically consistent fake data
#include "Inverter.h"
#include <math.h>

namespace {

const float SIM_DAY_SEC  = 240.0f;   // one simulated "day" every 4 minutes
const float SIM_SPEEDUP  = 30.0f;    // energy flows faster than real time so SoC visibly moves
const float SIM_MAX_BATT = 3.0f;     // kW (battery power limit, so big loads import from grid)

class SimDriver : public InverterDriver {
public:
    explicit SimDriver(const Settings& s)
        : _capKwh(s.batteryCapacityKwh), _minSoc(s.minSocPct), _maxSoc(s.maxSocPct),
          _soc(60.0f), _lastMs(0) {}

    const char* name() override { return "Simulation"; }

    bool poll(InverterData& d) override {
        uint32_t now = inverterMillis();
        float dtSec = (_lastMs == 0) ? 0.0f : (now - _lastMs) / 1000.0f;
        _lastMs = now;
        float t = now / 1000.0f;
        const float TWO_PI_F = 6.2831853f;

        float sun = sinf(TWO_PI_F * t / SIM_DAY_SEC);
        float solar = sun > 0.0f ? sun * 6.0f : 0.0f;
        float load = 2.0f + 1.2f * sinf(TWO_PI_F * t / 47.0f) + 0.9f * sinf(TWO_PI_F * t / 13.0f);
        if (load < 0.3f) load = 0.3f;

        float batt = solar - load;                       // surplus charges, deficit discharges
        if (batt >  SIM_MAX_BATT) batt =  SIM_MAX_BATT;
        if (batt < -SIM_MAX_BATT) batt = -SIM_MAX_BATT;
        if (batt > 0.0f && _soc >= _maxSoc - 0.5f) batt = 0.0f;   // full
        if (batt < 0.0f && _soc <= _minSoc + 0.5f) batt = 0.0f;   // empty

        _soc += batt * dtSec * SIM_SPEEDUP / 3600.0f / _capKwh * 100.0f;
        if (_soc > 100.0f) _soc = 100.0f;
        if (_soc < 0.0f)   _soc = 0.0f;

        const float flows[ENERGY_COUNT] = {solar, load, batt > 0 ? batt : 0, batt < 0 ? -batt : 0,
                                           load - solar + batt > 0 ? load - solar + batt : 0,
                                           load - solar + batt < 0 ? -(load - solar + batt) : 0};
        for (int i = 0; i < ENERGY_COUNT; i++) _energy.kwh[i] += flows[i] * dtSec * SIM_SPEEDUP / 3600.0f;

        d.solarKw   = solar;
        d.loadKw    = load;
        d.batteryKw = batt;
        d.gridKw    = load - solar + batt;               // energy balance: + import, - export
        d.socPct    = _soc;
        d.gridMode  = GRID_MODE_ON_GRID;
        inverterSetStatus(d, "OK (simulation)");
        return true;
    }

    EnergyResult readEnergy(EnergyCounters& out, char*, size_t) override {
        out = _energy;
        return ENERGY_OK;
    }

private:
    EnergyCounters _energy = {};        // restarts at zero with the display
    float    _capKwh, _minSoc, _maxSoc, _soc;
    uint32_t _lastMs;
};

}  // namespace

InverterDriver* createSimDriver(const Settings& s) { return new SimDriver(s); }
