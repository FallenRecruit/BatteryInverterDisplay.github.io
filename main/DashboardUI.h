// DashboardUI.h - the six tiles of the first screen
// LVGL task only (or while holding lvgl_port_lock).
#pragma once

#include "lvgl_port.h"
#include "Inverter.h"

// Adds the tiles to 'screen', below the header bar. Values start as "--".
void dashboardCreate(lv_obj_t* screen);

// Does nothing to the values until d.valid; 'stale' fades them
void dashboardUpdate(const InverterData& d, bool stale);
