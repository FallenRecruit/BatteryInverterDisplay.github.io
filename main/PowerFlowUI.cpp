// PowerFlowUI.cpp - live power on the shared diagram, with moving dots
#include "PowerFlowUI.h"
#include "FlowDiagram.h"

#include <math.h>
#include <stdio.h>

namespace {

const float    FLOW_MIN_KW = 0.05f;
const uint32_t FRAME_MS    = 40;

// ---- Where the power goes ------------------------------------------------

// An estimate for the animation: solar supplies the house first, then the battery,
// then the grid. The numbers in the circles are the readings themselves.
struct Flows {
    float solarHome, solarBattery, solarGrid, gridHome, gridBattery, batteryGrid, batteryHome;
};

float positive(float v) { return v > 0.0f ? v : 0.0f; }
float smaller(float a, float b) { return positive(a < b ? a : b); }

Flows computeFlows(float solar, float load, float battery, float grid) {
    float sun = positive(solar), use = positive(load);
    float charge = positive(battery), discharge = positive(-battery);
    float imported = positive(grid), exported = positive(-grid);

    Flows f;
    f.solarHome    = smaller(sun, use);
    f.solarBattery = smaller(sun - f.solarHome, charge);
    f.solarGrid    = smaller(sun - f.solarHome - f.solarBattery, exported);
    f.gridBattery  = smaller(imported, charge - f.solarBattery);
    f.batteryGrid  = smaller(discharge, exported - f.solarGrid);
    f.batteryHome  = smaller(discharge - f.batteryGrid, use - f.solarHome);
    f.gridHome     = smaller(imported - f.gridBattery, use - f.solarHome - f.batteryHome);
    return f;
}

// ---- Updating ------------------------------------------------------------

FlowDiagram s_diagram;               // static: LVGL points into it
float       s_pathKw[PATH_COUNT];    // signed: negative runs the path backwards
bool        s_stale = false;

void setKw(lv_obj_t* label, const char* prefix, float kw) {
    if (fabsf(kw) < 0.005f) kw = 0.0f;
    char buf[32];
    snprintf(buf, sizeof(buf), "%s%.2f kW", prefix, kw);
    flowSetText(label, buf);
}

// One value whose arrow and colour show the direction. Inside the idle band (the same one
// the dashboard uses) it is grey with no arrow. The circle's outline follows the colour.
struct Direction { const char* arrow; uint32_t color; };

void setDirectedKw(lv_obj_t* label, lv_obj_t* node, float kw,
                   Direction whenPositive, Direction whenNegative) {
    Direction shown = {"", THEME_MUTED};
    if (kw > FLOW_MIN_KW)       shown = whenPositive;
    else if (kw < -FLOW_MIN_KW) shown = whenNegative;
    setKw(label, shown.arrow, fabsf(kw));
    flowSetTextColor(label, shown.color);
    flowDiagramSetOutline(node, shown.color);
}

void updateValues(const InverterData& d) {
    setKw(s_diagram.solarValue, "", positive(d.solarKw));
    setKw(s_diagram.homeValue, "", positive(d.loadKw));
    setDirectedKw(s_diagram.gridValue, s_diagram.gridNode, d.gridKw,
                  {LV_SYMBOL_RIGHT " ", THEME_IMPORT},               // importing
                  {LV_SYMBOL_LEFT " ", THEME_EXPORT});             // exporting
    setDirectedKw(s_diagram.batteryValue, s_diagram.batteryNode, d.batteryKw,
                  {LV_SYMBOL_DOWN " ", THEME_CHARGE},             // charging
                  {LV_SYMBOL_UP " ", THEME_DISCHARGE});             // discharging

    char soc[8];
    snprintf(soc, sizeof(soc), "%d%%", (int)(d.socPct + 0.5f));
    flowSetText(s_diagram.socValue, soc);
    flowSetText(s_diagram.batteryIcon, flowBatterySymbol(d.socPct));
}

void setFlows(const Flows& f) {
    s_pathKw[PATH_SOLAR_HOME] = f.solarHome;
    s_pathKw[PATH_SOLAR_BATT] = f.solarBattery;
    s_pathKw[PATH_SOLAR_GRID] = f.solarGrid;
    s_pathKw[PATH_GRID_HOME]  = f.gridHome;
    s_pathKw[PATH_GRID_BATT]  = f.gridBattery - f.batteryGrid;        // negative: battery to grid
    s_pathKw[PATH_BATT_HOME]  = f.batteryHome;
    // on the shared grid-battery line: red when importing into the battery, green when exporting
    flowDiagramSetDotColor(s_diagram.paths[PATH_GRID_BATT],
                           f.batteryGrid > f.gridBattery ? THEME_EXPORT : THEME_IMPORT);
}

// Only redraws while this screen is showing
void animationTimerCb(lv_timer_t*) {
    if (lv_scr_act() != s_diagram.screen) return;
    for (int i = 0; i < PATH_COUNT; i++) {
        if (s_stale || fabsf(s_pathKw[i]) < FLOW_MIN_KW) flowDiagramHideDot(s_diagram.paths[i]);
        else flowDiagramAnimateDot(s_diagram.paths[i], s_pathKw[i], FRAME_MS / 1000.0f);
    }
}

}  // namespace

lv_obj_t* powerFlowCreate() {
    flowDiagramCreate(s_diagram, "Power Flow", false, true);
    lv_timer_create(animationTimerCb, FRAME_MS, NULL);
    return s_diagram.screen;
}

void powerFlowUpdate(const InverterData& d, bool stale) {
    if (stale != s_stale) {
        s_stale = stale;
        flowDiagramSetFaded(s_diagram, stale);
    }
    if (!d.valid) return;               // keep "--" until real data arrives
    updateValues(d);
    Flows f = computeFlows(d.solarKw, d.loadKw, d.batteryKw, d.gridKw);
    setFlows(f);
    flowDiagramSetHomeShares(s_diagram, f.solarHome, f.batteryHome, f.gridHome, FLOW_MIN_KW);
}
