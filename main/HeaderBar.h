// HeaderBar.h - the bar across the top of the three swipe screens:
// inverter name, page dots, live state. LVGL task only (or while holding lvgl_port_lock).
#pragma once

#include "lvgl_port.h"
#include "Theme.h"

const lv_coord_t HEADER_H = 60;
const int        HEADER_PAGE_COUNT = 3;

struct HeaderBar {
    lv_obj_t* stateText;
    lv_obj_t* stateDot;
};

// 'page' (0-based) is the dot drawn filled. The right end leaves room for the gear button.
void headerBarCreate(HeaderBar& bar, lv_obj_t* screen, const char* title, int page);

void headerBarSetState(HeaderBar& bar, const char* text, uint32_t color);
