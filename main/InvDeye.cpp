// InvDeye.cpp - Deye driver (STUB: real Modbus reads are added in the driver phase)
#include "Inverter.h"

namespace {

class DeyeDriver : public InverterDriver {
public:
    explicit DeyeDriver(const Settings& s) : _unitId(s.modbusUnitId) {}
    const char* name() override { return "Deye"; }
    bool poll(InverterData& d) override {
        (void)_unitId;
        inverterSetStatus(d, "Driver not implemented");
        return false;                       // keeps last good values
    }
private:
    uint8_t _unitId;
};

}  // namespace

InverterDriver* createDeyeDriver(const Settings& s) { return new DeyeDriver(s); }
