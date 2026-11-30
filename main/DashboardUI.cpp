// DashboardUI.cpp - 3 x 2 tiles: a stripe in the value's colour, a large value, its unit
#include "DashboardUI.h"
#include "Cards.h"

#include <math.h>
#include <stdio.h>

namespace {

const lv_coord_t TILE_W = 325;
const lv_coord_t TILE_H = 244;
const lv_coord_t COL_X[3] = {12, 349, 686};
const lv_coord_t ROW_Y[2] = {70, 324};
const lv_coord_t STRIPE_W = 6;
const lv_coord_t BAR_H = 14;
const lv_coord_t MODE_W = 230;            // the grid mode badge, between the value and "kW"
const lv_coord_t MODE_H = 38;
// How far below the tile's centre the value goes, so the digits (not the line box) are centred
const lv_coord_t VALUE_Y_80 = 5;
const lv_coord_t VALUE_Y_64 = 4;

const float IDLE_KW        = 0.05f;
const float SOC_LOW_PCT    = 15.0f;       // red below this...
const float SOC_MEDIUM_PCT = 35.0f;       // ...orange below this

struct Tile {
    lv_obj_t* stripe;
    lv_obj_t* title;
    lv_obj_t* value;
    lv_obj_t* unit;
};

enum TileIndex { TILE_SOLAR, TILE_GRID, TILE_LOAD, TILE_SOC, TILE_BATTERY, TILE_TIME, TILE_COUNT };

Tile      s_tiles[TILE_COUNT];
lv_obj_t* s_socBar;
lv_obj_t* s_modeBadge;                    // hidden when the driver reports no grid mode
lv_obj_t* s_modeText;
bool      s_faded = false;

// ---- Building ------------------------------------------------------------

void createTile(lv_obj_t* screen, TileIndex index, const char* title, const char* unit, uint32_t color,
                const lv_font_t* font, lv_coord_t valueY) {
    lv_obj_t* box = lv_obj_create(screen);
    lv_obj_set_size(box, TILE_W, TILE_H);
    lv_obj_set_pos(box, COL_X[index % 3], ROW_Y[index / 3]);
    lv_obj_set_style_bg_color(box, lv_color_hex(THEME_PANEL), 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_radius(box, 18, 0);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    Tile& t = s_tiles[index];
    t.stripe = uiShape(box, STRIPE_W, TILE_H - 36, 3, color);
    lv_obj_set_pos(t.stripe, 0, 18);
    t.title = uiLabel(box, title, &lv_font_montserrat_28, THEME_MUTED);
    lv_obj_set_pos(t.title, 24, 14);
    t.value = uiLabel(box, "--", font, color);
    lv_obj_align(t.value, LV_ALIGN_CENTER, 0, valueY);
    t.unit = uiLabel(box, unit, &lv_font_montserrat_28, THEME_MUTED);
    lv_obj_align(t.unit, LV_ALIGN_BOTTOM_MID, 0, -10);
}

void createSocBar(lv_obj_t* tile) {
    s_socBar = lv_bar_create(tile);
    lv_obj_set_size(s_socBar, TILE_W - 48, BAR_H);
    lv_obj_align(s_socBar, LV_ALIGN_BOTTOM_MID, 0, -50);
    lv_bar_set_range(s_socBar, 0, 100);
    lv_bar_set_value(s_socBar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_socBar, lv_color_hex(THEME_TRACK), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_socBar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_socBar, lv_color_hex(THEME_OK), LV_PART_INDICATOR);
}

void createModeBadge(lv_obj_t* tile) {
    s_modeBadge = uiShape(tile, MODE_W, MODE_H, MODE_H / 2, THEME_TRACK);
    lv_obj_align(s_modeBadge, LV_ALIGN_BOTTOM_MID, 0, -46);
    s_modeText = uiLabel(s_modeBadge, "", &lv_font_montserrat_28, THEME_TEXT);
    lv_obj_center(s_modeText);
    lv_obj_add_flag(s_modeBadge, LV_OBJ_FLAG_HIDDEN);
}

// ---- Updating ------------------------------------------------------------

void setColor(TileIndex index, uint32_t hex) {
    uiSetTextColor(s_tiles[index].value, hex);
    uiSetBgColor(s_tiles[index].stripe, hex);
}

void setKw(TileIndex index, float kw) {
    float amount = fabsf(kw);
    if (amount < 0.005f) amount = 0.0f;
    char buf[16];
    snprintf(buf, sizeof(buf), amount < 99.995f ? "%.2f" : "%.1f", amount);
    uiSetText(s_tiles[index].value, buf);
}

void updateGrid(float kw) {
    const char* title = "Grid Idle";
    uint32_t color = THEME_TEXT;
    if (kw > IDLE_KW)       { title = "Grid Import"; color = THEME_IMPORT; }
    else if (kw < -IDLE_KW) { title = "Grid Export"; color = THEME_EXPORT; }
    uiSetText(s_tiles[TILE_GRID].title, title);
    setKw(TILE_GRID, kw);
    setColor(TILE_GRID, color);
}

// Off Grid and Fault are filled so they stand out; the rest are coloured text
void updateGridMode(GridMode mode) {
    if (mode == GRID_MODE_NONE) {
        lv_obj_add_flag(s_modeBadge, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    uint32_t back = THEME_TRACK;
    uint32_t text = THEME_WARN;                     // waiting, updating, self-test, unknown
    if (mode == GRID_MODE_ON_GRID)       text = THEME_OK;
    else if (mode == GRID_MODE_OFF_GRID) { back = THEME_WARN;  text = THEME_BG; }
    else if (mode == GRID_MODE_FAULT)    { back = THEME_ERROR; text = THEME_BG; }
    uiSetText(s_modeText, gridModeText(mode));
    uiSetTextColor(s_modeText, text);
    uiSetBgColor(s_modeBadge, back);
    lv_obj_clear_flag(s_modeBadge, LV_OBJ_FLAG_HIDDEN);
}

void updateSoc(float soc) {
    uint32_t color = soc < SOC_LOW_PCT ? THEME_ERROR : soc < SOC_MEDIUM_PCT ? THEME_WARN : THEME_OK;
    char buf[8];
    snprintf(buf, sizeof(buf), "%d", (int)(soc + 0.5f));
    uiSetText(s_tiles[TILE_SOC].value, buf);
    setColor(TILE_SOC, color);
    lv_bar_set_value(s_socBar, (int)(soc + 0.5f), LV_ANIM_OFF);
    lv_color_t barColor = lv_color_hex(color);
    if (lv_obj_get_style_bg_color(s_socBar, LV_PART_INDICATOR).full != barColor.full) {
        lv_obj_set_style_bg_color(s_socBar, barColor, LV_PART_INDICATOR);
    }
}

void updateBatteryPower(float kw) {
    const char* title = "Battery Idle";
    if (kw > IDLE_KW)       title = "Battery Charging";
    else if (kw < -IDLE_KW) title = "Battery Discharging";
    uiSetText(s_tiles[TILE_BATTERY].title, title);
    setKw(TILE_BATTERY, kw);
}

void updateTime(const InverterData& d) {
    const char* title = "Battery";
    const char* word = nullptr;           // shown instead of a time
    uint32_t color = THEME_BATTERY;
    switch (batteryState(d)) {
        case BATTERY_CHARGING:    title = "Time to Full";  break;
        case BATTERY_DISCHARGING: title = "Time to Empty"; break;
        case BATTERY_FULL:        word = "Full";  break;
        case BATTERY_EMPTY:       word = "Empty"; color = THEME_ERROR; break;
        default:                  word = "Idle";  color = THEME_MUTED; break;
    }
    char buf[16];
    if (!word) formatTimeRemaining(buf, sizeof(buf), d.hoursToFullOrEmpty);
    uiSetText(s_tiles[TILE_TIME].title, title);
    uiSetText(s_tiles[TILE_TIME].value, word ? word : buf);
    setColor(TILE_TIME, color);
}

// Values stay visible but faded once they are too old to trust
void setFaded(bool faded) {
    if (faded == s_faded) return;
    s_faded = faded;
    lv_opa_t opa = faded ? LV_OPA_40 : LV_OPA_COVER;
    for (Tile& t : s_tiles) lv_obj_set_style_opa(t.value, opa, 0);
    lv_obj_set_style_opa(s_socBar, opa, 0);
    lv_obj_set_style_opa(s_modeBadge, opa, 0);
}

}  // namespace

void dashboardCreate(lv_obj_t* screen) {
    const lv_font_t* big = &font_num_80;
    createTile(screen, TILE_SOLAR, "Solar", "kW", THEME_SOLAR, big, VALUE_Y_80);
    createTile(screen, TILE_GRID, "Grid", "kW", THEME_MUTED, big, VALUE_Y_80);
    createTile(screen, TILE_LOAD, "House Load", "kW", THEME_LOAD, big, VALUE_Y_80);
    createTile(screen, TILE_SOC, "Battery", "% charge", THEME_MUTED, big, VALUE_Y_80);
    createTile(screen, TILE_BATTERY, "Battery Power", "kW", THEME_BATTERY, big, VALUE_Y_80);
    createTile(screen, TILE_TIME, "Battery Time", "", THEME_BATTERY, &font_num_64, VALUE_Y_64);
    createSocBar(lv_obj_get_parent(s_tiles[TILE_SOC].value));
    createModeBadge(lv_obj_get_parent(s_tiles[TILE_GRID].value));
}

void dashboardUpdate(const InverterData& d, bool stale) {
    setFaded(stale);
    if (!d.valid) return;                 // keep "--" until real data arrives
    setKw(TILE_SOLAR, d.solarKw);
    setKw(TILE_LOAD, d.loadKw);
    updateGrid(d.gridKw);
    updateGridMode(d.gridMode);
    updateSoc(d.socPct);
    updateBatteryPower(d.batteryKw);
    updateTime(d);
}
