// InvSigenergy.cpp - Sigenergy plant data over Modbus TCP (unit 247)
//
// Addresses, types, gains and power directions are from the "Sigenergy Modbus Protocol"
// V2.7 (2025-05-23), plant running information table. UNVERIFIED on real hardware.
// V2.7 has no live house load register: load is calculated as plant active + grid power.
// That ignores third-party solar and Sigenergy AC EV chargers.
// The protocol asks for at least 1 s between requests, so each poll makes ONE block read.
// Energy totals take two more reads, each sent at least 1.1 s after the request before it.
#include "Inverter.h"
#include "ModbusClient.h"
#include "NetManager.h"
#include <memory>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

struct Register {
    const char* name;
    uint8_t     function;    // VERIFY: V2.7 contradicts itself (sec. 4.1 says 0x04, sec. 6.1 says 0x03)
    uint16_t    address;
    uint8_t     count;       // 1 or 2 registers; with 2, the first is the high word
    bool        isSigned;
    float       scale;       // raw * scale = value, % or kW
};

const Register REGISTERS[] = {
    {"grid sensor status", 4, 30004, 1, false, 1.0f},     // VERIFY: 1 = connected
    {"grid power",         4, 30005, 2, true,  0.001f},   // VERIFY: kW, + = importing
    {"on/off grid",        4, 30009, 1, false, 1.0f},     // VERIFY: 0 on, 1 off (auto), 2 off (manual)
    {"battery SoC",        4, 30014, 1, false, 0.1f},     // VERIFY: %
    {"plant active power", 4, 30031, 2, true,  0.001f},   // VERIFY: kW
    {"PV power",           4, 30035, 2, true,  0.001f},   // VERIFY: kW
    {"battery power",      4, 30037, 2, true,  0.001f},   // VERIFY: kW, + = charging
};
enum RegisterIndex { REG_GRID_STATUS, REG_GRID, REG_GRID_MODE, REG_SOC, REG_PLANT, REG_PV, REG_BATTERY, REG_TOTAL };
static_assert(sizeof(REGISTERS) / sizeof(REGISTERS[0]) == REG_TOTAL, "table and index differ");

const uint8_t  BLOCK_FUNCTION = 4;
const uint16_t BLOCK_FIRST = 30004;
const uint16_t BLOCK_COUNT = 30038 - BLOCK_FIRST + 1;    // up to the end of battery power
const float    MAX_NEGATIVE_NOISE_KW = 0.05f;

// All-time energy counters: V2.7 "plant running information", all U64, kWh * 100. VERIFY.
struct EnergyRegister { const char* name; uint16_t address; EnergyIndex index; };
const EnergyRegister ENERGY_REGISTERS[] = {
    {"PV total generation",   30088, ENERGY_SOLAR},        // VERIFY
    {"total load use",        30094, ENERGY_HOME},         // VERIFY
    {"battery total charged", 30200, ENERGY_CHARGED},      // VERIFY
    {"battery total discharged", 30204, ENERGY_DISCHARGED},// VERIFY
    {"total imported",        30216, ENERGY_IMPORTED},     // VERIFY
    {"total exported",        30220, ENERGY_EXPORTED},     // VERIFY
};
struct EnergyBlock { uint16_t first; uint16_t count; };
const EnergyBlock ENERGY_BLOCKS[] = {{30088, 10}, {30200, 24}};
const uint16_t ENERGY_MAX_BLOCK = 24;
const uint32_t REQUEST_GAP_MS = 1100;
const double   MAX_PLAUSIBLE_KWH = 1.0e9;      // rejects "no value" patterns such as all ones

class SigenergyDriver : public InverterDriver {
public:
    explicit SigenergyDriver(const Settings& s) : _client(modbusCreateClient(s)) {}
    const char* name() override { return "Sigenergy"; }

    // d is only changed (apart from the status) when the read worked and is plausible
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
        uint16_t block[BLOCK_COUNT];
        ModbusStatus status = _client->read(BLOCK_FUNCTION, BLOCK_FIRST, BLOCK_COUNT, block);
        if (status != MODBUS_OK) {
            char text[sizeof(d.status)];
            modbusStatusText(status, _client->exceptionCode(), text, sizeof(text));
            inverterSetStatus(d, text);
            return false;
        }
        float value[REG_TOTAL];
        for (int i = 0; i < REG_TOTAL; i++) value[i] = decode(REGISTERS[i], block) * REGISTERS[i].scale;
        return publish(value, d);
    }

    EnergyResult readEnergy(EnergyCounters& out, char* status, size_t statusSize) override {
        EnergyCounters result = {};
        for (const EnergyBlock& block : ENERGY_BLOCKS) {
            vTaskDelay(pdMS_TO_TICKS(REQUEST_GAP_MS));
            uint16_t words[ENERGY_MAX_BLOCK];
            ModbusStatus read = _client->read(BLOCK_FUNCTION, block.first, block.count, words);
            if (read != MODBUS_OK) {
                modbusStatusText(read, _client->exceptionCode(), status, statusSize);
                return ENERGY_FAILED;
            }
            if (!decodeEnergy(block, words, result)) {
                strlcpy(status, "Energy value out of range", statusSize);
                return ENERGY_FAILED;
            }
        }
        out = result;
        return ENERGY_OK;
    }

private:
    static bool decodeEnergy(const EnergyBlock& block, const uint16_t* words, EnergyCounters& out) {
        for (const EnergyRegister& reg : ENERGY_REGISTERS) {
            if (reg.address < block.first || reg.address >= block.first + block.count) continue;
            const uint16_t* w = words + (reg.address - block.first);
            uint64_t raw = (uint64_t)w[0] << 48 | (uint64_t)w[1] << 32 | (uint64_t)w[2] << 16 | w[3];
            double kwh = (double)raw / 100.0;
            if (kwh > MAX_PLAUSIBLE_KWH) return false;
            out.kwh[reg.index] = kwh;
        }
        return true;
    }

    static float decode(const Register& reg, const uint16_t (&block)[BLOCK_COUNT]) {
        const uint16_t* words = block + (reg.address - BLOCK_FIRST);
        if (reg.count == 1) return reg.isSigned ? (float)(int16_t)words[0] : (float)words[0];
        uint32_t raw = (uint32_t)words[0] << 16 | words[1];
        return reg.isSigned ? (float)(int32_t)raw : (float)raw;
    }

    static bool fail(InverterData& d, const char* reason) {
        inverterSetStatus(d, reason);
        return false;
    }

    // Sigenergy's directions already match the display's
    static bool publish(const float (&value)[REG_TOTAL], InverterData& d) {
        float load = value[REG_PLANT] + value[REG_GRID];
        if (value[REG_GRID_STATUS] != 1.0f)              return fail(d, "Grid sensor not connected");
        if (value[REG_SOC] > 100.0f)                     return fail(d, "Sigenergy SoC out of range");
        if (value[REG_PV] < -MAX_NEGATIVE_NOISE_KW)      return fail(d, "Sigenergy PV out of range");
        if (load < -MAX_NEGATIVE_NOISE_KW)               return fail(d, "Sigenergy load out of range");

        d.socPct    = value[REG_SOC];
        d.gridKw    = value[REG_GRID];
        d.batteryKw = value[REG_BATTERY];
        d.solarKw   = value[REG_PV] > 0.0f ? value[REG_PV] : 0.0f;
        d.loadKw    = load > 0.0f ? load : 0.0f;
        d.gridMode  = gridMode(value[REG_GRID_MODE]);
        inverterSetStatus(d, "OK");
        return true;
    }

    static GridMode gridMode(float raw) {
        if (raw == 0.0f) return GRID_MODE_ON_GRID;
        return raw == 1.0f || raw == 2.0f ? GRID_MODE_OFF_GRID : GRID_MODE_UNKNOWN;
    }

    std::unique_ptr<ModbusClient> _client;              // TCP or RS485
};

}  // namespace

InverterDriver* createSigenergyDriver(const Settings& s) { return new SigenergyDriver(s); }
