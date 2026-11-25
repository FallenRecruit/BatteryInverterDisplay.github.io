// InvSigenergy.cpp - Sigenergy driver (STUB: real Modbus reads are added in the driver phase)
#include "Inverter.h"

namespace {

class SigenergyDriver : public InverterDriver {
public:
    explicit SigenergyDriver(const Settings& s) : _unitId(s.modbusUnitId) {}
    const char* name() override { return "Sigenergy"; }
    bool poll(InverterData& d) override {
        (void)_unitId;
        inverterSetStatus(d, "Driver not implemented");
        return false;                       // keeps last good values
    }
private:
    uint8_t _unitId;
};

}  // namespace

InverterDriver* createSigenergyDriver(const Settings& s) { return new SigenergyDriver(s); }
