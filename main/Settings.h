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

// Which of GoodWe's two sets of grid import/export totals Energy Today uses
enum GoodweGridSource : uint8_t {
    GOODWE_GRID_METER    = 0,   // the smart meter: what crosses the grid connection
    GOODWE_GRID_INVERTER = 1    // the inverter's own counters: what crosses its AC port
};

// Deye uses different registers for the two families
enum DeyePhase : uint8_t {
    DEYE_THREE_PHASE  = 0,
    DEYE_SINGLE_PHASE = 1
};

// Single-phase Deye has two candidate grid power registers
enum DeyeGridSource : uint8_t {
    DEYE_GRID_POWER = 0,   // register 169, "grid power"
    DEYE_GRID_CT    = 1    // register 172, the external CT clamp
};

// How the display reaches the inverter
enum ModbusLink : uint8_t {
    MODBUS_LINK_TCP   = 0,
    MODBUS_LINK_RS485 = 1   // Modbus RTU on the board's RS485 port
};

enum RtuParity : uint8_t { RTU_PARITY_NONE = 0, RTU_PARITY_EVEN = 1, RTU_PARITY_ODD = 2 };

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
    uint8_t  timeZone;          // index for settingsTimeZoneName/Rule, 0 = UTC
    uint8_t  goodweGrid;        // GoodweGridSource
    uint8_t  deyePhase;         // DeyePhase
    uint8_t  deyeGrid;          // DeyeGridSource, single-phase only
    uint8_t  modbusLink;        // ModbusLink
    uint8_t  rtuBaud;           // index for settingsRtuBaud(), 0 = 9600
    uint8_t  rtuParity;         // RtuParity
    uint8_t  apEnabled;         // 1 (default): the setup network may start; 0: it never starts
    char     updateUrl[128];    // https address of manifest.json for "Check for updates"; empty = off
};

// Where "Check for updates" looks unless the user changes it (the project's GitHub Pages)
#define SETTINGS_DEFAULT_UPDATE_URL "https://fallenrecruit.github.io/BatteryInverterDisplay.github.io/firmware/manifest.json"

extern Settings g_settings;

// nvs_flash_init() must have succeeded before load/save/reset.
void        settingsDefaults(Settings& s);
void        settingsSanitize(Settings& s);   // clamp/terminate everything to valid values
bool        settingsLoad();                  // fills g_settings; returns false if NVS could not be opened
bool        settingsSave();
void        settingsReset();                 // erase NVS and restore defaults in g_settings

// The web server and the touch screen both change settings. Use these once tasks are
// running. settingsCommit() writes flash, so never call it from the LVGL task.
void        settingsGetCopy(Settings& out);
bool        settingsCommit(const Settings& next);    // replace and save; keeps old values on failure

// Applies a WiFi name/password edit to s. A blank password keeps the saved one, but
// only for the same network. Returns an error message, or nullptr when accepted.
const char* settingsApplyWifi(Settings& s, const char* ssid, const char* pass);

uint8_t     settingsTimeZoneCount();
const char* settingsTimeZoneName(uint8_t index);    // out of range gives UTC
const char* settingsTimeZoneRule(uint8_t index);    // POSIX TZ string with daylight saving

uint8_t     settingsRtuBaudCount();
uint32_t    settingsRtuBaud(uint8_t index);         // out of range gives 9600

uint8_t     settingsDefaultUnitId(uint8_t inverterType);
const char* inverterTypeName(uint8_t inverterType);

#endif
