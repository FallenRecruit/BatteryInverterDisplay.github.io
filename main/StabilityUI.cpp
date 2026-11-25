// StabilityUI.cpp
#include "StabilityUI.h"
#include "PollTask.h"
#include "WifiTest.h"

#include <stdio.h>
#include <string.h>
#include "esp_memory_utils.h"
#include "esp_timer.h"

namespace {

const uint32_t REFRESH_MS = 500;
const uint32_t COL_BG    = 0x101820;
const uint32_t COL_TEXT  = 0xffffff;
const uint32_t COL_MUTED = 0x9ca3af;
const uint32_t BAND_COLORS[] = {0xef4444, 0xff9800, 0xffd54f, 0x4caf50, 0x2563eb, 0x7c3aed};

struct Button { const char* text; WifiTestCommand command; };
const Button BUTTONS[] = {
    {"WiFi off",     CMD_WIFI_OFF},
    {"Setup AP",     CMD_SETUP_AP},
    {"Home WiFi",    CMD_HOME_WIFI},
    {"Scan",         CMD_SCAN},
    {"Flash writes", CMD_FLASH_WRITES},
};

lv_obj_t* s_ssidBox;
lv_obj_t* s_passBox;
lv_obj_t* s_keyboard;
lv_obj_t* s_counter;
lv_obj_t* s_bar;
lv_obj_t* s_state;
lv_obj_t* s_event;
lv_obj_t* s_memory;
lv_obj_t* s_data;
bool      s_ssidPrefilled = false;
uint32_t  s_ticks = 0;

void setText(lv_obj_t* label, const char* text) {
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

lv_obj_t* createLabel(lv_obj_t* parent, const char* text, const lv_font_t* font,
                      uint32_t color, lv_coord_t x, lv_coord_t y) {
    lv_obj_t* label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_pos(label, x, y);
    return label;
}

lv_obj_t* createButton(lv_obj_t* parent, const char* text, lv_coord_t x, lv_coord_t y,
                       lv_coord_t w, lv_event_cb_t callback, const void* userData) {
    lv_obj_t* button = lv_btn_create(parent);
    lv_obj_set_pos(button, x, y);
    lv_obj_set_size(button, w, 52);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, (void*)userData);
    lv_obj_t* label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
    lv_obj_center(label);
    return button;
}

void hideKeyboard() {
    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
}

void onCommandButton(lv_event_t* e) {
    const Button* button = (const Button*)lv_event_get_user_data(e);
    hideKeyboard();
    wifiTestSend(button->command);
}

void onConnectButton(lv_event_t*) {
    hideKeyboard();
    wifiTestSend(CMD_NEW_NETWORK, lv_textarea_get_text(s_ssidBox), lv_textarea_get_text(s_passBox));
    lv_textarea_set_text(s_passBox, "");
}

void onTextBox(lv_event_t* e) {
    lv_keyboard_set_textarea(s_keyboard, lv_event_get_target(e));
    lv_obj_clear_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
}

void onKeyboardDone(lv_event_t*) {
    hideKeyboard();
}

lv_obj_t* createTextBox(lv_obj_t* parent, const char* hint, uint32_t maxLength,
                        lv_coord_t x, lv_coord_t w) {
    lv_obj_t* box = lv_textarea_create(parent);
    lv_textarea_set_one_line(box, true);
    lv_textarea_set_max_length(box, maxLength);
    lv_textarea_set_placeholder_text(box, hint);
    lv_obj_set_pos(box, x, 126);
    lv_obj_set_width(box, w);
    lv_obj_add_event_cb(box, onTextBox, LV_EVENT_CLICKED, NULL);
    return box;
}

void createControls(lv_obj_t* scr) {
    for (size_t i = 0; i < sizeof(BUTTONS) / sizeof(BUTTONS[0]); i++) {
        createButton(scr, BUTTONS[i].text, 16 + i * 198, 52, 184, onCommandButton, &BUTTONS[i]);
    }
    s_ssidBox = createTextBox(scr, "Home WiFi name", 32, 16, 390);
    s_passBox = createTextBox(scr, "Password (blank keeps saved)", 64, 420, 390);
    lv_textarea_set_password_mode(s_passBox, true);
    createButton(scr, "Connect", 824, 124, 170, onConnectButton, NULL);
}

// Numbered bands: if the picture shifts, their order or position visibly changes
void createBands(lv_obj_t* scr) {
    for (int i = 0; i < 6; i++) {
        lv_obj_t* band = lv_obj_create(scr);
        lv_obj_remove_style_all(band);
        lv_obj_set_pos(band, 16, 392 + i * 28);
        lv_obj_set_size(band, 978, 22);
        lv_obj_set_style_bg_color(band, lv_color_hex(BAND_COLORS[i]), 0);
        lv_obj_set_style_bg_opa(band, LV_OPA_COVER, 0);
        char number[4];
        snprintf(number, sizeof(number), "%d", i + 1);
        createLabel(band, number, &lv_font_montserrat_20, 0x000000, 8, 0);
    }
}

const char* location(const void* p) {
    if (!p) return "none";
    return esp_ptr_external_ram(p) ? "PSRAM" : "internal";
}

void formatHeap(char* buf, size_t len, const char* name, uint32_t caps) {
    snprintf(buf, len, "%s KB: free %u / %u   min %u   block %u", name,
             (unsigned)(heap_caps_get_free_size(caps) / 1024),
             (unsigned)(heap_caps_get_total_size(caps) / 1024),
             (unsigned)(heap_caps_get_minimum_free_size(caps) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(caps) / 1024));
}

void refreshMemory() {
    char internal[80];
    char psram[80];
    formatHeap(internal, sizeof(internal), "Internal", MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    formatHeap(psram, sizeof(psram), "PSRAM", MALLOC_CAP_SPIRAM);
    const void* frame = lv_disp_get_default()->driver->draw_buf->buf1;
    char buf[240];
    snprintf(buf, sizeof(buf), "%s\n%s\nLVGL objects: %s   frame buffer: %s",
             internal, psram, location(s_memory), location(frame));
    setText(s_memory, buf);
}

void refreshStatus() {
    WifiTestStatus status;
    wifiTestGetStatus(status);
    setText(s_state, status.state);
    setText(s_event, status.event);
    if (!s_ssidPrefilled && status.savedSsid[0] != '\0') {
        lv_textarea_set_text(s_ssidBox, status.savedSsid);
        s_ssidPrefilled = true;
    }
}

// Stage 2 check of the poll task; the real dashboard replaces this in stage 3.
// LVGL's printf has no float support, so format with snprintf.
void refreshData() {
    InverterData d;
    pollTaskGetData(d);
    char buf[200];
    if (!d.valid) {
        snprintf(buf, sizeof(buf), "Data: %s", d.status);
    } else {
        char remaining[16];
        formatTimeRemaining(remaining, sizeof(remaining), d.hoursToFullOrEmpty);
        snprintf(buf, sizeof(buf),
                 "Data: %s   updated %u s ago\n"
                 "Solar %.2f   Load %.2f   Grid %+.2f   Batt %+.2f kW\n"
                 "SoC %.0f%%   Time: %s   (poll every %u s)",
                 d.status, (unsigned)((inverterMillis() - d.lastOkMillis) / 1000),
                 d.solarKw, d.loadKw, d.gridKw, d.batteryKw, d.socPct, remaining,
                 (unsigned)g_settings.pollSeconds);
    }
    setText(s_data, buf);
}

// Runs in the LVGL task, so no locking here
void refreshTimerCb(lv_timer_t*) {
    char buf[48];
    snprintf(buf, sizeof(buf), "Running %u s", (unsigned)(esp_timer_get_time() / 1000000));
    setText(s_counter, buf);
    lv_bar_set_value(s_bar, (s_ticks * 5) % 105, LV_ANIM_OFF);
    refreshStatus();
    refreshData();
    if (s_ticks % 4 == 0) refreshMemory();
    s_ticks++;
}

}  // namespace

void stabilityUiInit() {
    lv_obj_t* scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_border_width(scr, 3, 0);           // frame at the very edge of the panel
    lv_obj_set_style_border_color(scr, lv_color_hex(COL_TEXT), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    // Positions are relative to the inside of the 3 px border
    createLabel(scr, "TOP EDGE  -  ESP-IDF screen stability test", &lv_font_montserrat_28, COL_TEXT, 16, 8);
    createControls(scr);

    s_counter = createLabel(scr, "", &lv_font_montserrat_28, COL_TEXT, 16, 188);
    s_bar = lv_bar_create(scr);
    lv_obj_set_pos(s_bar, 320, 192);
    lv_obj_set_size(s_bar, 674, 26);

    s_state  = createLabel(scr, "", &lv_font_montserrat_20, 0xffd54f, 16, 236);
    s_event  = createLabel(scr, "", &lv_font_montserrat_20, COL_TEXT, 16, 268);
    s_memory = createLabel(scr, "", &lv_font_montserrat_14, COL_MUTED, 16, 308);

    s_data = createLabel(scr, "", &lv_font_montserrat_14, COL_TEXT, 540, 308);

    createBands(scr);
    createLabel(scr, "BOTTOM EDGE", &lv_font_montserrat_20, COL_TEXT, 430, 562);

    s_keyboard = lv_keyboard_create(scr);               // created last so it covers the bands
    lv_obj_set_size(s_keyboard, 1018, 290);
    lv_obj_add_event_cb(s_keyboard, onKeyboardDone, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_keyboard, onKeyboardDone, LV_EVENT_CANCEL, NULL);
    hideKeyboard();

    refreshTimerCb(NULL);
    lv_timer_create(refreshTimerCb, REFRESH_MS, NULL);
}
