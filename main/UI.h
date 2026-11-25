// UI.h - LVGL dashboard
#ifndef UI_H
#define UI_H

#include "lvgl_port.h"

// Build the dashboard and start its refresh timer. Call once, while holding lvgl_port_lock().
void uiInit();

#endif // UI_H
