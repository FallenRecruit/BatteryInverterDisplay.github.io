// InvDeye.cpp - Deye hybrid over Modbus TCP or RTU (not the Solarman V5 logger protocol)
//
// Three-phase and single-phase models use different registers; Settings.deyePhase picks one.
// EVERYTHING here is UNVERIFIED until checked against Deye documents or a real inverter.
#include "Inverter.h"
#include "ModbusClient.h"
#include "NetManager.h"
#include <memory>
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

enum RegisterIndex { REG_SOC, REG_BATTERY, REG_GRID, REG_LOAD, REG_PV1, REG_PV2, REG_TOTAL };

// All-time energy counters: U32 in two registers, kWh * 10. The two are not always neighbours.
struct EnergyRegister { const char* name; uint16_t low; uint16_t high; EnergyIndex index; };

// ---- Three-phase ------------------------------------------------------------

// Power and SoC: from memory.
const Register THREE_PHASE[] = {
    {"battery SoC",   3, 588, 1, false, 1.0f},     // VERIFY: %
    {"battery power", 3, 590, 1, true,  0.001f},   // VERIFY: W, + = discharging
    {"grid power",    3, 625, 1, true,  0.001f},   // VERIFY: W, + = importing
    {"load power",    3, 653, 1, true,  0.001f},   // VERIFY: W
    {"PV1 power",     3, 672, 1, false, 0.001f},   // VERIFY: W
    {"PV2 power",     3, 673, 1, false, 0.001f},   // VERIFY: W
};
static_assert(sizeof(THREE_PHASE) / sizeof(THREE_PHASE[0]) == REG_TOTAL, "table and index differ");

// Energy: community projects; addresses agree in StephanJoubert/home_assistant_solarman,
// davidrapan/ha-solarman and kellerza/sunsynk; the first and last decode the low word first.
const EnergyRegister THREE_PHASE_ENERGY[] = {
    {"total battery charge",    516, 517, ENERGY_CHARGED},      // VERIFY
    {"total battery discharge", 518, 519, ENERGY_DISCHARGED},   // VERIFY
    {"total grid import",       522, 523, ENERGY_IMPORTED},     // VERIFY
    {"total grid export",       524, 525, ENERGY_EXPORTED},     // VERIFY
    {"total load",              527, 528, ENERGY_HOME},         // VERIFY
    {"total PV",                534, 535, ENERGY_SOLAR},        // VERIFY
};

// ---- Single-phase -----------------------------------------------------------

// The same three projects (their deye_hybrid.yaml and single_phase.py). None states which
// sign is which: the directions are ASSUMED to match three-phase. Large models that scale
// the grid registers by 10 are not supported, nor are PV inputs 3 and 4 (sources disagree).
const Register SINGLE_PHASE[] = {
    {"battery SoC",   3, 184, 1, false, 1.0f},     // VERIFY: %
    {"battery power", 3, 190, 1, true,  0.001f},   // VERIFY: W, assumed + = discharging
    {"grid power",    3, 169, 1, true,  0.001f},   // VERIFY: W, assumed + = importing
    {"load power",    3, 178, 1, true,  0.001f},   // VERIFY: W, may not cover every circuit
    {"PV1 power",     3, 186, 1, false, 0.001f},   // VERIFY: W
    {"PV2 power",     3, 187, 1, false, 0.001f},   // VERIFY: W
};
static_assert(sizeof(SINGLE_PHASE) / sizeof(SINGLE_PHASE[0]) == REG_TOTAL, "table and index differ");

// Used instead of 169 when the user chooses the CT clamp (two of the three projects list it)
const Register SINGLE_PHASE_CT =
    {"grid CT power", 3, 172, 1, true, 0.001f};    // VERIFY: W, assumed + = importing

const EnergyRegister SINGLE_PHASE_ENERGY[] = {
    {"total battery charge",    72, 73, ENERGY_CHARGED},        // VERIFY
    {"total battery discharge", 74, 75, ENERGY_DISCHARGED},     // VERIFY
    {"total grid import",       78, 80, ENERGY_IMPORTED},       // VERIFY: 79 is something else
    {"total grid export",       81, 82, ENERGY_EXPORTED},       // VERIFY
    {"total load",              85, 86, ENERGY_HOME},           // VERIFY
    {"total PV",                96, 97, ENERGY_SOLAR},          // VERIFY
};

// ---- The two models ---------------------------------------------------------

struct Model {
    const Register       (&registers)[REG_TOTAL];
    const EnergyRegister (&energy)[ENERGY_COUNT];
    uint16_t             energyFirst;      // all counters are fetched in one read
    uint16_t             energyRegisters;
};

const uint16_t ENERGY_MAX_BLOCK = 26;
const Model MODEL_THREE_PHASE = {THREE_PHASE, THREE_PHASE_ENERGY, 516, 535 - 516 + 1};
const Model MODEL_SINGLE_PHASE = {SINGLE_PHASE, SINGLE_PHASE_ENERGY, 72, 97 - 72 + 1};
static_assert(535 - 516 + 1 <= ENERGY_MAX_BLOCK && 97 - 72 + 1 <= ENERGY_MAX_BLOCK, "block too small");

const uint8_t ENERGY_FUNCTION = 3;
const double  MAX_PLAUSIBLE_KWH = 1.0e8;              // rejects "no value" patterns such as all ones
const float   MAX_NEGATIVE_LOAD_NOISE_KW = 0.05f;

class DeyeDriver : public InverterDriver {
public:
    explicit DeyeDriver(const Settings& s)
        : _client(modbusCreateClient(s)),
          _model(s.deyePhase == DEYE_SINGLE_PHASE ? MODEL_SINGLE_PHASE : MODEL_THREE_PHASE),
          _useCt(s.deyePhase == DEYE_SINGLE_PHASE && s.deyeGrid == DEYE_GRID_CT) {}
    const char* name() override { return "Deye"; }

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
            const Register& reg = (i == REG_GRID && _useCt) ? SINGLE_PHASE_CT : _model.registers[i];
            if (!readValue(reg, value[i], d)) return false;
        }
        return publish(value, d);
    }

    EnergyResult readEnergy(EnergyCounters& out, char* status, size_t statusSize) override {
        uint16_t words[ENERGY_MAX_BLOCK];
        ModbusStatus read = _client->read(ENERGY_FUNCTION, _model.energyFirst, _model.energyRegisters, words);
        if (read != MODBUS_OK) {
            modbusStatusText(read, _client->exceptionCode(), status, statusSize);
            return ENERGY_FAILED;
        }
        EnergyCounters result = {};
        for (const EnergyRegister& reg : _model.energy) {
            uint32_t raw = (uint32_t)words[reg.high - _model.energyFirst] << 16
                         | words[reg.low - _model.energyFirst];
            double kwh = (double)raw / 10.0;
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
        ModbusStatus status = _client->read(reg.function, reg.address, reg.count, &raw);
        if (status != MODBUS_OK) {
            char text[sizeof(d.status)];
            modbusStatusText(status, _client->exceptionCode(), text, sizeof(text));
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

    std::unique_ptr<ModbusClient> _client;              // TCP or RS485
    const Model&    _model;
    const bool      _useCt;
};

}  // namespace

InverterDriver* createDeyeDriver(const Settings& s) { return new DeyeDriver(s); }
