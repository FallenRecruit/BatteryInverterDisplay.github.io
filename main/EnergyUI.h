// EnergyUI.h - today's energy totals (third screen)
#pragma once

#include "lvgl_port.h"
#include "Inverter.h"
#include "PollTask.h"

// All functions: LVGL task only (or while holding lvgl_port_lock).

// Builds the screen without showing it. Call once.
lv_obj_t* energyCreate();

// 'live' supplies the battery charge level and the inverter type's name comes from settings
void energyUpdate(const EnergyView& energy, const InverterData& live);
