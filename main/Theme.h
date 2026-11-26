// Theme.h - every colour used on the screens. web_page.html repeats the surface colours.
#pragma once

#include "lvgl_port.h"

// Surfaces and text
const uint32_t THEME_BG      = 0x101820;
const uint32_t THEME_PANEL   = 0x1f2937;    // tiles, circles, fields, keyboard keys
const uint32_t THEME_TRACK   = 0x374151;    // arc and ring backgrounds, field borders
const uint32_t THEME_BUTTON  = 0x4a5568;
const uint32_t THEME_TEXT    = 0xffffff;
const uint32_t THEME_MUTED   = 0x9ca3af;    // captions, and anything idle

// What the colours mean (the dashboard's palette, used on every screen)
const uint32_t THEME_SOLAR     = 0xffd54f;  // yellow
const uint32_t THEME_IMPORT    = 0xef4444;  // red
const uint32_t THEME_EXPORT    = 0x4caf50;  // green
const uint32_t THEME_CHARGE    = 0x4caf50;  // green
const uint32_t THEME_DISCHARGE = 0xff9800;  // orange
const uint32_t THEME_LOAD      = 0xffffff;

// Messages and warnings
const uint32_t THEME_ERROR   = 0xef4444;
const uint32_t THEME_OK      = 0x4caf50;
const uint32_t THEME_DANGER  = 0xb91c1c;    // destructive button

// Switches LVGL's built-in widgets to the dark theme. Call before creating widgets.
void themeInit();

// LVGL's dark theme uses its own greys; these make a widget match the colours above
void themeStyleField(lv_obj_t* textArea);
void themeStyleDropdown(lv_obj_t* dropdown);
void themeStyleKeyboard(lv_obj_t* keyboard);
void themeStyleMessageBox(lv_obj_t* box);
