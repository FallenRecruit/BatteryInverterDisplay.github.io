// HeaderBar.cpp
#include "HeaderBar.h"
#include "Cards.h"

#include <string.h>

namespace {

const lv_coord_t PAGE_DOT_SIZE = 14;
const lv_coord_t PAGE_DOT_STEP = 30;
const lv_coord_t STATE_DOT_SIZE = 16;
const lv_coord_t STATE_DOT_RIGHT = 84;       // from the right edge, clear of the gear button

void createPageDots(lv_obj_t* screen, int current) {
    for (int i = 0; i < HEADER_PAGE_COUNT; i++) {
        lv_obj_t* dot = uiShape(screen, PAGE_DOT_SIZE, PAGE_DOT_SIZE, LV_RADIUS_CIRCLE, THEME_TEXT);
        if (i != current) {                      // hollow
            lv_obj_set_style_bg_opa(dot, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_color(dot, lv_color_hex(THEME_MUTED), 0);
            lv_obj_set_style_border_width(dot, 2, 0);
        }
        lv_coord_t x = (lv_coord_t)((2 * i - (HEADER_PAGE_COUNT - 1)) * PAGE_DOT_STEP / 2);
        lv_obj_align(dot, LV_ALIGN_TOP_MID, x, (HEADER_H - PAGE_DOT_SIZE) / 2);
    }
}

}  // namespace

void headerBarCreate(HeaderBar& bar, lv_obj_t* screen, const char* title, int page) {
    uiShape(screen, 1024, HEADER_H, 0, THEME_HEADER);

    lv_obj_t* name = uiLabel(screen, title, &lv_font_montserrat_28, THEME_TEXT);
    lv_obj_set_pos(name, 20, 15);
    lv_obj_set_width(name, 420);                 // stop short of the page dots
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);

    createPageDots(screen, page);

    bar.stateDot = uiShape(screen, STATE_DOT_SIZE, STATE_DOT_SIZE, LV_RADIUS_CIRCLE, THEME_MUTED);
    lv_obj_align(bar.stateDot, LV_ALIGN_TOP_RIGHT, -STATE_DOT_RIGHT, (HEADER_H - STATE_DOT_SIZE) / 2);

    bar.stateText = uiLabel(screen, "", &lv_font_montserrat_20, THEME_MUTED);
    lv_obj_align(bar.stateText, LV_ALIGN_TOP_RIGHT, -(STATE_DOT_RIGHT + STATE_DOT_SIZE + 10), 19);
}

void headerBarSetState(HeaderBar& bar, const char* text, uint32_t hex) {
    if (strcmp(lv_label_get_text(bar.stateText), text) == 0) return;    // each text has one colour
    lv_color_t color = lv_color_hex(hex);
    lv_label_set_text(bar.stateText, text);
    lv_obj_set_style_text_color(bar.stateText, color, 0);
    lv_obj_set_style_bg_color(bar.stateDot, color, 0);
}
