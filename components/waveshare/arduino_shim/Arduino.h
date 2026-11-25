// Arduino.h - NOT the Arduino library. The unchanged Waveshare gt911.cpp includes
// this name and uses only delay(), pinMode(pin, OUTPUT) and digitalWrite().
#pragma once

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define OUTPUT GPIO_MODE_INPUT_OUTPUT

static inline void delay(uint32_t ms) {
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static inline void pinMode(gpio_num_t pin, gpio_mode_t mode) {
    gpio_reset_pin(pin);
    gpio_set_pull_mode(pin, GPIO_FLOATING);
    gpio_set_direction(pin, mode);
}

static inline void digitalWrite(gpio_num_t pin, uint32_t level) {
    gpio_set_level(pin, level);
}
