// StabilityUI.h - stage 1 test screen. Fixed edges and bands make any picture shift obvious.
#pragma once

#include "lvgl_port.h"

// Call once, while holding lvgl_port_lock().
void stabilityUiInit();
