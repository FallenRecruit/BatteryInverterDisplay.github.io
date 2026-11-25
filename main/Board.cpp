// Board.cpp - Board initialisation for Waveshare ESP32-S3-Touch-LCD-7B

#include "Board.h"

void boardInit() {
    static esp_lcd_touch_handle_t tp = NULL;
    static esp_lcd_panel_handle_t panel = NULL;

    tp = touch_gt911_init();                     // 1st: sets up I2C bus + IO expander
    panel = waveshare_esp32_s3_rgb_lcd_init();   // 2nd: RGB panel (framebuffers in PSRAM)
    ESP_ERROR_CHECK(lvgl_port_init(panel, tp));  // 3rd: LVGL, touch input, LVGL task

    boardBlOn();                                 // backlight on, once, at the end
}

void boardBlOn() {
    wavesahre_rgb_lcd_bl_on();    // IO_EXTENSION_Output(IO_EXTENSION_IO_2, 1)
}

void boardBlOff() {
    wavesahre_rgb_lcd_bl_off();   // IO_EXTENSION_Output(IO_EXTENSION_IO_2, 0)
}

void boardSetBacklightPct(uint8_t pct) {
    if (pct > 100) pct = 100;
    if (pct < 5) pct = 5;             // never dim to black
    // Waveshare slider examples pass 100 - brightness: 0 = full, higher = darker
    IO_EXTENSION_Pwm_Output(100 - pct);
}
