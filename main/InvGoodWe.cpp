// InvGoodWe.cpp - GoodWe ET over plain Modbus TCP (not the native UDP protocol)
//
// Register layout follows the community library github.com/marcelblijleven/goodwe (et.py),
// not a GoodWe document. Power directions are not stated there. All of it is UNVERIFIED
// until checked against GoodWe documents or a real inverter.
// The library handles the user's target, the single-phase EHA-G20 (ESA series), with this
// same layout. It must be reached with Modbus TCP enabled in GoodWe's SolarGo app.
// Panels on a separate solar inverter (a second meter) are not supported.
#include "Inverter.h"
#include "ModbusClient.h"
#include "NetManager.h"
#include <memory>
#include <math.h>
#include <string.h>

namespace {

struct Register {
    const char* name;
    uint8_t     function;
    uint16_t    address;
    uint8_t     count;       // 1 or 2 registers; with 2, the first is the high word
    bool        isSigned;
    float       scale;       // raw * scale = % or kW
};

const Register REGISTERS[] = {
    {"battery SoC",   3, 37007, 1, false, 1.0f},     // VERIFY: %
    {"battery power", 3, 35182, 2, true,  0.001f},   // VERIFY: W, assumed + = discharging
    {"meter power",   3, 36025, 2, true,  0.001f},   // VERIFY: W, assumed + = exporting
    {"load power",    3, 35172, 1, true,  0.001f},   // VERIFY: W, total load
    {"PV1 power",     3, 35105, 2, false, 0.001f},   // VERIFY: W
    {"PV2 power",     3, 35109, 2, false, 0.001f},   // VERIFY: W
    {"PV3 power",     3, 35113, 2, false, 0.001f},   // VERIFY: W
    {"PV4 power",     3, 35117, 2, false, 0.001f},   // VERIFY: W
    {"work mode",     3, 35187, 1, false, 1.0f},     // VERIFY: see WORK_MODES
};
enum RegisterIndex { REG_SOC, REG_BATTERY, REG_METER, REG_LOAD, REG_PV1, REG_PV2, REG_PV3, REG_PV4, REG_MODE,
                     REG_TOTAL };
static_assert(sizeof(REGISTERS) / sizeof(REGISTERS[0]) == REG_TOTAL, "table and index differ");

// Register 35187, values 0 to 5 in this order (supplied by the user). VERIFY.
const GridMode WORK_MODES[] = {GRID_MODE_WAIT, GRID_MODE_ON_GRID, GRID_MODE_OFF_GRID,
                               GRID_MODE_FAULT, GRID_MODE_UPDATING, GRID_MODE_SELF_TEST};

const float    MAX_NEGATIVE_LOAD_NOISE_KW = 0.05f;
const uint32_t PV_NOT_AVAILABLE = 0xFFFFFFFF;        // VERIFY: unused PV input

// All-time energy counters from the same library: U32, high word first, kWh * 10. VERIFY.
struct EnergyRegister { const char* name; uint16_t address; EnergyIndex index; };
const EnergyRegister INVERTER_ENERGY[] = {
    {"PV total",                35191, ENERGY_SOLAR},        // VERIFY
    {"load total",              35203, ENERGY_HOME},         // VERIFY
    {"battery total charge",    35206, ENERGY_CHARGED},      // VERIFY
    {"battery total discharge", 35209, ENERGY_DISCHARGED},   // VERIFY
};
// Grid totals, choice 1: the inverter's own counters. These measure its AC port.
const EnergyRegister INVERTER_GRID[] = {
    {"total export", 35195, ENERGY_EXPORTED},                // VERIFY
    {"total import", 35200, ENERGY_IMPORTED},                // VERIFY
};
const uint16_t ENERGY_FIRST = 35191;
const uint16_t ENERGY_BLOCK = 35211 - ENERGY_FIRST;          // up to the end of battery discharge

// Grid totals, choice 0 (default): the smart meter. Two 32-bit floats in Wh, export then import.
const uint16_t METER_FIRST = 36015;                          // VERIFY: export 36015, import 36017
const uint16_t METER_BLOCK = 4;
const double   MAX_PLAUSIBLE_KWH = 1.0e8;                    // rejects "no value" patterns
const uint8_t  ENERGY_FUNCTION = 3;

class GoodweDriver : public InverterDriver {
public:
    explicit GoodweDriver(const Settings& s)
        : _client(modbusCreateClient(s)), _gridSource(s.goodweGrid) {}
    const char* name() override { return "GoodWe"; }

    // d is only changed (apart from the status) when every value was read and is plausible
    bool poll(InverterData& d) override {
        if (_client->needsWifi()) {
            NetInfo net;
            netGetInfo(net);
            if (!net.connected) {             // also: no sockets before the TCP/IP stack is up
                _client->close();
                inverterSetStatus(d, "Waiting for WiFi");
                return false;
            }
        }
        float value[REG_TOTAL];
        for (int i = 0; i < REG_TOTAL; i++) {
            if (!readValue(REGISTERS[i], value[i], d)) return false;
        }
        return publish(value, d);
    }

    EnergyResult readEnergy(EnergyCounters& out, char* status, size_t statusSize) override {
        uint16_t block[ENERGY_BLOCK];
        if (!readBlock(ENERGY_FIRST, ENERGY_BLOCK, block, status, statusSize)) return ENERGY_FAILED;
        EnergyCounters result = {};
        bool good = true;
        for (const EnergyRegister& reg : INVERTER_ENERGY) good = takeCounter(reg, block, result) && good;

        if (_gridSource == GOODWE_GRID_INVERTER) {
            for (const EnergyRegister& reg : INVERTER_GRID) good = takeCounter(reg, block, result) && good;
        } else {
            uint16_t meter[METER_BLOCK];
            if (!readBlock(METER_FIRST, METER_BLOCK, meter, status, statusSize)) return ENERGY_FAILED;
            good = takeMeter(meter, result.kwh[ENERGY_EXPORTED]) && good;
            good = takeMeter(meter + 2, result.kwh[ENERGY_IMPORTED]) && good;
        }
        if (!good) {
            strlcpy(status, "Energy value out of range", statusSize);
            return ENERGY_FAILED;
        }
        out = result;
        return ENERGY_OK;
    }

private:
    bool readBlock(uint16_t first, uint16_t count, uint16_t* words, char* status, size_t statusSize) {
        ModbusStatus read = _client->read(ENERGY_FUNCTION, first, count, words);
        if (read == MODBUS_OK) return true;
        modbusStatusText(read, _client->exceptionCode(), status, statusSize);
        return false;
    }

    static bool takeCounter(const EnergyRegister& reg, const uint16_t* block, EnergyCounters& out) {
        const uint16_t* w = block + (reg.address - ENERGY_FIRST);
        double kwh = (double)((uint32_t)w[0] << 16 | w[1]) / 10.0;
        out.kwh[reg.index] = kwh;
        return kwh <= MAX_PLAUSIBLE_KWH;
    }

    // An IEEE-754 float, high word first
    static bool takeMeter(const uint16_t* w, double& kwh) {
        uint32_t raw = (uint32_t)w[0] << 16 | w[1];
        float wattHours;
        static_assert(sizeof(wattHours) == sizeof(raw), "float is 32 bits");
        memcpy(&wattHours, &raw, sizeof(wattHours));
        kwh = (double)wattHours / 1000.0;
        return isfinite(kwh) && kwh >= 0.0 && kwh <= MAX_PLAUSIBLE_KWH;
    }

    bool readValue(const Register& reg, float& out, InverterData& d) {
        uint16_t words[2] = {0, 0};
        ModbusStatus status = _client->read(reg.function, reg.address, reg.count, words);
        if (status != MODBUS_OK) {
            char text[sizeof(d.status)];
            modbusStatusText(status, _client->exceptionCode(), text, sizeof(text));
            inverterSetStatus(d, text);
            return false;
        }
        out = decode(reg, words) * reg.scale;
        return true;
    }

    static float decode(const Register& reg, const uint16_t (&words)[2]) {
        if (reg.count == 1) return reg.isSigned ? (float)(int16_t)words[0] : (float)words[0];
        uint32_t raw = (uint32_t)words[0] << 16 | words[1];          // VERIFY: high word first
        if (reg.isSigned) return (float)(int32_t)raw;
        return raw == PV_NOT_AVAILABLE ? 0.0f : (float)raw;          // only PV is unsigned here
    }

    // Converts to the display's sign conventions
    static bool publish(const float (&value)[REG_TOTAL], InverterData& d) {
        if (value[REG_SOC] > 100.0f) {
            inverterSetStatus(d, "GoodWe SoC out of range");
            return false;
        }
        if (value[REG_LOAD] < -MAX_NEGATIVE_LOAD_NOISE_KW) {
            inverterSetStatus(d, "GoodWe load out of range");
            return false;
        }
        d.socPct    = value[REG_SOC];
        d.batteryKw = 0.0f - value[REG_BATTERY];       // assumed + = discharging; ours + = charging
        d.gridKw    = 0.0f - value[REG_METER];         // assumed + = exporting; ours + = importing
        d.loadKw    = value[REG_LOAD] > 0.0f ? value[REG_LOAD] : 0.0f;
        d.solarKw   = value[REG_PV1] + value[REG_PV2] + value[REG_PV3] + value[REG_PV4];
        d.gridMode  = workMode(value[REG_MODE]);
        inverterSetStatus(d, "OK");
        return true;
    }

    static GridMode workMode(float raw) {
        size_t index = (size_t)raw;                    // unsigned register, so never negative
        return index < sizeof(WORK_MODES) / sizeof(WORK_MODES[0]) ? WORK_MODES[index] : GRID_MODE_UNKNOWN;
    }

    std::unique_ptr<ModbusClient> _client;              // TCP or RS485
    const uint8_t   _gridSource;                        // GoodweGridSource
};

}  // namespace

InverterDriver* createGoodweDriver(const Settings& s) { return new GoodweDriver(s); }
