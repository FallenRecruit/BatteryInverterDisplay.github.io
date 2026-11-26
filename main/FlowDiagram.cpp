// FlowDiagram.cpp
#include "FlowDiagram.h"

#include <math.h>
#include <string.h>

namespace {

const int        CURVE_STEPS = 10;
const lv_coord_t DOT_SIZE = 12;
const float      DOT_BASE_SPEED = 60.0f;     // pixels per second, plus more with more power
const float      DOT_SPEED_PER_KW = 30.0f;
const float      DOT_MAX_SPEED = 220.0f;

// ---- Connecting lines ------------------------------------------------------

void addPoint(FlowPath& p, float x, float y) {
    if (p.count >= FLOW_MAX_POINTS) return;
    if (p.count > 0) p.length += hypotf(x - p.points[p.count - 1].x, y - p.points[p.count - 1].y);
    p.points[p.count].x = (lv_coord_t)lroundf(x);
    p.points[p.count].y = (lv_coord_t)lroundf(y);
    p.count++;
}

// Rounded corner from the last point towards 'end', pulled towards 'corner'
void addCurve(FlowPath& p, lv_point_t corner, lv_point_t end) {
    lv_point_t start = p.points[p.count - 1];
    for (int i = 1; i <= CURVE_STEPS; i++) {
        float t = (float)i / CURVE_STEPS, u = 1.0f - t;
        addPoint(p, u * u * start.x + 2 * u * t * corner.x + t * t * end.x,
                    u * u * start.y + 2 * u * t * corner.y + t * t * end.y);
    }
}

void buildBentPath(FlowPath& p, lv_point_t start, lv_point_t bend, lv_point_t corner,
                   lv_point_t after, lv_point_t finish) {
    addPoint(p, start.x, start.y);
    addPoint(p, bend.x, bend.y);
    addCurve(p, corner, after);
    addPoint(p, finish.x, finish.y);
}

void buildPaths(FlowPath* paths) {
    buildBentPath(paths[PATH_SOLAR_HOME], {530, 220}, {530, 262}, {530, 292}, {560, 292}, {699, 292});
    buildBentPath(paths[PATH_SOLAR_GRID], {494, 220}, {494, 262}, {494, 292}, {464, 292}, {325, 292});
    buildBentPath(paths[PATH_GRID_BATT],  {325, 320}, {464, 320}, {494, 320}, {494, 350}, {494, 389});
    buildBentPath(paths[PATH_BATT_HOME],  {530, 389}, {530, 350}, {530, 320}, {560, 320}, {699, 320});
    addPoint(paths[PATH_SOLAR_BATT], 512, 221);
    addPoint(paths[PATH_SOLAR_BATT], 512, 387);
    addPoint(paths[PATH_GRID_HOME], 325, 306);
    addPoint(paths[PATH_GRID_HOME], 699, 306);
}

lv_point_t pointAlong(const FlowPath& p, float distance) {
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

// ---- Widgets ----------------------------------------------------------------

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

lv_obj_t* createNode(lv_obj_t* screen, lv_coord_t cx, lv_coord_t cy, lv_coord_t radius, uint32_t border) {
    lv_obj_t* node = createCircle(screen, radius * 2);
    lv_obj_set_pos(node, cx - radius, cy - radius);
    lv_obj_set_style_bg_color(node, lv_color_hex(THEME_PANEL), 0);
    lv_obj_set_style_border_color(node, lv_color_hex(border), 0);
    lv_obj_set_style_border_width(node, 3, 0);
    return node;
}

void createCaption(lv_obj_t* screen, const char* text, lv_coord_t cx, lv_coord_t y) {
    lv_obj_t* label = createLabel(screen, text, &lv_font_montserrat_20, THEME_TEXT);
    lv_obj_align(label, LV_ALIGN_TOP_MID, cx - 512, y);
}

// ---- Icons LVGL has no symbol for -------------------------------------------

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
    createLine(box, outline, 5, THEME_TEXT, 3);
    createLine(box, across, 2, THEME_TEXT, 2);
    createLine(box, down1, 2, THEME_TEXT, 2);
    createLine(box, down2, 2, THEME_TEXT, 2);
}

void createPylonIcon(lv_obj_t* node) {
    static const lv_point_t legs[] = {{10, 38}, {20, 2}, {26, 2}, {36, 38}};
    static const lv_point_t arm1[] = {{6, 10}, {40, 10}};
    static const lv_point_t arm2[] = {{10, 19}, {36, 19}};
    static const lv_point_t braces[] = {{18, 19}, {32, 32}, {12, 32}, {28, 19}};
    lv_obj_t* box = createIconBox(node, 20);
    createLine(box, legs, 4, THEME_TEXT, 3);
    createLine(box, arm1, 2, THEME_TEXT, 3);
    createLine(box, arm2, 2, THEME_TEXT, 2);
    createLine(box, braces, 4, THEME_TEXT, 2);
}

// ---- Building the screen ------------------------------------------------------

void createConnections(FlowDiagram& d, bool withDots) {
    static const uint32_t colors[PATH_COUNT] = {THEME_SOLAR, THEME_CHARGE, THEME_EXPORT,
                                                THEME_IMPORT, THEME_MUTED, THEME_DISCHARGE};
    buildPaths(d.paths);
    for (int i = 0; i < PATH_COUNT; i++) {
        createLine(d.screen, d.paths[i].points, (uint16_t)d.paths[i].count, colors[i], 2);
    }
    for (int i = 0; i < PATH_COUNT && withDots; i++) {      // after all lines, so dots are on top
        lv_obj_t* dot = createCircle(d.screen, DOT_SIZE);
        lv_obj_set_style_bg_color(dot, lv_color_hex(colors[i]), 0);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
        d.paths[i].dot = dot;
    }
}

lv_obj_t* createShareArc(lv_obj_t* node, uint32_t color) {
    lv_obj_t* arc = lv_arc_create(node);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(arc, 152, 152);
    lv_obj_center(arc);
    lv_arc_set_rotation(arc, 270);                          // 0 degrees at the top
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(color), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(arc, 6, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_INDICATOR);
    lv_arc_set_angles(arc, 0, 0);
    lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
    return arc;
}

void createSolarAndGrid(FlowDiagram& d, bool twoValues) {
    lv_obj_t* solar = createNode(d.screen, 512, 150, 72, THEME_SOLAR);
    createSolarIcon(solar);
    d.solarValue = createNodeLabel(solar, &lv_font_montserrat_20, THEME_SOLAR, 82);
    createCaption(d.screen, "Solar", 512, 52);

    lv_obj_t* grid = createNode(d.screen, 250, 306, 76, THEME_MUTED);
    d.gridNode = grid;
    createPylonIcon(grid);
    if (twoValues) {
        d.gridValue  = createNodeLabel(grid, &lv_font_montserrat_20, THEME_EXPORT, 68);
        d.gridValue2 = createNodeLabel(grid, &lv_font_montserrat_20, THEME_IMPORT, 96);
    } else {
        d.gridValue = createNodeLabel(grid, &lv_font_montserrat_20, THEME_MUTED, 86);
    }
    createCaption(d.screen, "Grid", 250, 388);
}

void createHome(FlowDiagram& d, bool twoValues) {
    lv_obj_t* home = createNode(d.screen, 774, 306, 76, THEME_TRACK);
    lv_obj_set_style_border_width(home, 0, 0);              // padding-free: arcs sit on the edge
    lv_obj_t* ring = createCircle(home, 152);               // plain ring under the share arcs
    lv_obj_center(ring);
    lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(THEME_TRACK), 0);
    lv_obj_set_style_border_width(ring, 6, 0);
    const uint32_t shares[3] = {THEME_SOLAR, THEME_DISCHARGE, THEME_IMPORT};
    for (int i = 0; i < 3; i++) d.homeArcs[i] = createShareArc(home, shares[i]);

    lv_obj_t* icon = createNodeLabel(home, &lv_font_montserrat_28, THEME_TEXT, 36);
    lv_label_set_text(icon, LV_SYMBOL_HOME);
    // energy values can be longer, so they use the smaller font
    d.homeValue = createNodeLabel(home, twoValues ? &lv_font_montserrat_20 : &lv_font_montserrat_28,
                                  THEME_TEXT, 86);
    createCaption(d.screen, "Home", 774, 388);
}

void createBattery(FlowDiagram& d, bool twoValues) {
    lv_obj_t* battery = createNode(d.screen, 512, 462, 76, THEME_MUTED);
    d.batteryNode = battery;
    d.socValue = createNodeLabel(battery, &lv_font_montserrat_20, THEME_TEXT, twoValues ? 10 : 22);
    d.batteryIcon = createNodeLabel(battery, &lv_font_montserrat_28, THEME_TEXT, twoValues ? 34 : 52);
    lv_label_set_text(d.batteryIcon, LV_SYMBOL_BATTERY_2);
    if (twoValues) {
        d.batteryValue  = createNodeLabel(battery, &lv_font_montserrat_20, THEME_CHARGE, 70);
        d.batteryValue2 = createNodeLabel(battery, &lv_font_montserrat_20, THEME_DISCHARGE, 98);
    } else {
        d.batteryValue = createNodeLabel(battery, &lv_font_montserrat_20, THEME_MUTED, 96);
    }
    createCaption(d.screen, "Battery", 512, 541);
}

}  // namespace

void flowDiagramCreate(FlowDiagram& d, const char* title, bool twoValues, bool withDots) {
    d.screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(d.screen, lv_color_hex(THEME_BG), 0);
    lv_obj_clear_flag(d.screen, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* heading = createLabel(d.screen, title, &lv_font_montserrat_28, THEME_TEXT);
    lv_obj_align(heading, LV_ALIGN_TOP_LEFT, 16, 16);

    createConnections(d, withDots);          // first, so the circles cover the line ends
    createSolarAndGrid(d, twoValues);
    createHome(d, twoValues);
    createBattery(d, twoValues);
}

void flowDiagramSetHomeShares(FlowDiagram& d, float solar, float battery, float grid, float minimum) {
    const float share[3] = {solar, battery, grid};
    float total = solar + battery + grid;
    float before = 0.0f;
    for (int i = 0; i < 3; i++) {
        bool show = total >= minimum && share[i] > 0.005f;
        if (!show) {
            lv_obj_add_flag(d.homeArcs[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            uint16_t start = (uint16_t)lroundf(360.0f * before / total);
            uint16_t end = (uint16_t)lroundf(360.0f * (before + share[i]) / total);
            if (end - start >= 360) end = start + 359;      // 0..360 would draw nothing
            if (lv_arc_get_angle_start(d.homeArcs[i]) != start || lv_arc_get_angle_end(d.homeArcs[i]) != end) {
                lv_arc_set_angles(d.homeArcs[i], start, end);
            }
            lv_obj_clear_flag(d.homeArcs[i], LV_OBJ_FLAG_HIDDEN);
        }
        before += share[i];
    }
}

void flowDiagramHideDot(FlowPath& p) {
    if (p.dot) lv_obj_add_flag(p.dot, LV_OBJ_FLAG_HIDDEN);
}

void flowDiagramAnimateDot(FlowPath& p, float kw, float seconds) {
    if (!p.dot) return;
    float speed = DOT_BASE_SPEED + DOT_SPEED_PER_KW * fabsf(kw);
    if (speed > DOT_MAX_SPEED) speed = DOT_MAX_SPEED;
    p.travelled = fmodf(p.travelled + speed * seconds, p.length);
    lv_point_t at = pointAlong(p, kw > 0.0f ? p.travelled : p.length - p.travelled);
    lv_obj_set_pos(p.dot, at.x - DOT_SIZE / 2, at.y - DOT_SIZE / 2);
    lv_obj_clear_flag(p.dot, LV_OBJ_FLAG_HIDDEN);
}

void flowDiagramSetFaded(FlowDiagram& d, bool faded) {
    lv_obj_t* values[] = {d.solarValue, d.gridValue, d.gridValue2, d.homeValue, d.socValue,
                          d.batteryValue, d.batteryValue2, d.batteryIcon};
    for (lv_obj_t* value : values) {
        if (value) lv_obj_set_style_opa(value, faded ? LV_OPA_60 : LV_OPA_COVER, 0);   // stays readable
    }
}

void flowDiagramSetOutline(lv_obj_t* node, uint32_t hex) {
    lv_color_t color = lv_color_hex(hex);
    if (lv_obj_get_style_border_color(node, LV_PART_MAIN).full != color.full) {
        lv_obj_set_style_border_color(node, color, 0);
    }
}

void flowDiagramSetDotColor(FlowPath& p, uint32_t hex) {
    if (!p.dot) return;
    lv_color_t color = lv_color_hex(hex);
    if (lv_obj_get_style_bg_color(p.dot, LV_PART_MAIN).full != color.full) {
        lv_obj_set_style_bg_color(p.dot, color, 0);
    }
}

void flowSetText(lv_obj_t* label, const char* text) {
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

void flowSetTextColor(lv_obj_t* label, uint32_t hex) {
    lv_color_t color = lv_color_hex(hex);
    if (lv_obj_get_style_text_color(label, LV_PART_MAIN).full != color.full) {
        lv_obj_set_style_text_color(label, color, 0);
    }
}

const char* flowBatterySymbol(float soc) {
    if (soc >= 87.5f) return LV_SYMBOL_BATTERY_FULL;
    if (soc >= 62.5f) return LV_SYMBOL_BATTERY_3;
    if (soc >= 37.5f) return LV_SYMBOL_BATTERY_2;
    if (soc >= 12.5f) return LV_SYMBOL_BATTERY_1;
    return LV_SYMBOL_BATTERY_EMPTY;
}
