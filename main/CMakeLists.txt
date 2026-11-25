idf_component_register(
    SRCS main.cpp Board.cpp StabilityUI.cpp WifiTest.cpp
    INCLUDE_DIRS .
    PRIV_REQUIRES waveshare lvgl nvs_flash esp_wifi esp_netif esp_event esp_timer)
