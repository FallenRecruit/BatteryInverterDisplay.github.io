// PowerFlowUI.cpp - Solar (top), Grid (left), House (right) and Battery (bottom) cards, all
// joined through the inverter in the middle. Dots travel in the direction of the power.
#include "PowerFlowUI.h"
#include "Cards.h"

#include <math.h>
#include <stdio.h>

namespace {

const float    FLOW_MIN_KW = 0.05f;
const uint32_t FRAME_MS    = 40;

const lv_coord_t  CARD_H = 128;
const lv_coord_t  DOT_SIZE = 18;
const float       DOT_GAP = 56.0f;
const float       DOT_SPEED = 77.0f;            // pixels per second
const float       DOT_END_MARGIN = 12.0f;       // dots stay this far from each end of a line
const int         DOTS_PER_LINE = 3;

enum NodeIndex { NODE_SOLAR, NODE_GRID, NODE_BATTERY, NODE_HOUSE, NODE_COUNT };

struct Node {
    Card      card;
    CardValue power;
    lv_obj_t* sub;
    uint32_t  color;
};

// The line between a card and the hub. dir: +1 card -> inverter, -1 inverter -> card, 0 idle
struct Spoke {
    lv_point_t points[2];                 // card end, hub end; LVGL keeps a pointer to these
    lv_obj_t*  line;
    lv_obj_t*  dots[DOTS_PER_LINE];
    int        dir;
    uint32_t   color;
    float      offset;
};

lv_obj_t* s_screen;
Node      s_nodes[NODE_COUNT];
Spoke     s_spokes[NODE_COUNT];
bool      s_faded = false;

// ---- Building ------------------------------------------------------------

void createNode(NodeIndex index, const char* title, lv_coord_t x, lv_coord_t y, lv_coord_t w,
                uint32_t color) {
    Node& n = s_nodes[index];
    n.color = color;
    n.card = cardCreate(s_screen, title, x, y, w, CARD_H, color);
    n.power = cardValueCreate(n.card, "kW", color, 0, 40);
    n.sub = uiLabel(n.card.box, "", &lv_font_montserrat_20, THEME_TEXT);
    lv_obj_align(n.sub, LV_ALIGN_BOTTOM_MID, 0, -8);
}

void createSpoke(NodeIndex index, lv_point_t cardEnd, lv_point_t hubEnd) {
    Spoke& s = s_spokes[index];
    s.points[0] = cardEnd;
    s.points[1] = hubEnd;
    s.line = linkCreate(s_screen, s.points);
}

void createDots(Spoke& s) {
    for (lv_obj_t*& dot : s.dots) {
        dot = uiShape(s_screen, DOT_SIZE, DOT_SIZE, LV_RADIUS_CIRCLE, THEME_TRACK);
        lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
    }
}

void createDiagram() {
    // card positions match the line ends below
    createSpoke(NODE_SOLAR,   {HUB_X, 200}, {HUB_X, HUB_Y - HUB_R});
    createSpoke(NODE_GRID,    {314, HUB_Y}, {HUB_X - HUB_R, HUB_Y});
    createSpoke(NODE_BATTERY, {HUB_X, 446}, {HUB_X, HUB_Y + HUB_R});
    createSpoke(NODE_HOUSE,   {710, HUB_Y}, {HUB_X + HUB_R, HUB_Y});
    for (Spoke& s : s_spokes) createDots(s);      // after all lines, so dots are on top
    hubCreate(s_screen, "Inverter");

    createNode(NODE_SOLAR, "Solar", 357, 72, 310, THEME_SOLAR);
    createNode(NODE_GRID, "Grid", 24, HUB_Y - CARD_H / 2, 290, THEME_MUTED);
    createNode(NODE_BATTERY, "Battery", 282, 446, 460, THEME_BATTERY);
    createNode(NODE_HOUSE, "House", 710, HUB_Y - CARD_H / 2, 290, THEME_LOAD);
}

// ---- Updating ------------------------------------------------------------

void setNodeColor(NodeIndex index, uint32_t hex) {
    Node& n = s_nodes[index];
    if (n.color == hex) return;
    n.color = hex;
    uiSetTextColor(n.power.value, hex);
    uiSetBgColor(n.card.stripe, hex);
}

void setNode(NodeIndex index, float kw, const char* sub) {
    float amount = fabsf(kw);
    if (amount < 0.005f) amount = 0.0f;
    char buf[16];
    snprintf(buf, sizeof(buf), amount < 99.995f ? "%.2f" : "%.1f", amount);
    cardValueSet(s_nodes[index].power, buf);
    uiSetText(s_nodes[index].sub, sub);
}

void setSpoke(NodeIndex index, int dir, uint32_t hex) {
    Spoke& s = s_spokes[index];
    if (s.dir == dir && s.color == hex) return;
    s.dir = dir;
    s.color = hex;
    linkSetColor(s.line, hex, dir != 0);
    for (lv_obj_t* dot : s.dots) lv_obj_set_style_bg_color(dot, lv_color_hex(hex), 0);
}

// +1 above the idle band, -1 below it, 0 inside
int direction(float kw) {
    return kw > FLOW_MIN_KW ? 1 : kw < -FLOW_MIN_KW ? -1 : 0;
}

void updateSolarAndHouse(const InverterData& d) {
    float solar = d.solarKw > 0.0f ? d.solarKw : 0.0f;
    float load = d.loadKw > 0.0f ? d.loadKw : 0.0f;
    setNode(NODE_SOLAR, solar, direction(solar) ? "Producing" : "Idle");
    setNode(NODE_HOUSE, load, "Consumption");
    setSpoke(NODE_SOLAR, direction(solar), THEME_SOLAR);
    setSpoke(NODE_HOUSE, -direction(load), THEME_LOAD);
}

void updateGrid(float kw) {
    int dir = direction(kw);                      // importing flows towards the inverter
    uint32_t color = dir > 0 ? THEME_IMPORT : dir < 0 ? THEME_EXPORT : THEME_MUTED;
    setNode(NODE_GRID, kw, dir > 0 ? "Importing" : dir < 0 ? "Exporting" : "Idle");
    setNodeColor(NODE_GRID, color);
    setSpoke(NODE_GRID, dir, color);
}

void formatBatterySub(char* out, size_t size, const InverterData& d) {
    char time[16];
    formatTimeRemaining(time, sizeof(time), d.hoursToFullOrEmpty);
    switch (batteryState(d)) {
        case BATTERY_CHARGING:    snprintf(out, size, "Charging - full in %s", time); break;
        case BATTERY_DISCHARGING: snprintf(out, size, "Discharging - %s left", time); break;
        case BATTERY_FULL:        snprintf(out, size, "Full");  break;
        case BATTERY_EMPTY:       snprintf(out, size, "Empty"); break;
        default:                  snprintf(out, size, "Idle");  break;
    }
}

void updateBattery(const InverterData& d) {
    char title[24];
    snprintf(title, sizeof(title), "Battery   %d%%", (int)(d.socPct + 0.5f));
    uiSetText(s_nodes[NODE_BATTERY].card.title, title);
    char sub[48];
    formatBatterySub(sub, sizeof(sub), d);
    setNode(NODE_BATTERY, d.batteryKw, sub);
    // discharging flows towards the inverter
    setSpoke(NODE_BATTERY, -direction(d.batteryKw), THEME_BATTERY);
}

void setFaded(bool faded) {
    if (faded == s_faded) return;
    s_faded = faded;
    for (Node& c : s_nodes) {
        lv_obj_set_style_opa(c.power.value, faded ? LV_OPA_60 : LV_OPA_COVER, 0);    // stays readable
        lv_obj_set_style_opa(c.sub, faded ? LV_OPA_60 : LV_OPA_COVER, 0);
    }
}

// ---- Animation -----------------------------------------------------------

void placeDots(Spoke& s) {
    float dx = s.points[1].x - s.points[0].x, dy = s.points[1].y - s.points[0].y;
    float length = hypotf(dx, dy);
    float usable = length - 2.0f * DOT_END_MARGIN;
    for (int k = 0; k < DOTS_PER_LINE; k++) {
        float along = s.offset + k * DOT_GAP;
        if (s_faded || s.dir == 0 || along > usable) {
            lv_obj_add_flag(s.dots[k], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        float fromCard = s.dir > 0 ? DOT_END_MARGIN + along : length - DOT_END_MARGIN - along;
        float t = fromCard / length;
        lv_obj_set_pos(s.dots[k], (lv_coord_t)lroundf(s.points[0].x + dx * t) - DOT_SIZE / 2,
                       (lv_coord_t)lroundf(s.points[0].y + dy * t) - DOT_SIZE / 2);
        lv_obj_clear_flag(s.dots[k], LV_OBJ_FLAG_HIDDEN);
    }
}

// Only redraws while this screen is showing
void animationTimerCb(lv_timer_t*) {
    if (lv_scr_act() != s_screen) return;
    for (Spoke& s : s_spokes) {
        s.offset = fmodf(s.offset + DOT_SPEED * FRAME_MS / 1000.0f, DOT_GAP);
        placeDots(s);
    }
}

}  // namespace

lv_obj_t* powerFlowCreate() {
    s_screen = uiScreen();
    createDiagram();
    lv_timer_create(animationTimerCb, FRAME_MS, NULL);
    return s_screen;
}

void powerFlowUpdate(const InverterData& d, bool stale) {
    setFaded(stale);
    if (!d.valid) return;               // keep "--" until real data arrives
    updateSolarAndHouse(d);
    updateGrid(d.gridKw);
    updateBattery(d);
}
