// InvDeye.cpp - Deye hybrid over plain Modbus TCP (not the Solarman V5 logger protocol)
#include "Inverter.h"
#include "ModbusTcp.h"
#include "NetManager.h"
#include <string.h>

namespace {

struct Register {
    const char* name;
    uint8_t     function;
    uint16_t    address;
    uint8_t     count;       // every Deye value here is one register
    bool        isSigned;
    float       scale;       // raw * scale = % or kW
};

// UNVERIFIED: from memory, not yet checked against Deye documents or a real inverter.
const Register REGISTERS[] = {
    {"battery SoC",   3, 588, 1, false, 1.0f},     // VERIFY: %
    {"battery power", 3, 590, 1, true,  0.001f},   // VERIFY: W, + = discharging
    {"grid power",    3, 625, 1, true,  0.001f},   // VERIFY: W, + = importing
    {"load power",    3, 653, 1, true,  0.001f},   // VERIFY: W
    {"PV1 power",     3, 672, 1, false, 0.001f},   // VERIFY: W
    {"PV2 power",     3, 673, 1, false, 0.001f},   // VERIFY: W
};
enum RegisterIndex { REG_SOC, REG_BATTERY, REG_GRID, REG_LOAD, REG_PV1, REG_PV2, REG_TOTAL };
static_assert(sizeof(REGISTERS) / sizeof(REGISTERS[0]) == REG_TOTAL, "table and index differ");

const float MAX_NEGATIVE_LOAD_NOISE_KW = 0.05f;

// All-time energy counters for three-phase hybrids: U32, LOW word first, kWh * 10. UNVERIFIED:
// from community projects, not a Deye document. Addresses agree in StephanJoubert/home_assistant_solarman,
// davidrapan/ha-solarman and kellerza/sunsynk; the word order is how the first and last decode them.
struct EnergyRegister { const char* name; uint16_t address; EnergyIndex index; };
const EnergyRegister ENERGY_REGISTERS[] = {
    {"total battery charge",    516, ENERGY_CHARGED},      // VERIFY
    {"total battery discharge", 518, ENERGY_DISCHARGED},   // VERIFY
    {"total grid import",       522, ENERGY_IMPORTED},     // VERIFY
    {"total grid export",       524, ENERGY_EXPORTED},     // VERIFY
    {"total load",              527, ENERGY_HOME},         // VERIFY
    {"total PV",                534, ENERGY_SOLAR},        // VERIFY
};
const uint8_t  ENERGY_FUNCTION = 3;
const uint16_t ENERGY_FIRST = 516;
const uint16_t ENERGY_COUNT_REGISTERS = 536 - ENERGY_FIRST;    // one read, up to the end of total PV
const double   MAX_PLAUSIBLE_KWH = 1.0e8;              // rejects "no value" patterns such as all ones

class DeyeDriver : public InverterDriver {
public:
    explicit DeyeDriver(const Settings& s) : _client(s.inverterIp, s.inverterPort, s.modbusUnitId) {}
    const char* name() override { return "Deye"; }

    // d is only changed (apart from the status) when every value was read and is plausible
    bool poll(InverterData& d) override {
        NetInfo net;
        netGetInfo(net);
        if (!net.connected) {                 // also: no sockets before the TCP/IP stack is up
            _client.close();
            inverterSetStatus(d, "Waiting for WiFi");
            return false;
        }
        float value[REG_TOTAL];
        for (int i = 0; i < REG_TOTAL; i++) {
            if (!readValue(REGISTERS[i], value[i], d)) return false;
        }
        return publish(value, d);
    }

    EnergyResult readEnergy(EnergyCounters& out, char* status, size_t statusSize) override {
        uint16_t words[ENERGY_COUNT_REGISTERS];
        ModbusStatus read = _client.read(ENERGY_FUNCTION, ENERGY_FIRST, ENERGY_COUNT_REGISTERS, words);
        if (read != MODBUS_OK) {
            modbusStatusText(read, _client.exceptionCode(), status, statusSize);
            return ENERGY_FAILED;
        }
        EnergyCounters result = {};
        for (const EnergyRegister& reg : ENERGY_REGISTERS) {
            const uint16_t* w = words + (reg.address - ENERGY_FIRST);
            double kwh = (double)((uint32_t)w[1] << 16 | w[0]) / 10.0;      // VERIFY: low word first
            if (kwh > MAX_PLAUSIBLE_KWH) {
                strlcpy(status, "Energy value out of range", statusSize);
                return ENERGY_FAILED;
            }
            result.kwh[reg.index] = kwh;
        }
        out = result;
        return ENERGY_OK;
    }

private:
    bool readValue(const Register& reg, float& out, InverterData& d) {
        uint16_t raw = 0;
        ModbusStatus status = _client.read(reg.function, reg.address, reg.count, &raw);
        if (status != MODBUS_OK) {
            char text[sizeof(d.status)];
            modbusStatusText(status, _client.exceptionCode(), text, sizeof(text));
            inverterSetStatus(d, text);
            return false;
        }
        out = (reg.isSigned ? (float)(int16_t)raw : (float)raw) * reg.scale;
        return true;
    }

    // Converts to the display's sign conventions
    static bool publish(const float (&value)[REG_TOTAL], InverterData& d) {
        if (value[REG_SOC] > 100.0f) {
            inverterSetStatus(d, "Deye SoC out of range");
            return false;
        }
        if (value[REG_LOAD] < -MAX_NEGATIVE_LOAD_NOISE_KW) {
            inverterSetStatus(d, "Deye load out of range");
            return false;
        }
        d.socPct    = value[REG_SOC];
        d.batteryKw = 0.0f - value[REG_BATTERY];       // Deye + = discharging; ours + = charging
        d.gridKw    = value[REG_GRID];                 // both + = importing
        d.loadKw    = value[REG_LOAD] > 0.0f ? value[REG_LOAD] : 0.0f;
        d.solarKw   = value[REG_PV1] + value[REG_PV2];
        inverterSetStatus(d, "OK");
        return true;
    }

    ModbusTcpClient _client;                            // stays connected between polls
};

}  // namespace

InverterDriver* createDeyeDriver(const Settings& s) { return new DeyeDriver(s); }
