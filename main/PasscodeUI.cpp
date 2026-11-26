// PasscodeUI.cpp
#include "PasscodeUI.h"
#include "Passcode.h"
#include "lvgl_port.h"
#include "Theme.h"

#include <stdio.h>

namespace {

const uint32_t COL_BG    = THEME_BG;
const uint32_t COL_TEXT  = THEME_TEXT;
const uint32_t COL_ERROR = THEME_ERROR;
const uint32_t IDLE_CLOSE_MS = 30000;

lv_obj_t*   s_panel;              // nullptr while no prompt is showing
lv_obj_t*   s_box;
lv_obj_t*   s_message;
lv_timer_t* s_timer;
void (*s_onUnlocked)();
PasscodeGate s_gate;              // LVGL task only; the lock survives closing the prompt

void closePrompt() {
    if (!s_panel) return;
    lv_timer_del(s_timer);
    lv_obj_del_async(s_panel);    // we may be inside one of its events
    s_panel = nullptr;
}

void showError(const char* text) {
    lv_label_set_text(s_message, text);
}

void onEnter(lv_event_t*) {
    if (!s_panel) return;
    uint32_t wait = 0;
    PasscodeResult result = s_gate.check(lv_textarea_get_text(s_box), wait);
    lv_textarea_set_text(s_box, "");
    if (result == PASSCODE_OK) {
        closePrompt();
        s_onUnlocked();
    } else if (result == PASSCODE_LOCKED) {
        char text[64];
        snprintf(text, sizeof(text), "Too many wrong tries. Wait %u s", (unsigned)wait);
        showError(text);
    } else {
        showError("Wrong passcode");
    }
}

void onCancel(lv_event_t*) {
    closePrompt();
}

// A forgotten prompt must not keep covering the dashboard
void onTick(lv_timer_t*) {
    if (lv_disp_get_inactive_time(NULL) >= IDLE_CLOSE_MS) closePrompt();
}

lv_obj_t* createLabel(const char* text, const lv_font_t* font, uint32_t color, lv_coord_t y) {
    lv_obj_t* label = lv_label_create(s_panel);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
    return label;
}

void createPanel() {
    s_panel = lv_obj_create(lv_scr_act());
    lv_obj_remove_style_all(s_panel);                  // plain opaque full-screen cover
    lv_obj_set_size(s_panel, 1024, 600);
    lv_obj_set_pos(s_panel, 0, 0);
    lv_obj_set_style_bg_color(s_panel, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(s_panel, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_CLICKABLE);   // blocks touches to what is underneath
    lv_obj_clear_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(s_panel, LV_OBJ_FLAG_GESTURE_BUBBLE);   // swipes stop here
}

void createBackButton() {
    lv_obj_t* back = lv_btn_create(s_panel);
    lv_obj_set_pos(back, 16, 10);
    lv_obj_set_size(back, 120, 46);
    lv_obj_add_event_cb(back, onCancel, LV_EVENT_CLICKED, NULL);
    lv_obj_t* label = lv_label_create(back);
    lv_label_set_text(label, "Back");
    lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
    lv_obj_center(label);
}

void createEntry() {
    s_box = lv_textarea_create(s_panel);
    themeStyleField(s_box);
    lv_textarea_set_one_line(s_box, true);
    lv_textarea_set_password_mode(s_box, true);
    lv_textarea_set_max_length(s_box, 8);
    lv_textarea_set_accepted_chars(s_box, "0123456789");
    lv_obj_set_style_text_font(s_box, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_align(s_box, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(s_box, 260);
    lv_obj_align(s_box, LV_ALIGN_TOP_MID, 0, 130);

    lv_obj_t* keyboard = lv_keyboard_create(s_panel);
    themeStyleKeyboard(keyboard);
    lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_NUMBER);
    lv_keyboard_set_textarea(keyboard, s_box);
    lv_obj_set_size(keyboard, 1024, 300);
    lv_obj_add_event_cb(keyboard, onEnter, LV_EVENT_READY, NULL);     // tick key
    lv_obj_add_event_cb(keyboard, onCancel, LV_EVENT_CANCEL, NULL);   // close key
}

}  // namespace

void passcodeUiOpen(void (*onUnlocked)()) {
    if (s_panel) return;
    s_onUnlocked = onUnlocked;
    createPanel();
    createBackButton();
    createLabel("Enter passcode", &lv_font_montserrat_28, COL_TEXT, 66);
    createEntry();
    s_message = createLabel("", &lv_font_montserrat_20, COL_ERROR, 210);
    s_timer = lv_timer_create(onTick, 1000, NULL);
}
