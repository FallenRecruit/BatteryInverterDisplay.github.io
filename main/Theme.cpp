// Theme.cpp - LVGL task only (or while holding lvgl_port_lock)
#include "Theme.h"

namespace {

void colorBox(lv_obj_t* obj, uint32_t background, lv_style_selector_t part) {
    lv_obj_set_style_bg_color(obj, lv_color_hex(background), part);
    lv_obj_set_style_text_color(obj, lv_color_hex(THEME_TEXT), part);
    lv_obj_set_style_border_color(obj, lv_color_hex(THEME_TRACK), part);
}

}  // namespace

void themeInit() {
    lv_disp_t* display = lv_disp_get_default();
    lv_theme_t* theme = lv_theme_default_init(display, lv_color_hex(THEME_BUTTON),
                                              lv_color_hex(THEME_ERROR), true, LV_FONT_DEFAULT);
    lv_disp_set_theme(display, theme);
}

void themeStyleField(lv_obj_t* textArea) {
    colorBox(textArea, THEME_PANEL, LV_PART_MAIN);
}

void themeStyleDropdown(lv_obj_t* dropdown) {
    colorBox(dropdown, THEME_PANEL, LV_PART_MAIN);
    lv_obj_t* list = lv_dropdown_get_list(dropdown);
    colorBox(list, THEME_PANEL, LV_PART_MAIN);
    lv_obj_set_style_bg_color(list, lv_color_hex(THEME_BUTTON), (lv_style_selector_t)LV_PART_SELECTED | (lv_style_selector_t)LV_STATE_CHECKED);
}

void themeStyleKeyboard(lv_obj_t* keyboard) {
    colorBox(keyboard, THEME_BG, LV_PART_MAIN);
    colorBox(keyboard, THEME_PANEL, LV_PART_ITEMS);
    // special keys (shift, OK, backspace...) stand out from the letters
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(THEME_BUTTON), (lv_style_selector_t)LV_PART_ITEMS | (lv_style_selector_t)LV_STATE_CHECKED);
}

void themeStyleMessageBox(lv_obj_t* box) {
    colorBox(box, THEME_PANEL, LV_PART_MAIN);
    lv_obj_t* buttons = lv_msgbox_get_btns(box);
    colorBox(buttons, THEME_BUTTON, LV_PART_ITEMS);
}
