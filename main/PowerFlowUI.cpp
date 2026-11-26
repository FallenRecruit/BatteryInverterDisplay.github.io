// PowerFlowUI.cpp
#include "PowerFlowUI.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

const uint32_t COL_BG       = 0x101820;
const uint32_t COL_NODE     = 0x1f2937;
const uint32_t COL_TEXT     = 0xffffff;
const uint32_t COL_SOLAR    = 0xff9800;
const uint32_t COL_GRID     = 0x488fc2;    // grid node, and power imported from it
const uint32_t COL_EXPORT   = 0x9b72e0;
const uint32_t COL_BATTERY  = 0xf06292;    // battery node, and power going into it
const uint32_t COL_FROM_BAT = 0x4db6ac;    // power coming out of the battery
const uint32_t COL_NEUTRAL  = 0xd1d5db;
const uint32_t COL_HOME     = 0x6b7280;    // home ring when nothing is flowing

const float    FLOW_MIN_KW  = 0.05f;
const uint32_t FRAME_MS     = 40;
const float    DOT_BASE_SPEED = 60.0f;     // pixels per second, plus more with more power
const float    DOT_SPEED_PER_KW = 30.0f;
const float    DOT_MAX_SPEED = 220.0f;
const lv_coord_t DOT_SIZE   = 12;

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

// ---- Connecting lines and moving dots ------------------------------------

enum PathIndex { SOLAR_HOME, SOLAR_BATT, SOLAR_GRID, GRID_HOME, GRID_BATT, BATT_HOME, PATH_COUNT };

const int MAX_POINTS = 16;
const int CURVE_STEPS = 10;

struct Path {
    lv_point_t points[MAX_POINTS];     // LVGL keeps a pointer to these
    int        count;
    float      length;
    float      travelled;              // dot position along the path
    float      kw;                     // signed: negative runs the path backwards
    lv_obj_t*  dot;
};

Path s_paths[PATH_COUNT];

void addPoint(Path& p, float x, float y) {
    if (p.count >= MAX_POINTS) return;
    if (p.count > 0) p.length += hypotf(x - p.points[p.count - 1].x, y - p.points[p.count - 1].y);
    p.points[p.count].x = (lv_coord_t)lroundf(x);
    p.points[p.count].y = (lv_coord_t)lroundf(y);
    p.count++;
}

// Rounded corner from the last point towards 'end', pulled towards 'corner'
void addCurve(Path& p, lv_point_t corner, lv_point_t end) {
    lv_point_t start = p.points[p.count - 1];
    for (int i = 1; i <= CURVE_STEPS; i++) {
        float t = (float)i / CURVE_STEPS, u = 1.0f - t;
        addPoint(p, u * u * start.x + 2 * u * t * corner.x + t * t * end.x,
                    u * u * start.y + 2 * u * t * corner.y + t * t * end.y);
    }
}

// start -> bend -> (curve around corner) -> after -> finish
void buildBentPath(Path& p, lv_point_t start, lv_point_t bend, lv_point_t corner,
                   lv_point_t after, lv_point_t finish) {
    addPoint(p, start.x, start.y);
    addPoint(p, bend.x, bend.y);
    addCurve(p, corner, after);
    addPoint(p, finish.x, finish.y);
}

void buildPaths() {
    buildBentPath(s_paths[SOLAR_HOME], {530, 220}, {530, 262}, {530, 292}, {560, 292}, {699, 292});
    buildBentPath(s_paths[SOLAR_GRID], {494, 220}, {494, 262}, {494, 292}, {464, 292}, {325, 292});
    buildBentPath(s_paths[GRID_BATT],  {325, 320}, {464, 320}, {494, 320}, {494, 350}, {494, 389});
    buildBentPath(s_paths[BATT_HOME],  {530, 389}, {530, 350}, {530, 320}, {560, 320}, {699, 320});
    addPoint(s_paths[SOLAR_BATT], 512, 221);
    addPoint(s_paths[SOLAR_BATT], 512, 387);
    addPoint(s_paths[GRID_HOME], 325, 306);
    addPoint(s_paths[GRID_HOME], 699, 306);
}

lv_point_t pointAlong(const Path& p, float distance) {
    for (int i = 1; i < p.count; i++) {
        float dx = p.points[i].x - p.points[i - 1].x, dy = p.points[i].y - p.points[i - 1].y;
        float segment = hypotf(dx, dy);
        if (distance <= segment && segment > 0.0f) {
            float t = distance / segment;
            return {(lv_coord_t)lroundf(p.points[i - 1].x + dx * t),
                    (lv_coord_t)lroundf(p.points[i - 1].y + dy * t)};
        }
        distance -= segment;
    }
    return p.points[p.count - 1];
}

// ---- Widgets --------------------------------------------------------------

lv_obj_t* s_screen;
lv_obj_t* s_solarValue;
lv_obj_t* s_gridValue;
lv_obj_t* s_homeValue;
lv_obj_t* s_socValue;
lv_obj_t* s_batteryIcon;
lv_obj_t* s_batteryValue;
lv_obj_t* s_homeNode;
lv_obj_t* s_homeArcs[3];          // solar, battery and grid share of the house load
bool      s_stale = false;

void setText(lv_obj_t* label, const char* text) {
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

lv_obj_t* createLabel(lv_obj_t* parent, const char* text, const lv_font_t* font, uint32_t color) {
    lv_obj_t* label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

// A label inside a node, centred, y pixels below the node's top
lv_obj_t* createNodeLabel(lv_obj_t* node, const lv_font_t* font, uint32_t color, lv_coord_t y) {
    lv_obj_t* label = createLabel(node, "--", font, color);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
    return label;
}

lv_obj_t* createLine(lv_obj_t* parent, const lv_point_t* points, uint16_t count,
                     uint32_t color, lv_coord_t width) {
    lv_obj_t* line = lv_line_create(parent);
    lv_line_set_points(line, points, count);
    lv_obj_set_style_line_color(line, lv_color_hex(color), 0);
    lv_obj_set_style_line_width(line, width, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    return line;
}

lv_obj_t* createCircle(lv_obj_t* parent, lv_coord_t size) {
    lv_obj_t* circle = lv_obj_create(parent);
    lv_obj_remove_style_all(circle);
    lv_obj_set_size(circle, size, size);
    lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(circle, LV_OPA_COVER, 0);
    lv_obj_clear_flag(circle, LV_OBJ_FLAG_SCROLLABLE);
    return circle;
}

lv_obj_t* createNode(lv_coord_t cx, lv_coord_t cy, lv_coord_t radius, uint32_t border) {
    lv_obj_t* node = createCircle(s_screen, radius * 2);
    lv_obj_set_pos(node, cx - radius, cy - radius);
    lv_obj_set_style_bg_color(node, lv_color_hex(COL_NODE), 0);
    lv_obj_set_style_border_color(node, lv_color_hex(border), 0);
    lv_obj_set_style_border_width(node, 3, 0);
    return node;
}

void createCaption(const char* text, lv_coord_t cx, lv_coord_t y) {
    lv_obj_t* label = createLabel(s_screen, text, &lv_font_montserrat_20, COL_TEXT);
    lv_obj_align(label, LV_ALIGN_TOP_MID, cx - 512, y);
}

// ---- Icons LVGL has no symbol for -----------------------------------------

lv_obj_t* createIconBox(lv_obj_t* node, lv_coord_t y) {
    lv_obj_t* box = lv_obj_create(node);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 46, 40);
    lv_obj_align(box, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return box;
}

void createSolarIcon(lv_obj_t* node) {
    static const lv_point_t outline[] = {{9, 4}, {41, 4}, {36, 34}, {4, 34}, {9, 4}};
    static const lv_point_t across[] = {{7, 19}, {39, 19}};
    static const lv_point_t down1[] = {{20, 4}, {15, 34}};
    static const lv_point_t down2[] = {{30, 4}, {26, 34}};
    lv_obj_t* box = createIconBox(node, 28);
    createLine(box, outline, 5, COL_TEXT, 3);
    createLine(box, across, 2, COL_TEXT, 2);
    createLine(box, down1, 2, COL_TEXT, 2);
    createLine(box, down2, 2, COL_TEXT, 2);
}

void createPylonIcon(lv_obj_t* node) {
    static const lv_point_t legs[] = {{10, 38}, {20, 2}, {26, 2}, {36, 38}};
    static const lv_point_t arm1[] = {{6, 10}, {40, 10}};
    static const lv_point_t arm2[] = {{10, 19}, {36, 19}};
    static const lv_point_t brace1[] = {{18, 19}, {32, 32}, {12, 32}, {28, 19}};
    lv_obj_t* box = createIconBox(node, 20);
    createLine(box, legs, 4, COL_TEXT, 3);
    createLine(box, arm1, 2, COL_TEXT, 3);
    createLine(box, arm2, 2, COL_TEXT, 2);
    createLine(box, brace1, 4, COL_TEXT, 2);
}

// ---- Building the screen ---------------------------------------------------

void createConnections() {
    static const uint32_t colors[PATH_COUNT] = {
        COL_SOLAR, COL_BATTERY, COL_EXPORT, COL_GRID, COL_NEUTRAL, COL_FROM_BAT};
    buildPaths();
    for (int i = 0; i < PATH_COUNT; i++) {
        createLine(s_screen, s_paths[i].points, (uint16_t)s_paths[i].count, colors[i], 2);
    }
    for (int i = 0; i < PATH_COUNT; i++) {              // after all lines, so dots are on top
        lv_obj_t* dot = createCircle(s_screen, DOT_SIZE);
        lv_obj_set_style_bg_color(dot, lv_color_hex(colors[i]), 0);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
        s_paths[i].dot = dot;
    }
}

lv_obj_t* createShareArc(lv_obj_t* node, uint32_t color) {
    lv_obj_t* arc = lv_arc_create(node);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(arc, 152, 152);
    lv_obj_center(arc);
    lv_arc_set_rotation(arc, 270);                      // 0 degrees at the top
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(color), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(arc, 6, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_INDICATOR);
    lv_arc_set_angles(arc, 0, 0);
    lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
    return arc;
}

void createSolarAndGrid() {
    lv_obj_t* solar = createNode(512, 150, 72, COL_SOLAR);
    createSolarIcon(solar);
    s_solarValue = createNodeLabel(solar, &lv_font_montserrat_20, COL_SOLAR, 82);
    createCaption("Solar", 512, 52);

    lv_obj_t* grid = createNode(250, 306, 76, COL_GRID);
    createPylonIcon(grid);
    s_gridValue = createNodeLabel(grid, &lv_font_montserrat_20, COL_NEUTRAL, 86);
    createCaption("Grid", 250, 388);
}

void createHome() {
    s_homeNode = createNode(774, 306, 76, COL_HOME);
    lv_obj_set_style_border_width(s_homeNode, 0, 0);    // padding-free: arcs sit on the edge
    lv_obj_t* ring = createCircle(s_homeNode, 152);     // plain ring under the share arcs
    lv_obj_center(ring);
    lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(COL_HOME), 0);
    lv_obj_set_style_border_width(ring, 6, 0);
    const uint32_t shares[3] = {COL_SOLAR, COL_FROM_BAT, COL_GRID};
    for (int i = 0; i < 3; i++) s_homeArcs[i] = createShareArc(s_homeNode, shares[i]);

    lv_obj_t* icon = createNodeLabel(s_homeNode, &lv_font_montserrat_28, COL_TEXT, 36);
    lv_label_set_text(icon, LV_SYMBOL_HOME);
    s_homeValue = createNodeLabel(s_homeNode, &lv_font_montserrat_28, COL_TEXT, 82);
    createCaption("Home", 774, 388);
}

void createBattery() {
    lv_obj_t* battery = createNode(512, 462, 76, COL_BATTERY);
    s_socValue = createNodeLabel(battery, &lv_font_montserrat_20, COL_TEXT, 22);
    s_batteryIcon = createNodeLabel(battery, &lv_font_montserrat_28, COL_TEXT, 52);
    lv_label_set_text(s_batteryIcon, LV_SYMBOL_BATTERY_2);
    s_batteryValue = createNodeLabel(battery, &lv_font_montserrat_20, COL_NEUTRAL, 96);
    createCaption("Battery", 512, 541);
}

// ---- Updating ---------------------------------------------------------------

void formatKw(char* buf, size_t size, const char* prefix, float kw) {
    if (fabsf(kw) < 0.005f) kw = 0.0f;
    snprintf(buf, size, "%s%.2f kW", prefix, kw);
}

void setKw(lv_obj_t* label, const char* prefix, float kw) {
    char buf[32];
    formatKw(buf, sizeof(buf), prefix, kw);
    setText(label, buf);
}

// One value whose arrow and colour show the direction; grey with no arrow at zero
struct Direction { const char* arrow; uint32_t color; };

void setDirectedKw(lv_obj_t* label, float kw, Direction whenPositive, Direction whenNegative) {
    Direction shown = {"", COL_NEUTRAL};
    if (kw >= 0.005f)       shown = whenPositive;
    else if (kw <= -0.005f) shown = whenNegative;
    setKw(label, shown.arrow, fabsf(kw));

    lv_color_t color = lv_color_hex(shown.color);
    if (lv_obj_get_style_text_color(label, LV_PART_MAIN).full != color.full) {
        lv_obj_set_style_text_color(label, color, 0);
    }
}

const char* batterySymbol(float soc) {
    if (soc >= 87.5f) return LV_SYMBOL_BATTERY_FULL;
    if (soc >= 62.5f) return LV_SYMBOL_BATTERY_3;
    if (soc >= 37.5f) return LV_SYMBOL_BATTERY_2;
    if (soc >= 12.5f) return LV_SYMBOL_BATTERY_1;
    return LV_SYMBOL_BATTERY_EMPTY;
}

void updateValues(const InverterData& d) {
    setKw(s_solarValue, "", positive(d.solarKw));
    setKw(s_homeValue, "", positive(d.loadKw));
    setDirectedKw(s_gridValue, d.gridKw,
                  {LV_SYMBOL_RIGHT " ", COL_GRID},                    // importing
                  {LV_SYMBOL_LEFT " ", COL_EXPORT});                  // exporting
    setDirectedKw(s_batteryValue, d.batteryKw,
                  {LV_SYMBOL_DOWN " ", COL_BATTERY},                  // charging
                  {LV_SYMBOL_UP " ", COL_FROM_BAT});                  // discharging

    char soc[8];
    snprintf(soc, sizeof(soc), "%d%%", (int)(d.socPct + 0.5f));
    setText(s_socValue, soc);
    setText(s_batteryIcon, batterySymbol(d.socPct));
}

// Colours the home ring by where the house's power comes from
void updateHomeRing(const Flows& f) {
    const float share[3] = {f.solarHome, f.batteryHome, f.gridHome};
    float total = share[0] + share[1] + share[2];
    float before = 0.0f;
    for (int i = 0; i < 3; i++) {
        bool show = total >= FLOW_MIN_KW && share[i] > 0.005f;
        if (!show) {
            lv_obj_add_flag(s_homeArcs[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            uint16_t start = (uint16_t)lroundf(360.0f * before / total);
            uint16_t end = (uint16_t)lroundf(360.0f * (before + share[i]) / total);
            if (end - start >= 360) end = start + 359;      // 0..360 would draw nothing
            if (lv_arc_get_angle_start(s_homeArcs[i]) != start || lv_arc_get_angle_end(s_homeArcs[i]) != end) {
                lv_arc_set_angles(s_homeArcs[i], start, end);
            }
            lv_obj_clear_flag(s_homeArcs[i], LV_OBJ_FLAG_HIDDEN);
        }
        before += share[i];
    }
}

void setFlows(const Flows& f) {
    s_paths[SOLAR_HOME].kw = f.solarHome;
    s_paths[SOLAR_BATT].kw = f.solarBattery;
    s_paths[SOLAR_GRID].kw = f.solarGrid;
    s_paths[GRID_HOME].kw  = f.gridHome;
    s_paths[GRID_BATT].kw  = f.gridBattery - f.batteryGrid;   // negative: battery to grid
    s_paths[BATT_HOME].kw  = f.batteryHome;
}

void setFaded(bool faded) {
    lv_obj_t* values[] = {s_solarValue, s_gridValue, s_homeValue,
                          s_socValue, s_batteryValue, s_batteryIcon};
    for (lv_obj_t* value : values) {
        lv_obj_set_style_opa(value, faded ? LV_OPA_60 : LV_OPA_COVER, 0);     // small text: stay readable
    }
}

void animateDot(Path& p, float seconds) {
    float power = fabsf(p.kw);
    if (s_stale || power < FLOW_MIN_KW) {
        lv_obj_add_flag(p.dot, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    float speed = DOT_BASE_SPEED + DOT_SPEED_PER_KW * power;
    if (speed > DOT_MAX_SPEED) speed = DOT_MAX_SPEED;
    p.travelled = fmodf(p.travelled + speed * seconds, p.length);
    lv_point_t at = pointAlong(p, p.kw > 0.0f ? p.travelled : p.length - p.travelled);
    lv_obj_set_pos(p.dot, at.x - DOT_SIZE / 2, at.y - DOT_SIZE / 2);
    lv_obj_clear_flag(p.dot, LV_OBJ_FLAG_HIDDEN);
}

// Only redraws while this screen is showing
void animationTimerCb(lv_timer_t*) {
    if (lv_scr_act() != s_screen) return;
    for (Path& p : s_paths) animateDot(p, FRAME_MS / 1000.0f);
}

}  // namespace

lv_obj_t* powerFlowCreate() {
    s_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_screen, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* title = createLabel(s_screen, "Power Flow", &lv_font_montserrat_28, COL_TEXT);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 16, 16);

    createConnections();                // first, so the circles cover the line ends
    createSolarAndGrid();
    createHome();
    createBattery();
    lv_timer_create(animationTimerCb, FRAME_MS, NULL);
    return s_screen;
}

void powerFlowUpdate(const InverterData& d, bool stale) {
    if (stale != s_stale) {
        s_stale = stale;
        setFaded(stale);
    }
    if (!d.valid) return;               // keep "--" until real data arrives
    updateValues(d);
    Flows flows = computeFlows(d.solarKw, d.loadKw, d.batteryKw, d.gridKw);
    setFlows(flows);
    updateHomeRing(flows);
}
