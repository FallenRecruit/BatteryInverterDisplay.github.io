// Cards.h - the pieces the screens are built from: cards with a coloured stripe, a value with
// its unit, the centre circle and the lines to it. LVGL task only (or while holding lvgl_port_lock).
#pragma once

#include "lvgl_port.h"
#include "Theme.h"

// The centre circle of the Power Flow and Energy Today screens
const lv_coord_t HUB_X = 512;
const lv_coord_t HUB_Y = 323;
const lv_coord_t HUB_R = 60;

lv_obj_t* uiLabel(lv_obj_t* parent, const char* text, const lv_font_t* font, uint32_t color);

// A plain rectangle or circle that never takes touches, so swipes reach the screen
lv_obj_t* uiShape(lv_obj_t* parent, lv_coord_t w, lv_coord_t h, lv_coord_t radius, uint32_t color);

// Set text or colour only when it differs, so LVGL does not redraw for nothing
void uiSetText(lv_obj_t* label, const char* text);
void uiSetTextColor(lv_obj_t* label, uint32_t color);
void uiSetBgColor(lv_obj_t* shape, uint32_t color);

// A new, empty, non-scrolling screen
lv_obj_t* uiScreen();

struct Card {
    lv_obj_t* box;
    lv_obj_t* stripe;
    lv_obj_t* title;
};

Card cardCreate(lv_obj_t* screen, const char* title, lv_coord_t x, lv_coord_t y,
                lv_coord_t w, lv_coord_t h, uint32_t stripeColor);

// A 48 px number with its unit after it; the two are centred as a pair
struct CardValue {
    lv_obj_t* value;
    lv_obj_t* unit;
};

// 'centreX' is measured from the middle of the card, 'y' from its top. Starts as "--".
CardValue cardValueCreate(const Card& card, const char* unit, uint32_t color,
                          lv_coord_t centreX, lv_coord_t y);
void cardValueSet(CardValue& v, const char* text);

lv_obj_t* hubCreate(lv_obj_t* screen, const char* text);

// A thick straight line, grey until made active. LVGL keeps a pointer to 'points'.
lv_obj_t* linkCreate(lv_obj_t* screen, const lv_point_t points[2]);

// Active lines show a dimmed version of the colour
void linkSetColor(lv_obj_t* link, uint32_t color, bool active);
