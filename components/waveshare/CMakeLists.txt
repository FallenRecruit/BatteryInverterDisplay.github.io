# Waveshare drivers, copied unchanged. arduino_shim supplies the three calls gt911.cpp needs.
idf_component_register(
    SRCS gt911.cpp i2c.cpp io_extension.cpp lvgl_port.cpp rgb_lcd_port.cpp touch.cpp
    INCLUDE_DIRS .
    PRIV_INCLUDE_DIRS arduino_shim
    REQUIRES lvgl esp_lcd esp_driver_gpio esp_driver_i2c driver esp_timer heap log freertos)
