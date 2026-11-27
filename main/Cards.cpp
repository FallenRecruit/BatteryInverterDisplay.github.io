// Cards.cpp
#include "Cards.h"

#include <string.h>

namespace {

const lv_coord_t LINK_W = 8;
const lv_coord_t STRIPE_W = 6;
const lv_coord_t STRIPE_INSET = 18;
const lv_coord_t UNIT_GAP = 10;
const lv_opa_t   ACTIVE_LINK_MIX = 115;        // 45 % of the colour, the rest background

// Puts the unit just after the number, sitting on the same baseline
void placeUnit(CardValue& v) {
    lv_coord_t drop = lv_font_montserrat_48.base_line - lv_font_montserrat_28.base_line;
    lv_obj_align_to(v.unit, v.value, LV_ALIGN_OUT_RIGHT_BOTTOM, UNIT_GAP, (lv_coord_t)-drop);
}

}  // namespace

lv_obj_t* uiLabel(lv_obj_t* parent, const char* text, const lv_font_t* font, uint32_t color) {
    lv_obj_t* label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

lv_obj_t* uiShape(lv_obj_t* parent, lv_coord_t w, lv_coord_t h, lv_coord_t radius, uint32_t color) {
    lv_obj_t* shape = lv_obj_create(parent);
    lv_obj_remove_style_all(shape);
    lv_obj_set_size(shape, w, h);
    lv_obj_set_style_radius(shape, radius, 0);
    lv_obj_set_style_bg_color(shape, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(shape, LV_OPA_COVER, 0);
    lv_obj_clear_flag(shape, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return shape;
}

void uiSetText(lv_obj_t* label, const char* text) {
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

void uiSetTextColor(lv_obj_t* label, uint32_t hex) {
    lv_color_t color = lv_color_hex(hex);
    if (lv_obj_get_style_text_color(label, LV_PART_MAIN).full != color.full) {
        lv_obj_set_style_text_color(label, color, 0);
    }
}

void uiSetBgColor(lv_obj_t* shape, uint32_t hex) {
    lv_color_t color = lv_color_hex(hex);
    if (lv_obj_get_style_bg_color(shape, LV_PART_MAIN).full != color.full) {
        lv_obj_set_style_bg_color(shape, color, 0);
    }
}

lv_obj_t* uiScreen() {
    lv_obj_t* screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(screen, lv_color_hex(THEME_BG), 0);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    return screen;
}

Card cardCreate(lv_obj_t* screen, const char* title, lv_coord_t x, lv_coord_t y,
                lv_coord_t w, lv_coord_t h, uint32_t stripeColor) {
    Card card;
    card.box = uiShape(screen, w, h, 18, THEME_PANEL);
    lv_obj_set_pos(card.box, x, y);
    card.stripe = uiShape(card.box, STRIPE_W, h - 2 * STRIPE_INSET, 3, stripeColor);
    lv_obj_set_pos(card.stripe, 0, STRIPE_INSET);
    card.title = uiLabel(card.box, title, &lv_font_montserrat_28, THEME_MUTED);
    lv_obj_set_pos(card.title, 24, 8);
    return card;
}

CardValue cardValueCreate(const Card& card, const char* unit, uint32_t color,
                          lv_coord_t centreX, lv_coord_t y) {
    CardValue v;
    v.unit = uiLabel(card.box, unit, &lv_font_montserrat_28, THEME_MUTED);
    lv_obj_update_layout(v.unit);
    v.value = uiLabel(card.box, "--", &lv_font_montserrat_48, color);
    // shifted left by half the unit, so number and unit look centred together
    lv_obj_align(v.value, LV_ALIGN_TOP_MID, centreX - (lv_obj_get_width(v.unit) + UNIT_GAP) / 2, y);
    placeUnit(v);
    return v;
}

void cardValueSet(CardValue& v, const char* text) {
    if (strcmp(lv_label_get_text(v.value), text) == 0) return;
    lv_label_set_text(v.value, text);
    placeUnit(v);
}

lv_obj_t* hubCreate(lv_obj_t* screen, const char* text) {
    lv_obj_t* hub = uiShape(screen, HUB_R * 2, HUB_R * 2, LV_RADIUS_CIRCLE, THEME_HEADER);
    lv_obj_set_pos(hub, HUB_X - HUB_R, HUB_Y - HUB_R);
    lv_obj_set_style_border_color(hub, lv_color_hex(THEME_MUTED), 0);
    lv_obj_set_style_border_width(hub, 3, 0);
    lv_obj_center(uiLabel(hub, text, &lv_font_montserrat_20, THEME_MUTED));
    return hub;
}

lv_obj_t* linkCreate(lv_obj_t* screen, const lv_point_t points[2]) {
    lv_obj_t* link = lv_line_create(screen);
    lv_line_set_points(link, points, 2);
    lv_obj_set_style_line_width(link, LINK_W, 0);
    lv_obj_set_style_line_color(link, lv_color_hex(THEME_TRACK), 0);
    return link;
}

void linkSetColor(lv_obj_t* link, uint32_t hex, bool active) {
    lv_color_t color = active ? lv_color_mix(lv_color_hex(hex), lv_color_hex(THEME_BG), ACTIVE_LINK_MIX)
                              : lv_color_hex(THEME_TRACK);
    if (lv_obj_get_style_line_color(link, LV_PART_MAIN).full != color.full) {
        lv_obj_set_style_line_color(link, color, 0);
    }
}
