// PollTask.h - background polling of the selected inverter driver
// The poll task never touches LVGL. The UI copies the data with pollTaskGetData().
#ifndef POLL_TASK_H
#define POLL_TASK_H

#include "EnergyDay.h"
#include "Inverter.h"

// Call once after settingsLoad(). Creates the mutex and the task (core 0).
bool pollTaskStart();

// Thread-safe copy of the latest data. Always fills 'out' (status explains problems).
void pollTaskGetData(InverterData& out);

enum EnergyState : uint8_t {
    ENERGY_WAITING_CLOCK,    // no internet time yet
    ENERGY_WAITING_DATA,     // no successful energy reading yet today
    ENERGY_READY,
    ENERGY_NOT_AVAILABLE     // this driver cannot read energy totals
};

struct EnergyView {
    EnergyState state;
    bool        haveTotals;              // today[] belongs to the current day
    double      today[ENERGY_COUNT];     // kWh
    uint16_t    sinceMinute;             // totals count from this minute of today; 0 = midnight
    uint32_t    updatedMillis;           // last successful energy reading
    char        status[32];              // reason when a reading failed, otherwise empty
};

// Thread-safe copy of today's energy totals
void pollTaskGetEnergy(EnergyView& out);

#endif
