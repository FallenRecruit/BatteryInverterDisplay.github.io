// OtaUI.cpp - a full-screen cover on LVGL's top layer, so it works from any screen
#include "OtaUI.h"
#include "Cards.h"
#include "OtaUpdate.h"
#include "Theme.h"

#include <stdio.h>

namespace {

const uint32_t REFRESH_MS = 250;
const uint32_t TAP_GUARD_MS = 800;       // a touch already under way must not answer

lv_obj_t* s_panel;                       // nullptr while nothing is shown
lv_obj_t* s_text;
lv_obj_t* s_countdown;
lv_obj_t* s_bar;
lv_obj_t* s_yes;
OtaState  s_shown = OTA_IDLE;
uint32_t  s_shownAt = 0;

void onAnswer(lv_event_t* e) {
    if (lv_tick_elaps(s_shownAt) < TAP_GUARD_MS) return;
    bool yes = lv_event_get_target(e) == s_yes;
    otaAnswer(s_shown, yes);
}

lv_obj_t* centredLabel(const char* text, const lv_font_t* font, uint32_t color, lv_coord_t y) {
    lv_obj_t* label = uiLabel(s_panel, text, font, color);
    lv_obj_set_width(label, 984);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
    return label;
}

lv_obj_t* answerButton(const char* text, lv_coord_t x, uint32_t color) {
    lv_obj_t* button = lv_btn_create(s_panel);
    lv_obj_set_pos(button, x, 400);
    lv_obj_set_size(button, 300, 90);
    lv_obj_set_style_bg_color(button, lv_color_hex(color), 0);
    lv_obj_add_event_cb(button, onAnswer, LV_EVENT_CLICKED, NULL);
    lv_obj_t* label = uiLabel(button, text, &lv_font_montserrat_28, THEME_TEXT);
    lv_obj_center(label);
    return button;
}

void createPanel() {
    s_panel = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_panel);                  // plain opaque full-screen cover
    lv_obj_set_size(s_panel, 1024, 600);
    lv_obj_set_pos(s_panel, 0, 0);
    lv_obj_set_style_bg_color(s_panel, lv_color_hex(THEME_BG), 0);
    lv_obj_set_style_bg_opa(s_panel, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_CLICKABLE);   // blocks touches to what is underneath
    lv_obj_clear_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(s_panel, LV_OBJ_FLAG_GESTURE_BUBBLE);
}

void closePanel() {
    if (!s_panel) return;
    lv_obj_del(s_panel);
    s_panel = nullptr;
}

const char* titleFor(OtaState state) {
    switch (state) {
        case OTA_RECEIVING:    return "Receiving update";
        case OTA_ASK_INSTALL:  return "Install update?";
        case OTA_INSTALLING:   return "Restarting to install";
        case OTA_TRIAL:        return "Keep this version?";
        case OTA_ROLLING_BACK: return "Going back to the previous version";
        default:               return "";
    }
}

void formatDetails(char* buf, size_t size, const OtaInfo& info) {
    if (info.state == OTA_ASK_INSTALL) {
        snprintf(buf, size, "Running now: %s\nNew file: %s\nOnly tap Install if you started this update.",
                 info.version, info.newVersion);
    } else if (info.state == OTA_TRIAL) {
        snprintf(buf, size, "Running on trial: %s\nCheck that the screen and touch work properly.",
                 info.version);
    } else if (info.state == OTA_ROLLING_BACK) {
        snprintf(buf, size, "%s", info.message);
    } else {
        snprintf(buf, size, "%s\nDo not switch off the display.", info.newVersion);
    }
}

// One layout per state; the changing parts are filled in by update()
void build(const OtaInfo& info) {
    closePanel();
    createPanel();
    s_bar = s_yes = nullptr;
    centredLabel(titleFor(info.state), &lv_font_montserrat_48, THEME_TEXT, 80);
    char details[200];
    formatDetails(details, sizeof(details), info);
    s_text = centredLabel(details, &lv_font_montserrat_28, THEME_MUTED, 180);
    s_countdown = centredLabel("", &lv_font_montserrat_20, THEME_WARN, 340);

    if (info.state == OTA_RECEIVING) {
        s_bar = lv_bar_create(s_panel);
        lv_obj_set_size(s_bar, 600, 24);
        lv_obj_align(s_bar, LV_ALIGN_TOP_MID, 0, 420);
        lv_obj_set_style_bg_color(s_bar, lv_color_hex(THEME_TRACK), LV_PART_MAIN);
        lv_obj_set_style_bg_color(s_bar, lv_color_hex(THEME_OK), LV_PART_INDICATOR);
    } else if (info.state == OTA_ASK_INSTALL) {
        answerButton("Cancel", 162, THEME_BUTTON);
        s_yes = answerButton("Install", 562, THEME_BUTTON);
    } else if (info.state == OTA_TRIAL) {
        answerButton("Go back", 162, THEME_BUTTON);
        s_yes = answerButton("Keep", 562, THEME_BUTTON);
    }
}

void update(const OtaInfo& info) {
    if (s_bar) lv_bar_set_value(s_bar, info.percent, LV_ANIM_OFF);
    char buf[96] = "";
    if (info.state == OTA_ASK_INSTALL) {
        snprintf(buf, sizeof(buf), "Cancels by itself in %u s", (unsigned)info.secondsLeft);
    } else if (info.state == OTA_TRIAL) {
        snprintf(buf, sizeof(buf), "The previous version returns in %u s unless you tap Keep",
                 (unsigned)info.secondsLeft);
    }
    uiSetText(s_countdown, buf);
    if (info.state == OTA_TRIAL && s_yes) {            // not before the web server is up
        if (info.healthy) lv_obj_clear_state(s_yes, LV_STATE_DISABLED);
        else              lv_obj_add_state(s_yes, LV_STATE_DISABLED);
    }
}

// Runs in the LVGL task
void onTick(lv_timer_t*) {
    OtaInfo info;
    otaGetInfo(info);
    if (info.state != s_shown) {
        s_shown = info.state;
        s_shownAt = lv_tick_get();
        if (info.state == OTA_IDLE) closePanel();
        else {
            build(info);
            lv_disp_trig_activity(NULL);
        }
    }
    if (s_panel) update(info);
}

}  // namespace

void otaUiInit() {
    onTick(NULL);
    lv_timer_create(onTick, REFRESH_MS, NULL);
}
