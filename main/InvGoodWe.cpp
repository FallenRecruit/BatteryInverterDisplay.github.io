// InvGoodWe.cpp - GoodWe ET over plain Modbus TCP (not the native UDP protocol)
//
// Register layout follows the community library github.com/marcelblijleven/goodwe (et.py),
// not a GoodWe document. Power directions are not stated there. All of it is UNVERIFIED
// until checked against GoodWe documents or a real inverter.
#include "Inverter.h"
#include "ModbusTcp.h"
#include "NetManager.h"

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
};
enum RegisterIndex { REG_SOC, REG_BATTERY, REG_METER, REG_LOAD, REG_PV1, REG_PV2, REG_PV3, REG_PV4, REG_TOTAL };
static_assert(sizeof(REGISTERS) / sizeof(REGISTERS[0]) == REG_TOTAL, "table and index differ");

const float    MAX_NEGATIVE_LOAD_NOISE_KW = 0.05f;
const uint32_t PV_NOT_AVAILABLE = 0xFFFFFFFF;        // VERIFY: unused PV input

class GoodweDriver : public InverterDriver {
public:
    explicit GoodweDriver(const Settings& s) : _client(s.inverterIp, s.inverterPort, s.modbusUnitId) {}
    const char* name() override { return "GoodWe"; }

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

private:
    bool readValue(const Register& reg, float& out, InverterData& d) {
        uint16_t words[2] = {0, 0};
        ModbusStatus status = _client.read(reg.function, reg.address, reg.count, words);
        if (status != MODBUS_OK) {
            char text[sizeof(d.status)];
            modbusStatusText(status, _client.exceptionCode(), text, sizeof(text));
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
        inverterSetStatus(d, "OK");
        return true;
    }

    ModbusTcpClient _client;                            // stays connected between polls
};

}  // namespace

InverterDriver* createGoodweDriver(const Settings& s) { return new GoodweDriver(s); }
