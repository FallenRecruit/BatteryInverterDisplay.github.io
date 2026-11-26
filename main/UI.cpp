// UI.cpp - LVGL dashboard (1024x600, dark theme)
#include "UI.h"
#include "EnergyUI.h"
#include "Inverter.h"
#include "NetManager.h"
#include "PasscodeUI.h"
#include "PollTask.h"
#include "PowerFlowUI.h"
#include "SettingsUI.h"
#include "Theme.h"
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

// Layout: header, 3 x 2 tile grid, status line
const lv_coord_t TILE_W = 325;
const lv_coord_t TILE_H = 244;
const lv_coord_t COL_X[3] = {12, 349, 686};
const lv_coord_t ROW_Y[2] = {64, 320};

const uint32_t UI_REFRESH_MS = 500;
const uint32_t PAGE_SLIDE_MS = 250;
const float    IDLE_KW       = 0.05f;
const uint32_t STALE_MIN_MS    = 30000;        // warn after this long without new data...
const uint32_t STALE_MARGIN_MS = 10000;        // ...or later if two poll intervals plus this is longer

const uint32_t COL_BG      = THEME_BG;
const uint32_t COL_TILE    = THEME_PANEL;
const uint32_t COL_TEXT    = THEME_TEXT;
const uint32_t COL_MUTED   = THEME_MUTED;
const uint32_t COL_SOLAR   = THEME_SOLAR;
const uint32_t COL_RED     = THEME_IMPORT;
const uint32_t COL_GREEN   = THEME_EXPORT;
const uint32_t COL_ORANGE  = THEME_DISCHARGE;

lv_obj_t* s_solarValue;
lv_obj_t* s_gridValue;
lv_obj_t* s_loadValue;
lv_obj_t* s_battValue;
lv_obj_t* s_socArc;
lv_obj_t* s_socValue;
lv_obj_t* s_timeValue;
lv_obj_t* s_dashboard;
lv_obj_t* s_flowScreen;
lv_obj_t* s_statusLabel;
lv_obj_t* s_flowStatusLabel;           // the same text on the other screens
lv_obj_t* s_energyScreen;
lv_obj_t* s_energyStatusLabel;

uint32_t s_staleAfterMs = STALE_MIN_MS;
uint32_t s_lastDataMs = 0;                     // last good poll; until the first one, when we started
bool     s_dimmed = false;

lv_obj_t* createLabel(lv_obj_t* parent, const char* text, const lv_font_t* font, uint32_t color) {
    lv_obj_t* label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

lv_obj_t* createTile(lv_obj_t* parent, int col, int row, const char* title) {
    lv_obj_t* tile = lv_obj_create(parent);
    lv_obj_set_size(tile, TILE_W, TILE_H);
    lv_obj_set_pos(tile, COL_X[col], ROW_Y[row]);
    lv_obj_set_style_bg_color(tile, lv_color_hex(COL_TILE), 0);
    lv_obj_set_style_border_width(tile, 0, 0);
    lv_obj_set_style_radius(tile, 12, 0);
    lv_obj_set_style_pad_all(tile, 0, 0);
    lv_obj_clear_flag(tile, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* label = createLabel(tile, title, &lv_font_montserrat_20, COL_MUTED);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, 14);
    return tile;
}

// A tile with one large centred value; returns the value label
lv_obj_t* createValueTile(lv_obj_t* parent, int col, int row, const char* title, uint32_t color) {
    lv_obj_t* tile = createTile(parent, col, row, title);
    lv_obj_t* value = createLabel(tile, "--", &lv_font_montserrat_48, color);
    lv_obj_align(value, LV_ALIGN_CENTER, 0, 10);
    return value;
}

void createSocTile(lv_obj_t* parent, int col, int row) {
    lv_obj_t* tile = createTile(parent, col, row, "Battery SoC");

    s_socArc = lv_arc_create(tile);
    lv_obj_set_size(s_socArc, 180, 180);
    lv_obj_align(s_socArc, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_arc_set_rotation(s_socArc, 135);
    lv_arc_set_bg_angles(s_socArc, 0, 270);
    lv_arc_set_range(s_socArc, 0, 100);
    lv_arc_set_value(s_socArc, 0);
    // Display only: no knob, no touch dragging
    lv_obj_remove_style(s_socArc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_socArc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_color(s_socArc, lv_color_hex(THEME_TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_socArc, lv_color_hex(COL_GREEN), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_socArc, 16, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_socArc, 16, LV_PART_INDICATOR);

    s_socValue = createLabel(s_socArc, "--", &lv_font_montserrat_48, COL_TEXT);
    lv_obj_center(s_socValue);
}

void onGearClicked(lv_event_t*) {
    passcodeUiOpen(settingsUiOpen);
}

void createHeader(lv_obj_t* scr) {
    lv_obj_t* name = createLabel(scr, g_settings.deviceName, &lv_font_montserrat_28, COL_TEXT);
    lv_obj_align(name, LV_ALIGN_TOP_LEFT, 16, 16);
    lv_obj_set_width(name, 900);                 // stop short of the gear button
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
}

void createGearButton(lv_obj_t* scr) {
    lv_obj_t* gear = lv_btn_create(scr);
    lv_obj_set_size(gear, 56, 48);
    lv_obj_align(gear, LV_ALIGN_TOP_RIGHT, -12, 8);
    lv_obj_set_style_bg_color(gear, lv_color_hex(THEME_BUTTON), 0);
    lv_obj_add_event_cb(gear, onGearClicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t* icon = createLabel(gear, LV_SYMBOL_SETTINGS, &lv_font_montserrat_28, COL_TEXT);
    lv_obj_center(icon);
}

// LVGL redraws on every set, even with the same value, so only apply changes
void setText(lv_obj_t* label, const char* text) {
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

void setTextColor(lv_obj_t* label, uint32_t hex) {
    lv_color_t color = lv_color_hex(hex);
    if (lv_obj_get_style_text_color(label, LV_PART_MAIN).full != color.full) {
        lv_obj_set_style_text_color(label, color, 0);
    }
}

void setKw(lv_obj_t* label, float kw, bool showSign) {
    if (fabsf(kw) < 0.005f) kw = 0.0f;           // avoid "-0.00"
    char buf[16];
    snprintf(buf, sizeof(buf), (showSign && kw != 0.0f) ? "%+.2f kW" : "%.2f kW", kw);
    setText(label, buf);
}

// positive / negative colour outside the idle band, grey inside it
void setFlowColor(lv_obj_t* label, float kw, uint32_t positive, uint32_t negative) {
    uint32_t color = COL_MUTED;
    if (kw > IDLE_KW)       color = positive;
    else if (kw < -IDLE_KW) color = negative;
    setTextColor(label, color);
}

void refreshValues(const InverterData& d) {
    setKw(s_solarValue, d.solarKw, false);
    setKw(s_loadValue, d.loadKw, false);
    setKw(s_gridValue, d.gridKw, true);
    setFlowColor(s_gridValue, d.gridKw, COL_RED, COL_GREEN);
    setKw(s_battValue, d.batteryKw, true);
    setFlowColor(s_battValue, d.batteryKw, COL_GREEN, COL_ORANGE);

    int soc = (int)(d.socPct + 0.5f);
    char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", soc);
    lv_arc_set_value(s_socArc, soc);
    setText(s_socValue, buf);

    formatTimeRemaining(buf, sizeof(buf), d.hoursToFullOrEmpty);
    setText(s_timeValue, buf);
}

// ---- Old data ------------------------------------------------------------

// Values stay visible but faded once they are too old to trust
void setValuesDimmed(bool dimmed) {
    if (dimmed == s_dimmed) return;
    s_dimmed = dimmed;
    lv_obj_t* values[] = {s_solarValue, s_gridValue, s_loadValue, s_battValue, s_socArc, s_timeValue};
    for (lv_obj_t* value : values) {
        lv_obj_set_style_opa(value, dimmed ? LV_OPA_40 : LV_OPA_COVER, 0);
    }
}

// Seconds without new data if that is long enough to warn about, otherwise 0.
// Keeps its own timestamp, so a busy data mutex cannot raise a false warning.
uint32_t staleSeconds(const InverterData& d) {
    if (d.valid) s_lastDataMs = d.lastOkMillis;
    uint32_t age = inverterMillis() - s_lastDataMs;     // unsigned: safe across the 49-day wrap
    return age >= s_staleAfterMs ? age / 1000 : 0;
}

// ---- Status line ---------------------------------------------------------

void formatStatus(char* buf, size_t size, const InverterData& d, const NetInfo& net) {
    if (net.mode == NET_AP) {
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

void refreshStatus(const InverterData& d, uint32_t stale) {
    NetInfo net;
    netGetInfo(net);

    char buf[224];
    size_t used = 0;
    if (stale > 0) {
        used = snprintf(buf, sizeof(buf), "NO NEW DATA for %u s   |   ", (unsigned)stale);
    }
    formatStatus(buf + used, sizeof(buf) - used, d, net);
    uint32_t color = net.mode == NET_AP ? COL_SOLAR : COL_MUTED;
    for (lv_obj_t* label : {s_statusLabel, s_flowStatusLabel, s_energyStatusLabel}) {
        setText(label, buf);
        setTextColor(label, stale > 0 ? COL_RED : color);
    }
}

// Runs in the LVGL task, so no locking here
void refreshTimerCb(lv_timer_t* timer) {
    (void)timer;
    InverterData d;
    pollTaskGetData(d);
    if (d.valid) refreshValues(d);               // keep "--" until real data arrives
    uint32_t stale = staleSeconds(d);
    setValuesDimmed(stale > 0);
    powerFlowUpdate(d, stale > 0);
    EnergyView energy;
    pollTaskGetEnergy(energy);
    energyUpdate(energy, d);
    refreshStatus(d, stale);
}

// ---- Swiping between screens ---------------------------------------------

// Left to right: dashboard, power flow, energy. A swipe moves one screen that way.
void onSwipe(lv_event_t*) {
    lv_indev_t* touch = lv_indev_get_act();
    if (!touch) return;
    lv_dir_t direction = lv_indev_get_gesture_dir(touch);

    lv_obj_t* pages[] = {s_dashboard, s_flowScreen, s_energyScreen};
    const int count = sizeof(pages) / sizeof(pages[0]);
    int current = 0;
    while (current < count && pages[current] != lv_scr_act()) current++;
    if (current == count) return;

    if (direction == LV_DIR_LEFT && current + 1 < count) {
        lv_scr_load_anim(pages[current + 1], LV_SCR_LOAD_ANIM_MOVE_LEFT, PAGE_SLIDE_MS, 0, false);
    } else if (direction == LV_DIR_RIGHT && current > 0) {
        lv_scr_load_anim(pages[current - 1], LV_SCR_LOAD_ANIM_MOVE_RIGHT, PAGE_SLIDE_MS, 0, false);
    } else {
        return;
    }
    lv_indev_wait_release(touch);       // the same touch must not also press a button
}

lv_obj_t* createStatusLabel(lv_obj_t* scr) {
    lv_obj_t* label = createLabel(scr, "", &lv_font_montserrat_14, COL_MUTED);
    lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -10);
    return label;
}

void createFlowScreen() {
    s_flowScreen = powerFlowCreate();
    createGearButton(s_flowScreen);
    s_flowStatusLabel = createStatusLabel(s_flowScreen);
}

void createEnergyScreen() {
    s_energyScreen = energyCreate();
    createGearButton(s_energyScreen);
    s_energyStatusLabel = createStatusLabel(s_energyScreen);
}

}  // namespace

void uiInit() {
    themeInit();                       // before any widget is created
    lv_obj_t* scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    s_dashboard = scr;
    createHeader(scr);
    createGearButton(scr);

    s_solarValue = createValueTile(scr, 0, 0, "Solar", COL_SOLAR);
    s_gridValue  = createValueTile(scr, 1, 0, "Grid", COL_MUTED);
    s_loadValue  = createValueTile(scr, 2, 0, "House Load", COL_TEXT);
    s_battValue  = createValueTile(scr, 0, 1, "Battery Power", COL_MUTED);
    createSocTile(scr, 1, 1);
    s_timeValue  = createValueTile(scr, 2, 1, "Time to Full / Empty", COL_TEXT);

    s_statusLabel = createStatusLabel(scr);
    createFlowScreen();
    createEnergyScreen();
    lv_obj_add_event_cb(s_dashboard, onSwipe, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(s_flowScreen, onSwipe, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(s_energyScreen, onSwipe, LV_EVENT_GESTURE, NULL);

    // The poll task took the same interval at startup; changes apply after a reboot
    uint32_t twoPolls = (uint32_t)g_settings.pollSeconds * 2000U + STALE_MARGIN_MS;
    s_staleAfterMs = twoPolls > STALE_MIN_MS ? twoPolls : STALE_MIN_MS;
    s_lastDataMs = inverterMillis();

    refreshTimerCb(NULL);
    lv_timer_create(refreshTimerCb, UI_REFRESH_MS, NULL);   // period is in milliseconds
}
