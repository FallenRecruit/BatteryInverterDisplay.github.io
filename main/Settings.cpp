// Settings.cpp
#include "Settings.h"
#include "UpdateManifest.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include <string.h>

Settings g_settings;

static SemaphoreHandle_t s_mutex;     // created by settingsLoad(), before other tasks start

static const char* NVS_NS = "invdisp";

static void copyStr(char* dst, size_t n, const char* src) {
    strncpy(dst, src, n - 1);
    dst[n - 1] = '\0';
}

// The saved setting is the position in this list: only ever add to the end.
struct TimeZoneChoice { const char* name; const char* rule; };
static const TimeZoneChoice TIME_ZONES[] = {
    {"UTC",                "UTC0"},
    {"Perth",              "AWST-8"},
    {"Darwin",             "ACST-9:30"},
    {"Adelaide",           "ACST-9:30ACDT,M10.1.0,M4.1.0/3"},
    {"Brisbane",           "AEST-10"},
    {"Sydney/Melbourne",   "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"New Zealand",        "NZST-12NZDT,M9.5.0,M4.1.0/3"},
    {"Singapore/HK",       "<+08>-8"},
    {"India",              "IST-5:30"},
    {"Japan",              "JST-9"},
    {"South Africa",       "SAST-2"},
    {"Central Europe",     "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"UK/Ireland",         "GMT0BST,M3.5.0/1,M10.5.0"},
    {"US Eastern",         "EST5EDT,M3.2.0,M11.1.0"},
    {"US Central",         "CST6CDT,M3.2.0,M11.1.0"},
    {"US Mountain",        "MST7MDT,M3.2.0,M11.1.0"},
    {"US Pacific",         "PST8PDT,M3.2.0,M11.1.0"},
    // Tasmania: daylight saving from the first Sunday in October to the first Sunday in April
    {"Hobart",             "AEST-10AEDT,M10.1.0,M4.1.0/3"},
};

uint8_t settingsTimeZoneCount() { return sizeof(TIME_ZONES) / sizeof(TIME_ZONES[0]); }

static const TimeZoneChoice& timeZoneAt(uint8_t index) {
    return TIME_ZONES[index < settingsTimeZoneCount() ? index : 0];
}

const char* settingsTimeZoneName(uint8_t index) { return timeZoneAt(index).name; }
const char* settingsTimeZoneRule(uint8_t index) { return timeZoneAt(index).rule; }

// The saved setting is the position in this list: only ever add to the end
static const uint32_t RTU_BAUDS[] = {9600, 19200, 38400, 57600, 115200};

uint8_t settingsRtuBaudCount() { return sizeof(RTU_BAUDS) / sizeof(RTU_BAUDS[0]); }

uint32_t settingsRtuBaud(uint8_t index) {
    return RTU_BAUDS[index < settingsRtuBaudCount() ? index : 0];
}

uint8_t settingsDefaultUnitId(uint8_t t) {
    switch (t) {
        case INV_SIGENERGY: return 247;
        case INV_GOODWE:    return 247;
        default:            return 1;   // Deye, Simulation
    }
}

const char* inverterTypeName(uint8_t t) {
    switch (t) {
        case INV_SIGENERGY: return "Sigenergy";
        case INV_DEYE:      return "Deye";
        case INV_GOODWE:    return "GoodWe";
        case INV_SIM:       return "Simulation";
        default:            return "Unknown";
    }
}

void settingsDefaults(Settings& s) {
    memset(&s, 0, sizeof(s));
    s.inverterType = INV_SIM;
    copyStr(s.inverterIp, sizeof(s.inverterIp), "192.168.1.100");
    s.inverterPort = 502;
    s.modbusUnitId = settingsDefaultUnitId(INV_SIM);
    s.pollSeconds = 5;
    s.batteryCapacityKwh = 10.0f;
    s.minSocPct = 10.0f;
    s.maxSocPct = 100.0f;
    copyStr(s.deviceName, sizeof(s.deviceName), "Inverter Display");
    s.backlightPct = 80;
    s.apEnabled = 1;
    copyStr(s.updateUrl, sizeof(s.updateUrl), SETTINGS_DEFAULT_UPDATE_URL);
}

void settingsSanitize(Settings& s) {
    s.wifiSsid[sizeof(s.wifiSsid) - 1] = '\0';
    s.wifiPass[sizeof(s.wifiPass) - 1] = '\0';
    s.inverterIp[sizeof(s.inverterIp) - 1] = '\0';
    s.deviceName[sizeof(s.deviceName) - 1] = '\0';

    if (s.inverterType > INV_SIM) s.inverterType = INV_SIM;
    if (s.inverterPort == 0) s.inverterPort = 502;
    if (s.pollSeconds < 1) s.pollSeconds = 1;
    if (s.pollSeconds > 60) s.pollSeconds = 60;
    if (!(s.batteryCapacityKwh >= 0.5f)) s.batteryCapacityKwh = 10.0f;   // also catches NaN
    if (s.batteryCapacityKwh > 500.0f) s.batteryCapacityKwh = 500.0f;
    if (!(s.minSocPct >= 0.0f) || s.minSocPct > 90.0f) s.minSocPct = 10.0f;
    if (!(s.maxSocPct > s.minSocPct) || s.maxSocPct > 100.0f) s.maxSocPct = 100.0f;
    if (s.backlightPct < 5) s.backlightPct = 5;
    if (s.backlightPct > 100) s.backlightPct = 100;
    if (s.timeZone >= settingsTimeZoneCount()) s.timeZone = 0;
    if (s.goodweGrid > GOODWE_GRID_INVERTER) s.goodweGrid = GOODWE_GRID_METER;
    if (s.deyePhase > DEYE_SINGLE_PHASE) s.deyePhase = DEYE_THREE_PHASE;
    if (s.deyeGrid > DEYE_GRID_CT) s.deyeGrid = DEYE_GRID_POWER;
    if (s.modbusLink > MODBUS_LINK_RS485) s.modbusLink = MODBUS_LINK_TCP;
    if (s.rtuBaud >= settingsRtuBaudCount()) s.rtuBaud = 0;
    if (s.rtuParity > RTU_PARITY_ODD) s.rtuParity = RTU_PARITY_NONE;
    if (s.apEnabled > 1) s.apEnabled = 1;
    s.updateUrl[sizeof(s.updateUrl) - 1] = '\0';
    if (s.updateUrl[0] != '\0' && !updateUrlIsValid(s.updateUrl)) {       // https only; anything else is dropped
        copyStr(s.updateUrl, sizeof(s.updateUrl), SETTINGS_DEFAULT_UPDATE_URL);
    }
}

// Keys and value types match the Arduino version (floats are 4-byte blobs).
// Each reader leaves the value unchanged when the key is missing or unreadable.
static void readStr(nvs_handle_t h, const char* key, char* dst, size_t size) {
    char buf[96];
    size_t len = sizeof(buf);
    if (nvs_get_str(h, key, buf, &len) == ESP_OK && len <= size) memcpy(dst, buf, len);
}

static void readFloat(nvs_handle_t h, const char* key, float& dst) {
    float value;
    size_t len = sizeof(value);
    if (nvs_get_blob(h, key, &value, &len) == ESP_OK && len == sizeof(value)) dst = value;
}

static esp_err_t writeFloat(nvs_handle_t h, const char* key, float value) {
    return nvs_set_blob(h, key, &value, sizeof(value));
}

bool settingsLoad() {
    if (!s_mutex) s_mutex = xSemaphoreCreateMutex();
    configASSERT(s_mutex);
    settingsDefaults(g_settings);

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;   // RW creates the namespace

    Settings& s = g_settings;
    readStr(h, "ssid", s.wifiSsid, sizeof(s.wifiSsid));
    readStr(h, "pass", s.wifiPass, sizeof(s.wifiPass));
    nvs_get_u8(h, "type", &s.inverterType);
    readStr(h, "ip", s.inverterIp, sizeof(s.inverterIp));
    nvs_get_u16(h, "port", &s.inverterPort);
    s.modbusUnitId = settingsDefaultUnitId(s.inverterType);
    nvs_get_u8(h, "unit", &s.modbusUnitId);
    nvs_get_u8(h, "poll", &s.pollSeconds);
    readFloat(h, "capKwh", s.batteryCapacityKwh);
    readFloat(h, "minSoc", s.minSocPct);
    readFloat(h, "maxSoc", s.maxSocPct);
    readStr(h, "name", s.deviceName, sizeof(s.deviceName));
    nvs_get_u8(h, "blPct", &s.backlightPct);
    nvs_get_u8(h, "tz", &s.timeZone);
    nvs_get_u8(h, "gwGrid", &s.goodweGrid);
    nvs_get_u8(h, "dyPhase", &s.deyePhase);
    nvs_get_u8(h, "dyGrid", &s.deyeGrid);
    nvs_get_u8(h, "link", &s.modbusLink);
    nvs_get_u8(h, "rtuBaud", &s.rtuBaud);
    nvs_get_u8(h, "rtuPar", &s.rtuParity);
    nvs_get_u8(h, "apOn", &s.apEnabled);
    readStr(h, "updUrl", s.updateUrl, sizeof(s.updateUrl));
    nvs_close(h);

    settingsSanitize(s);
    return true;
}

static bool writeAll(nvs_handle_t h, const Settings& s) {
    return nvs_set_str(h, "ssid", s.wifiSsid) == ESP_OK
        && nvs_set_str(h, "pass", s.wifiPass) == ESP_OK
        && nvs_set_u8(h, "type", s.inverterType) == ESP_OK
        && nvs_set_str(h, "ip", s.inverterIp) == ESP_OK
        && nvs_set_u16(h, "port", s.inverterPort) == ESP_OK
        && nvs_set_u8(h, "unit", s.modbusUnitId) == ESP_OK
        && nvs_set_u8(h, "poll", s.pollSeconds) == ESP_OK
        && writeFloat(h, "capKwh", s.batteryCapacityKwh) == ESP_OK
        && writeFloat(h, "minSoc", s.minSocPct) == ESP_OK
        && writeFloat(h, "maxSoc", s.maxSocPct) == ESP_OK
        && nvs_set_str(h, "name", s.deviceName) == ESP_OK
        && nvs_set_u8(h, "blPct", s.backlightPct) == ESP_OK
        && nvs_set_u8(h, "tz", s.timeZone) == ESP_OK
        && nvs_set_u8(h, "gwGrid", s.goodweGrid) == ESP_OK
        && nvs_set_u8(h, "dyPhase", s.deyePhase) == ESP_OK
        && nvs_set_u8(h, "dyGrid", s.deyeGrid) == ESP_OK
        && nvs_set_u8(h, "link", s.modbusLink) == ESP_OK
        && nvs_set_u8(h, "rtuBaud", s.rtuBaud) == ESP_OK
        && nvs_set_u8(h, "rtuPar", s.rtuParity) == ESP_OK
        && nvs_set_u8(h, "apOn", s.apEnabled) == ESP_OK
        && nvs_set_str(h, "updUrl", s.updateUrl) == ESP_OK;
}

bool settingsSave() {
    settingsSanitize(g_settings);

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    bool good = writeAll(h, g_settings) && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return good;
}

void settingsReset() {
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
    settingsDefaults(g_settings);
}

void settingsGetCopy(Settings& out) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    out = g_settings;
    xSemaphoreGive(s_mutex);
}

bool settingsCommit(const Settings& next) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    Settings previous = g_settings;
    g_settings = next;
    bool good = settingsSave();
    if (!good) g_settings = previous;
    xSemaphoreGive(s_mutex);
    return good;
}

const char* settingsApplyWifi(Settings& s, const char* ssid, const char* pass) {
    if (strlen(ssid) >= sizeof(s.wifiSsid)) return "WiFi name is too long";
    size_t passLength = strlen(pass);
    if (passLength >= sizeof(s.wifiPass)) return "WiFi password is too long";
    if (passLength > 0 && passLength < 8) return "WiFi password must be at least 8 characters";

    bool sameNetwork = strcmp(ssid, s.wifiSsid) == 0;
    if (passLength > 0 || !sameNetwork) copyStr(s.wifiPass, sizeof(s.wifiPass), pass);
    if (!sameNetwork) copyStr(s.wifiSsid, sizeof(s.wifiSsid), ssid);
    if (s.wifiSsid[0] == '\0') s.wifiPass[0] = '\0';
    return nullptr;
}
