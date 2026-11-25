// WifiTest.h - stage 1: exercise WiFi and flash writes while the screen is watched
#pragma once

#include <stddef.h>

#define TEST_AP_SSID     "InverterDisplay-Setup"
#define TEST_AP_PASSWORD "inverter123"

enum WifiTestCommand {
    CMD_WIFI_OFF,
    CMD_SETUP_AP,
    CMD_HOME_WIFI,       // uses the saved network
    CMD_NEW_NETWORK,     // save ssid/pass, then join
    CMD_SCAN,
    CMD_FLASH_WRITES
};

struct WifiTestStatus {
    char state[96];      // current WiFi mode and link
    char event[96];      // result of the last action
    char savedSsid[33];
};

void wifiTestStart();    // call once after nvs_flash_init(); restores the last mode

// Non-blocking, safe from the LVGL task. ssid/pass are only used by CMD_NEW_NETWORK.
void wifiTestSend(WifiTestCommand command, const char* ssid = "", const char* pass = "");

void wifiTestGetStatus(WifiTestStatus& out);
