// PollTask.h - background polling of the selected inverter driver
// The poll task never touches LVGL. The UI copies the data with pollTaskGetData().
#ifndef POLL_TASK_H
#define POLL_TASK_H

#include "Inverter.h"

// Call once after settingsLoad(). Creates the mutex and the task (core 0).
bool pollTaskStart();

// Thread-safe copy of the latest data. Always fills 'out' (status explains problems).
void pollTaskGetData(InverterData& out);

#endif
