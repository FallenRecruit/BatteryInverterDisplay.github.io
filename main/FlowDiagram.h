// FlowDiagram.h - the solar / grid / home / battery diagram shared by two screens
// LVGL task only (or while holding lvgl_port_lock).
#pragma once

#include "lvgl_port.h"

const uint32_t FLOW_COL_TEXT     = 0xffffff;
const uint32_t FLOW_COL_MUTED    = 0x9ca3af;
const uint32_t FLOW_COL_SOLAR    = 0xff9800;
const uint32_t FLOW_COL_GRID     = 0x488fc2;    // grid node, and import
const uint32_t FLOW_COL_EXPORT   = 0x9b72e0;
const uint32_t FLOW_COL_BATTERY  = 0xf06292;    // battery node, and charging
const uint32_t FLOW_COL_FROM_BAT = 0x4db6ac;    // discharging
const uint32_t FLOW_COL_NEUTRAL  = 0xd1d5db;

enum FlowPathIndex { PATH_SOLAR_HOME, PATH_SOLAR_BATT, PATH_SOLAR_GRID,
                     PATH_GRID_HOME, PATH_GRID_BATT, PATH_BATT_HOME, PATH_COUNT };

const int FLOW_MAX_POINTS = 16;

struct FlowPath {
    lv_point_t points[FLOW_MAX_POINTS];   // LVGL keeps a pointer to these
    int        count;
    float      length;
    float      travelled;                 // dot position along the path
    lv_obj_t*  dot;                       // nullptr when the diagram has no dots
};

// Must live as long as its screen (LVGL points into it): keep it static
struct FlowDiagram {
    lv_obj_t* screen;
    lv_obj_t* solarValue;
    lv_obj_t* gridValue;                  // two-value diagrams: export
    lv_obj_t* gridValue2;                 // import, otherwise nullptr
    lv_obj_t* homeValue;
    lv_obj_t* socValue;
    lv_obj_t* batteryIcon;
    lv_obj_t* batteryValue;               // two-value diagrams: charged
    lv_obj_t* batteryValue2;              // discharged, otherwise nullptr
    lv_obj_t* homeArcs[3];
    FlowPath  paths[PATH_COUNT];
};

// Builds a new screen with the title top left. Values start as "--".
void flowDiagramCreate(FlowDiagram& d, const char* title, bool twoValues, bool withDots);

// Colours the home ring by source. Hidden when the total is below 'minimum'.
void flowDiagramSetHomeShares(FlowDiagram& d, float solar, float battery, float grid, float minimum);

// Moves a path's dot; kw's sign gives the direction and its size the speed
void flowDiagramAnimateDot(FlowPath& path, float kw, float seconds);
void flowDiagramHideDot(FlowPath& path);

void flowDiagramSetFaded(FlowDiagram& d, bool faded);

// Set text or colour only when it differs, so LVGL does not redraw for nothing
void flowSetText(lv_obj_t* label, const char* text);
void flowSetTextColor(lv_obj_t* label, uint32_t color);
const char* flowBatterySymbol(float socPct);
