// InvGoodWe.cpp - GoodWe driver (STUB: real Modbus reads are added in the driver phase)
#include "Inverter.h"

namespace {

class GoodweDriver : public InverterDriver {
public:
    explicit GoodweDriver(const Settings& s) : _unitId(s.modbusUnitId) {}
    const char* name() override { return "GoodWe"; }
    bool poll(InverterData& d) override {
        (void)_unitId;
        inverterSetStatus(d, "Driver not implemented");
        return false;                       // keeps last good values
    }
private:
    uint8_t _unitId;
};

}  // namespace

InverterDriver* createGoodweDriver(const Settings& s) { return new GoodweDriver(s); }
