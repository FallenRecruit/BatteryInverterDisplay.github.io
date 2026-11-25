// Board.h - Board init and backlight helpers
// Waveshare ESP32-S3-Touch-LCD-7B

#ifndef BOARD_H
#define BOARD_H

#include "lvgl_port.h"  // Pulls in all Waveshare headers. Never include gt911.h directly.

// Init order is fixed: touch (starts I2C + IO expander) -> RGB panel -> LVGL -> backlight on.
void boardInit();

// Backlight on/off = expander IO2 (digital). Use boardBlOff() only from an explicit user action.
void boardBlOn();
void boardBlOff();

// Brightness percent via the expander PWM register, clamped to 5..100 so the screen can
// never be dimmed to black by mistake. 100 = brightest (the hardware value is inverted).
void boardSetBacklightPct(uint8_t pct);

#endif // BOARD_H
