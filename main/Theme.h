// Theme.h - every colour used on the screens. web_page.html repeats the surface colours.
#pragma once

#include "lvgl_port.h"

// Surfaces and text (the palette of the user's first version of this display)
const uint32_t THEME_BG      = 0x0a0e14;
const uint32_t THEME_HEADER  = 0x121822;    // header bar and the inverter hub
const uint32_t THEME_PANEL   = 0x181f2b;    // tiles, cards, circles, fields, keyboard keys
const uint32_t THEME_TRACK   = 0x2d3748;    // bar and ring backgrounds, idle lines, field borders
const uint32_t THEME_BUTTON  = 0x3d4a60;
const uint32_t THEME_TEXT    = 0xebf0f8;
const uint32_t THEME_MUTED   = 0x8c98aa;    // captions, and anything idle

// What the colours mean (used on every screen)
const uint32_t THEME_SOLAR     = 0xffc400;  // yellow
const uint32_t THEME_IMPORT    = 0xff6363;  // red
const uint32_t THEME_EXPORT    = 0x46dc78;  // green
const uint32_t THEME_LOAD      = 0xaa87ff;  // purple
const uint32_t THEME_BATTERY   = 0x3cbeff;  // blue: battery power and time
const uint32_t THEME_CHARGE    = THEME_BATTERY;
const uint32_t THEME_DISCHARGE = THEME_BATTERY;

// Messages, warnings and the battery level
const uint32_t THEME_ERROR   = 0xff6363;
const uint32_t THEME_WARN    = 0xffaa28;    // orange
const uint32_t THEME_OK      = 0x46dc78;
const uint32_t THEME_DANGER  = 0xb91c1c;    // destructive button

// Large number fonts, digits and text (see tools/make_font.ps1)
LV_FONT_DECLARE(font_num_80);
LV_FONT_DECLARE(font_num_64);

// Switches LVGL's built-in widgets to the dark theme. Call before creating widgets.
void themeInit();

// LVGL's dark theme uses its own greys; these make a widget match the colours above
void themeStyleField(lv_obj_t* textArea);
void themeStyleDropdown(lv_obj_t* dropdown);
void themeStyleKeyboard(lv_obj_t* keyboard);
void themeStyleMessageBox(lv_obj_t* box);
