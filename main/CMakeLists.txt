idf_component_register(
    SRCS main.cpp Board.cpp UI.cpp SettingsUI.cpp NetManager.cpp CaptiveDns.cpp WebConfig.cpp ModbusTcp.cpp ModbusRtu.cpp ModbusClient.cpp Passcode.cpp PasscodeUI.cpp PowerFlowUI.cpp
         Cards.cpp HeaderBar.cpp DashboardUI.cpp font_num_80.c font_num_64.c EnergyUI.cpp EnergyDay.cpp Clock.cpp Theme.cpp
         Settings.cpp Inverter.cpp InvSim.cpp InvDeye.cpp InvGoodWe.cpp InvSigenergy.cpp
         PollTask.cpp OtaUpdate.cpp OtaUI.cpp OtaOnline.cpp UpdateManifest.cpp
    INCLUDE_DIRS .
    EMBED_TXTFILES web_page.html
    PRIV_REQUIRES waveshare lvgl nvs_flash esp_wifi esp_netif esp_event esp_timer
                  esp_http_server json lwip esp_driver_uart
                  app_update esp_partition esp_app_format bootloader_support esp_http_client mbedtls)
