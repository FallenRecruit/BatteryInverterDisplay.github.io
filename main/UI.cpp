// UI.cpp - the three swipe screens, their header bar and the problem line (1024x600)
#include "UI.h"
#include "Cards.h"
#include "DashboardUI.h"
#include "EnergyUI.h"
#include "HeaderBar.h"
#include "Inverter.h"
#include "NetManager.h"
#include "PasscodeUI.h"
#include "PollTask.h"
#include "PowerFlowUI.h"
#include "SettingsUI.h"
#include "Theme.h"
#include <stdio.h>
#include <string.h>

namespace {

const uint32_t UI_REFRESH_MS = 500;
const uint32_t PAGE_SLIDE_MS = 250;
const uint32_t STALE_MIN_MS    = 30000;        // warn after this long without new data...
const uint32_t STALE_MARGIN_MS = 10000;        // ...or later if two poll intervals plus this is longer

enum PageIndex { PAGE_DASHBOARD, PAGE_FLOW, PAGE_ENERGY, PAGE_COUNT };
static_assert(PAGE_COUNT == HEADER_PAGE_COUNT, "the header draws one dot per page");

lv_obj_t* s_pages[PAGE_COUNT];
HeaderBar s_headers[PAGE_COUNT];
lv_obj_t* s_statusLabels[PAGE_COUNT];          // the same text on every screen

uint32_t s_staleAfterMs = STALE_MIN_MS;
uint32_t s_lastDataMs = 0;                     // last good poll; until the first one, when we started
bool     s_wifiNeeded = true;                  // false when the inverter is read over RS485

void onGearClicked(lv_event_t*) {
    passcodeUiOpen(settingsUiOpen);
}

void createGearButton(lv_obj_t* scr) {
    lv_obj_t* gear = lv_btn_create(scr);
    lv_obj_set_size(gear, 56, 44);
    lv_obj_align(gear, LV_ALIGN_TOP_RIGHT, -12, (HEADER_H - 44) / 2);
    lv_obj_set_style_bg_color(gear, lv_color_hex(THEME_BUTTON), 0);
    lv_obj_add_event_cb(gear, onGearClicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t* icon = uiLabel(gear, LV_SYMBOL_SETTINGS, &lv_font_montserrat_28, THEME_TEXT);
    lv_obj_center(icon);
}

// ---- Old data ------------------------------------------------------------

// Seconds without new data if that is long enough to warn about, otherwise 0.
// Keeps its own timestamp, so a busy data mutex cannot raise a false warning.
uint32_t staleSeconds(const InverterData& d) {
    if (d.valid) s_lastDataMs = d.lastOkMillis;
    uint32_t age = inverterMillis() - s_lastDataMs;     // unsigned: safe across the 49-day wrap
    return age >= s_staleAfterMs ? age / 1000 : 0;
}

// ---- Header state and problem line ----------------------------------------

// Over RS485 the readings do not use WiFi, so missing WiFi is not reported here.
// (The settings screen still shows the setup network and the IP address.)
void refreshHeaders(const InverterData& d, const NetInfo& net, uint32_t stale) {
    const char* state = "Live";
    uint32_t color = THEME_OK;
    if (s_wifiNeeded && net.mode == NET_AP)              { state = "Setup mode";    color = THEME_WARN; }
    else if (s_wifiNeeded && net.mode == NET_CONNECTING) { state = "Connecting..."; color = THEME_WARN; }
    else if (s_wifiNeeded && net.mode == NET_OFF)        { state = "No WiFi";       color = THEME_WARN; }
    else if (s_wifiNeeded && !net.connected)             { state = "WiFi offline";  color = THEME_ERROR; }
    else if (stale > 0)                                  { state = "Stale";         color = THEME_WARN; }
    else if (!d.valid)                                   { state = "Connecting..."; color = THEME_WARN; }
    for (HeaderBar& header : s_headers) headerBarSetState(header, state, color);
}

void formatStatus(char* buf, size_t size, const InverterData& d, const NetInfo& net) {
    if (!s_wifiNeeded) {
        snprintf(buf, size, "RS485    |    Inverter: %s%s%s", d.status,
                 net.connected ? "    |    IP: " : "", net.connected ? net.ip : "");
    } else if (net.mode == NET_OFF) {
        snprintf(buf, size, "No WiFi network is saved and the setup network is off   |   Inverter: %s", d.status);
    } else if (net.mode == NET_AP) {
        snprintf(buf, size,
                 "Setup mode: join WiFi \"%s\" (password %s), open http://%s   |   Inverter: %s",
                 net.ssid, NET_AP_PASSWORD, net.ip, d.status);
    } else {
        const char* state = "Disconnected from";
        if (net.connected)                   state = "Connected to";
        else if (net.mode == NET_CONNECTING) state = "Connecting to";
        snprintf(buf, size, "WiFi: %s %s    |    Inverter: %s    |    IP: %s",
                 state, net.ssid, d.status, net.ip);
    }
}

// The bottom line only appears when something needs attention
void refreshStatus(const InverterData& d, const NetInfo& net, uint32_t stale) {
    bool inverterOk = strncmp(d.status, "OK", 2) == 0;
    bool wifiProblem = s_wifiNeeded && (net.mode == NET_AP || !net.connected);
    bool problem = wifiProblem || stale > 0 || !inverterOk;

    char buf[224] = "";
    if (problem) {
        size_t used = 0;
        if (stale > 0) {
            used = snprintf(buf, sizeof(buf), "NO NEW DATA for %u s   |   ", (unsigned)stale);
        }
        formatStatus(buf + used, sizeof(buf) - used, d, net);
    }
    bool setupHelp = s_wifiNeeded && net.mode == NET_AP;
    uint32_t color = stale > 0 ? THEME_ERROR : setupHelp ? THEME_SOLAR : THEME_MUTED;
    for (lv_obj_t* label : s_statusLabels) {
        uiSetText(label, buf);
        uiSetTextColor(label, color);
    }
}

// Runs in the LVGL task, so no locking here
void refreshTimerCb(lv_timer_t* timer) {
    (void)timer;
    InverterData d;
    pollTaskGetData(d);
    uint32_t stale = staleSeconds(d);
    dashboardUpdate(d, stale > 0);
    powerFlowUpdate(d, stale > 0);
    EnergyView energy;
    pollTaskGetEnergy(energy);
    energyUpdate(energy, d);
    NetInfo net;
    netGetInfo(net);
    refreshHeaders(d, net, stale);
    refreshStatus(d, net, stale);
}

// ---- Swiping between screens ---------------------------------------------

// Left to right: dashboard, power flow, energy. A swipe moves one screen that way.
void onSwipe(lv_event_t*) {
    lv_indev_t* touch = lv_indev_get_act();
    if (!touch) return;
    lv_dir_t direction = lv_indev_get_gesture_dir(touch);

    int current = 0;
    while (current < PAGE_COUNT && s_pages[current] != lv_scr_act()) current++;
    if (current == PAGE_COUNT) return;

    if (direction == LV_DIR_LEFT && current + 1 < PAGE_COUNT) {
        lv_scr_load_anim(s_pages[current + 1], LV_SCR_LOAD_ANIM_MOVE_LEFT, PAGE_SLIDE_MS, 0, false);
    } else if (direction == LV_DIR_RIGHT && current > 0) {
        lv_scr_load_anim(s_pages[current - 1], LV_SCR_LOAD_ANIM_MOVE_RIGHT, PAGE_SLIDE_MS, 0, false);
    } else {
        return;
    }
    lv_indev_wait_release(touch);       // the same touch must not also press a button
}

// Header, gear button, problem line and swipe handling: the same on every page
void finishPage(PageIndex page, lv_obj_t* screen) {
    s_pages[page] = screen;
    headerBarCreate(s_headers[page], screen, inverterTypeName(g_settings.inverterType), page);
    createGearButton(screen);
    s_statusLabels[page] = uiLabel(screen, "", &lv_font_montserrat_14, THEME_MUTED);
    lv_obj_align(s_statusLabels[page], LV_ALIGN_BOTTOM_MID, 0, -7);
    lv_obj_add_event_cb(screen, onSwipe, LV_EVENT_GESTURE, NULL);
}

}  // namespace

void uiInit() {
    themeInit();                       // before any widget is created
    lv_obj_t* scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_BG), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    dashboardCreate(scr);
    finishPage(PAGE_DASHBOARD, scr);
    finishPage(PAGE_FLOW, powerFlowCreate());
    finishPage(PAGE_ENERGY, energyCreate());

    // The poll task took the same interval at startup; changes apply after a reboot
    uint32_t twoPolls = (uint32_t)g_settings.pollSeconds * 2000U + STALE_MARGIN_MS;
    s_staleAfterMs = twoPolls > STALE_MIN_MS ? twoPolls : STALE_MIN_MS;
    s_lastDataMs = inverterMillis();
    s_wifiNeeded = g_settings.modbusLink != MODBUS_LINK_RS485;

    refreshTimerCb(NULL);
    lv_timer_create(refreshTimerCb, UI_REFRESH_MS, NULL);   // period is in milliseconds
}
