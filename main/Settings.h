// Settings.h - persistent configuration (NVS)
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stddef.h>
#include <stdint.h>

enum InverterType : uint8_t {
    INV_SIGENERGY = 0,
    INV_DEYE      = 1,
    INV_GOODWE    = 2,
    INV_SIM       = 3     // simulation, used until the user picks a real inverter
};

struct Settings {
    char     wifiSsid[33];      // empty = not configured -> AP setup mode
    char     wifiPass[65];
    uint8_t  inverterType;
    char     inverterIp[16];
    uint16_t inverterPort;
    uint8_t  modbusUnitId;
    uint8_t  pollSeconds;       // 1..60
    float    batteryCapacityKwh;
    float    minSocPct;
    float    maxSocPct;
    char     deviceName[32];
    uint8_t  backlightPct;      // 5..100
};

extern Settings g_settings;

// nvs_flash_init() must have succeeded before load/save/reset.
void        settingsDefaults(Settings& s);
void        settingsSanitize(Settings& s);   // clamp/terminate everything to valid values
bool        settingsLoad();                  // fills g_settings; returns false if NVS could not be opened
bool        settingsSave();
void        settingsReset();                 // erase NVS and restore defaults in g_settings

uint8_t     settingsDefaultUnitId(uint8_t inverterType);
const char* inverterTypeName(uint8_t inverterType);

#endif
