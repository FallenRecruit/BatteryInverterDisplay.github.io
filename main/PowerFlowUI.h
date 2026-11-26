// PowerFlowUI.h - animated power flow diagram (second dashboard screen)
#pragma once

#include "lvgl_port.h"
#include "Inverter.h"

// All functions: LVGL task only (or while holding lvgl_port_lock).

// Builds the screen without showing it. Call once.
lv_obj_t* powerFlowCreate();

// stale: the data is too old to trust, so values fade and the moving dots stop
void powerFlowUpdate(const InverterData& d, bool stale);
