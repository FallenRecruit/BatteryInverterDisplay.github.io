// SettingsUI.cpp - three columns above y=320 so the on-screen keyboard never hides a text box
#include "SettingsUI.h"
#include "Board.h"
#include "NetManager.h"
#include "OtaOnline.h"
#include "Settings.h"
#include "Theme.h"

#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_system.h"
#include "lwip/sockets.h"

namespace {

const char* TAG_SETTINGS = "settings_ui";

const uint32_t COL_BG    = THEME_BG;
const uint32_t COL_TEXT  = THEME_TEXT;
const uint32_t COL_MUTED = THEME_MUTED;
const uint32_t COL_ERROR = THEME_ERROR;
const uint32_t COL_OK    = THEME_OK;
const uint32_t COL_RED   = THEME_DANGER;

const lv_coord_t COLUMN_X[3] = {16, 357, 698};
const lv_coord_t COLUMN_W = 310;
const lv_coord_t ROW_Y[4] = {108, 164, 220, 276};
const lv_coord_t EXTRA_ROW_Y = 332;                    // under the keyboard while it is open
const lv_coord_t KEYBOARD_H = 270;                     // top edge ends up at y = 330
const uint32_t   TICK_MS = 500;
const uint8_t    TICKS_PER_MEMORY_UPDATE = 4;            // every 2 s
const uint32_t   REBOOT_DELAY_MS = 1500;

enum SaveState : uint8_t { SAVE_IDLE, SAVE_BUSY, SAVE_DONE, SAVE_FAILED };

lv_obj_t* s_screen;            // nullptr while the dashboard is showing
lv_obj_t* s_dashboard;
lv_timer_t* s_timer;
lv_obj_t* s_networkList;
lv_obj_t* s_ssid;
lv_obj_t* s_pass;
lv_obj_t* s_type;
lv_obj_t* s_ip;
lv_obj_t* s_port;
lv_obj_t* s_ipLabel;                                   // network rows give way to RS485 rows
lv_obj_t* s_portLabel;
lv_obj_t* s_link;
lv_obj_t* s_baud;
lv_obj_t* s_baudLabel;
lv_obj_t* s_parity;
lv_obj_t* s_parityLabel;
lv_obj_t* s_unit;
lv_obj_t* s_capacity;
lv_obj_t* s_poll;
lv_obj_t* s_timeZone;
lv_obj_t* s_goodweGrid;
lv_obj_t* s_deyePhase;
lv_obj_t* s_deyeGrid;
lv_obj_t* s_goodweGridLabel;                           // these captions hide with their lists
lv_obj_t* s_deyePhaseLabel;
lv_obj_t* s_deyeGridLabel;
lv_obj_t* s_brightness;
lv_obj_t* s_brightnessLabel;
lv_obj_t* s_message;
lv_obj_t* s_memLabel;
lv_obj_t* s_addressLabel;
lv_obj_t* s_keyboard;
lv_obj_t* s_apList;                                    // setup network On / Off
lv_obj_t* s_updateButton;                              // Check for updates / Download update
uint32_t  s_shownOnlineSerial;                         // the online update result already shown

NetNetwork s_networks[NET_SCAN_MAX];
int        s_networkCount = 0;
bool       s_scanning = false;
uint8_t    s_savedBrightness = 80;     // restored when leaving without saving

Settings           s_pending;                          // owned by the save task while busy
volatile SaveState s_saveState = SAVE_IDLE;

bool saving() { return s_saveState == SAVE_BUSY || s_saveState == SAVE_DONE; }

void showMessage(const char* text, uint32_t color) {
    lv_label_set_text(s_message, text);
    lv_obj_set_style_text_color(s_message, lv_color_hex(color), 0);
}

void hideKeyboard() {
    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
}

// ---- Saving (flash writes happen outside the LVGL task) ------------------

void saveTask(void*) {
    bool good = settingsCommit(s_pending);
    memset(&s_pending, 0, sizeof(s_pending));          // held the WiFi password
    s_saveState = good ? SAVE_DONE : SAVE_FAILED;
    if (good) {
        vTaskDelay(pdMS_TO_TICKS(REBOOT_DELAY_MS));
        esp_restart();
    }
    vTaskDelete(nullptr);
}

void startSave() {
    s_saveState = SAVE_BUSY;
    showMessage("Saving...", COL_TEXT);
    if (xTaskCreatePinnedToCore(saveTask, "ui_save", 4 * 1024, nullptr, 2, nullptr, 0) != pdPASS) {
        s_saveState = SAVE_IDLE;
        showMessage("Could not start saving", COL_ERROR);
    }
}

// ---- Reading the form ----------------------------------------------------

bool parseInt(const char* text, long lo, long hi, long& out) {
    char* end = nullptr;
    long value = strtol(text, &end, 10);
    if (end == text || *end != '\0' || value < lo || value > hi) return false;
    out = value;
    return true;
}

const char* readInverter(Settings& s) {
    s.inverterType = (uint8_t)lv_dropdown_get_selected(s_type);   // list order matches InverterType

    s.modbusLink = (uint8_t)lv_dropdown_get_selected(s_link);     // list orders match the enums
    s.rtuBaud = (uint8_t)lv_dropdown_get_selected(s_baud);
    s.rtuParity = (uint8_t)lv_dropdown_get_selected(s_parity);

    long value;
    if (s.modbusLink == MODBUS_LINK_TCP) {           // over RS485 the saved address is kept
        const char* ip = lv_textarea_get_text(s_ip);
        in_addr parsed;
        if (strlen(ip) >= sizeof(s.inverterIp) || inet_pton(AF_INET, ip, &parsed) != 1)
            return "Inverter IP is not a valid address";
        strlcpy(s.inverterIp, ip, sizeof(s.inverterIp));
        if (!parseInt(lv_textarea_get_text(s_port), 1, 65535, value)) return "Port must be 1 to 65535";
        s.inverterPort = (uint16_t)value;
    }
    if (!parseInt(lv_textarea_get_text(s_unit), 1, 247, value)) return "Unit ID must be 1 to 247";
    s.modbusUnitId = (uint8_t)value;
    return nullptr;
}

const char* readForm(Settings& s) {
    const char* error = settingsApplyWifi(s, lv_textarea_get_text(s_ssid), lv_textarea_get_text(s_pass));
    if (!error) error = readInverter(s);
    if (error) return error;

    const char* text = lv_textarea_get_text(s_capacity);
    char* end = nullptr;
    float capacity = strtof(text, &end);
    if (end == text || *end != '\0' || !(capacity >= 0.5f && capacity <= 500.0f))
        return "Capacity must be 0.5 to 500 kWh";
    s.batteryCapacityKwh = capacity;

    long seconds;
    if (!parseInt(lv_textarea_get_text(s_poll), 1, 60, seconds)) return "Poll interval must be 1 to 60 seconds";
    s.pollSeconds = (uint8_t)seconds;
    s.backlightPct = (uint8_t)lv_slider_get_value(s_brightness);
    s.timeZone = (uint8_t)lv_dropdown_get_selected(s_timeZone);
    s.goodweGrid = (uint8_t)lv_dropdown_get_selected(s_goodweGrid);
    s.deyePhase = (uint8_t)lv_dropdown_get_selected(s_deyePhase);
    s.deyeGrid = (uint8_t)lv_dropdown_get_selected(s_deyeGrid);
    s.apEnabled = lv_dropdown_get_selected(s_apList) == 0 ? 1 : 0;    // list order: On, Off
    return nullptr;
}

// ---- Events --------------------------------------------------------------

void closeScreen() {
    boardSetBacklightPct(s_savedBrightness);           // discard an unsaved preview
    lv_timer_del(s_timer);
    lv_scr_load(s_dashboard);
    lv_obj_del_async(s_screen);                        // we may be inside one of its events
    s_screen = nullptr;
    s_scanning = false;
}

void onBack(lv_event_t*) {
    if (!saving()) closeScreen();
}

void onSave(lv_event_t*) {
    if (saving()) return;
    hideKeyboard();
    settingsGetCopy(s_pending);                        // keeps fields this screen does not show
    const char* error = readForm(s_pending);
    if (error) showMessage(error, COL_ERROR);
    else       startSave();
}

void onResetAnswer(lv_event_t* e) {
    lv_obj_t* box = lv_event_get_current_target(e);
    const char* button = lv_msgbox_get_active_btn_text(box);
    if (button && strcmp(button, "Reset") == 0 && !saving()) {
        settingsGetCopy(s_pending);                    // saved values, not the unsaved form
        s_pending.wifiSsid[0] = '\0';
        s_pending.wifiPass[0] = '\0';
        s_pending.apEnabled = 1;                       // the way back in must exist
        startSave();
    }
    lv_msgbox_close_async(box);
}

void onReset(lv_event_t*) {
    if (saving()) return;
    hideKeyboard();
    static const char* buttons[] = {"Reset", "Cancel", ""};
    lv_obj_t* box = lv_msgbox_create(NULL, "Reset to AP setup mode?",
        "The saved WiFi network is forgotten, the setup network is turned on and the display restarts. "
        "Other saved settings are kept.",
        buttons, false);
    themeStyleMessageBox(box);
    lv_obj_set_width(box, 520);
    lv_obj_center(box);
    lv_obj_add_event_cb(box, onResetAnswer, LV_EVENT_VALUE_CHANGED, NULL);
}

void onScan(lv_event_t*) {
    if (saving()) return;
    hideKeyboard();
    s_scanning = true;
    showMessage("Scanning for networks...", COL_TEXT);
}

void fillNetworkList() {
    static char options[40 + NET_SCAN_MAX * 34];
    size_t used = snprintf(options, sizeof(options), "%d found - choose one", s_networkCount);
    for (int i = 0; i < s_networkCount; i++) {
        char name[sizeof(s_networks[i].ssid)];
        strlcpy(name, s_networks[i].ssid, sizeof(name));
        for (char* p = name; *p; p++) if (*p == '\n') *p = ' ';   // '\n' separates options
        used += snprintf(options + used, sizeof(options) - used, "\n%s", name);
    }
    lv_dropdown_set_options(s_networkList, options);
    lv_dropdown_set_selected(s_networkList, 0);
}

void onNetworkChosen(lv_event_t*) {
    int index = (int)lv_dropdown_get_selected(s_networkList) - 1;   // entry 0 is the prompt
    if (index < 0 || index >= s_networkCount) return;
    lv_textarea_set_text(s_ssid, s_networks[index].ssid);
    lv_textarea_set_text(s_pass, "");
}

void setShown(lv_obj_t* caption, lv_obj_t* list, bool shown) {
    for (lv_obj_t* obj : {caption, list}) {
        if (shown) lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
        else       lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

// Only the options of the chosen make are shown
void showMakeOptions() {
    uint16_t type = lv_dropdown_get_selected(s_type);
    bool deye = type == INV_DEYE;
    setShown(s_goodweGridLabel, s_goodweGrid, type == INV_GOODWE);
    setShown(s_deyePhaseLabel, s_deyePhase, deye);
    setShown(s_deyeGridLabel, s_deyeGrid, deye && lv_dropdown_get_selected(s_deyePhase) == DEYE_SINGLE_PHASE);
}

// IP address and port for TCP; speed and parity for RS485
void showLinkOptions() {
    bool serial = lv_dropdown_get_selected(s_link) == MODBUS_LINK_RS485;
    setShown(s_ipLabel, s_ip, !serial);
    setShown(s_portLabel, s_port, !serial);
    setShown(s_baudLabel, s_baud, serial);
    setShown(s_parityLabel, s_parity, serial);
}

void onLinkChosen(lv_event_t*) {
    hideKeyboard();
    showLinkOptions();
}

void onDeyePhaseChosen(lv_event_t*) {
    hideKeyboard();
    showMakeOptions();
}

void onTypeChanged(lv_event_t*) {
    char unit[4];
    snprintf(unit, sizeof(unit), "%u",
             (unsigned)settingsDefaultUnitId((uint8_t)lv_dropdown_get_selected(s_type)));
    lv_textarea_set_text(s_unit, unit);
    showMakeOptions();
}

void onTextBox(lv_event_t* e) {
    lv_obj_t* box = lv_event_get_target(e);
    bool text = box == s_ssid || box == s_pass;
    lv_keyboard_set_mode(s_keyboard, text ? LV_KEYBOARD_MODE_TEXT_LOWER : LV_KEYBOARD_MODE_NUMBER);
    lv_keyboard_set_textarea(s_keyboard, box);
    lv_obj_clear_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
}

void onKeyboardDone(lv_event_t*) {
    hideKeyboard();
}

void showBrightnessValue() {
    char buf[24];
    snprintf(buf, sizeof(buf), "Brightness %d%%", (int)lv_slider_get_value(s_brightness));
    lv_label_set_text(s_brightnessLabel, buf);
}

void onBrightness(lv_event_t*) {
    showBrightnessValue();
    boardSetBacklightPct((uint8_t)lv_slider_get_value(s_brightness));   // live preview
}

// ---- Checking for updates --------------------------------------------------

// The button's words follow the state; a new result is also announced in the message line
void showOnline(const OnlineInfo& info, bool announce) {
    lv_obj_t* label = lv_obj_get_child(s_updateButton, 0);
    const char* text = "Check for updates";
    if (info.state == ONLINE_AVAILABLE)        text = "Download update";
    else if (info.state == ONLINE_CHECKING)    text = "Checking...";
    else if (info.state == ONLINE_DOWNLOADING) text = "Downloading...";
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
    if (info.state == ONLINE_CHECKING || info.state == ONLINE_DOWNLOADING) lv_obj_add_state(s_updateButton, LV_STATE_DISABLED);
    else                                                                   lv_obj_clear_state(s_updateButton, LV_STATE_DISABLED);
    if (!announce) return;
    if (info.state == ONLINE_FAILED)                                   showMessage(info.message, COL_ERROR);
    else if (info.state == ONLINE_AVAILABLE || info.state == ONLINE_UP_TO_DATE) showMessage(info.message, COL_OK);
    else if (info.state == ONLINE_CHECKING || info.state == ONLINE_DOWNLOADING) showMessage(info.message, COL_TEXT);
}

void refreshOnline() {
    OnlineInfo info;
    otaOnlineGetInfo(info);
    if (info.serial == s_shownOnlineSerial) return;
    s_shownOnlineSerial = info.serial;
    showOnline(info, true);
}

void onUpdate(lv_event_t*) {
    if (saving()) return;
    hideKeyboard();
    OnlineInfo info;
    otaOnlineGetInfo(info);
    const char* refused = info.state == ONLINE_AVAILABLE ? otaOnlineStartDownload() : otaOnlineStartCheck();
    if (refused) showMessage(refused, COL_ERROR);
}

// ---- Memory diagnostics --------------------------------------------------

const char* memLocation(const void* p) {
    if (!p) return "none";
    return esp_ptr_external_ram(p) ? "PSRAM" : "internal";
}

// "free / total, lowest free since boot" in KB. Every call here only reads counters.
// NEVER add heap_caps_get_largest_free_block() or heap_caps_get_info() to this: they walk every
// allocation with interrupts switched off (0.7 to 2 ms on the PSRAM heap, measured), the screen's
// refill interrupt cannot wait that long (about 0.45 ms), and the picture loses sync.
void formatHeap(char* buf, size_t len, const char* name, uint32_t caps) {
    snprintf(buf, len, "%s KB: free %u / %u   min %u", name,
             (unsigned)(heap_caps_get_free_size(caps) / 1024),
             (unsigned)(heap_caps_get_total_size(caps) / 1024),
             (unsigned)(heap_caps_get_minimum_free_size(caps) / 1024));
}

// Reports where LVGL memory really is: a live object, a test allocation
// through LVGL's allocator, and the display's draw buffer.
void refreshMemory() {
    char internal[80];
    char psram[80];
    formatHeap(internal, sizeof(internal), "Internal", MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    formatHeap(psram, sizeof(psram), "PSRAM", MALLOC_CAP_SPIRAM);

    void* big = lv_mem_alloc(8 * 1024);
    const char* bigLocation = memLocation(big);
    if (big) lv_mem_free(big);
    const void* frame = lv_disp_get_default()->driver->draw_buf->buf1;

    char buf[256];
    snprintf(buf, sizeof(buf), "%s\n%s\nLVGL objects: %s   8 KB alloc: %s   frame buffer: %s",
             internal, psram, memLocation(s_memLabel), bigLocation, memLocation(frame));
    if (strcmp(buf, lv_label_get_text(s_memLabel)) != 0) lv_label_set_text(s_memLabel, buf);
}

// Where to find the web page; the main screens only show it when something is wrong
void refreshAddress() {
    NetInfo net;
    netGetInfo(net);
    char buf[128];
    if (net.mode == NET_OFF) {
        snprintf(buf, sizeof(buf), "No WiFi network is saved and the setup network is off");
    } else if (net.mode == NET_AP) {       // over RS485 this is the only place these are shown
        snprintf(buf, sizeof(buf), "Setup WiFi: %s (password %s), open http://%s",
                 net.ssid, NET_AP_PASSWORD, net.ip);
    } else {
        snprintf(buf, sizeof(buf), "This display's IP address: %s", net.ip);
    }
    if (strcmp(buf, lv_label_get_text(s_addressLabel)) != 0) lv_label_set_text(s_addressLabel, buf);
}

// Runs in the LVGL task
void onTick(lv_timer_t*) {
    static uint8_t ticks = 0;
    refreshOnline();
    if (++ticks >= TICKS_PER_MEMORY_UPDATE) {
        ticks = 0;
        refreshMemory();
        refreshAddress();
    }
    if (s_scanning) {
        // netScan() does not wait for the scan to finish
        NetScanState state = netScan(s_networks, s_networkCount);
        if (state == NET_SCAN_DONE) {
            s_scanning = false;
            fillNetworkList();
            showMessage("Scan complete. Choose a network from the list.", COL_TEXT);
        } else if (state == NET_SCAN_FAILED) {
            s_scanning = false;
            showMessage("Could not scan. Try again in a few seconds.", COL_ERROR);
        }
    }
    if (s_saveState == SAVE_DONE) {
        showMessage("Saved. Restarting...", COL_OK);
    } else if (s_saveState == SAVE_FAILED) {
        s_saveState = SAVE_IDLE;
        showMessage("Could not write settings", COL_ERROR);
    }
}

// ---- Building the screen -------------------------------------------------

lv_obj_t* createLabel(const char* text, const lv_font_t* font, uint32_t color,
                      lv_coord_t x, lv_coord_t y) {
    lv_obj_t* label = lv_label_create(s_screen);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_pos(label, x, y);
    return label;
}

lv_obj_t* createButton(const char* text, lv_coord_t x, lv_coord_t y, lv_coord_t w,
                       lv_event_cb_t callback) {
    lv_obj_t* button = lv_btn_create(s_screen);
    lv_obj_set_pos(button, x, y);
    lv_obj_set_size(button, w, 46);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, NULL);
    lv_obj_t* label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
    lv_obj_center(label);
    return button;
}

lv_obj_t* createTextBox(lv_coord_t x, lv_coord_t y, lv_coord_t w, uint32_t maxLength,
                        const char* accepted, const char* value) {
    lv_obj_t* box = lv_textarea_create(s_screen);
    themeStyleField(box);
    lv_textarea_set_one_line(box, true);
    lv_textarea_set_max_length(box, maxLength);
    if (accepted) lv_textarea_set_accepted_chars(box, accepted);
    lv_textarea_set_text(box, value);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_width(box, w);
    lv_obj_add_event_cb(box, onTextBox, LV_EVENT_CLICKED, NULL);
    return box;
}

// A caption on the left of a column with its number box on the right
lv_obj_t* createNumberRow(int column, int row, const char* caption, uint32_t maxLength,
                          const char* accepted, const char* value, lv_obj_t** captionOut = nullptr) {
    lv_obj_t* label = createLabel(caption, &lv_font_montserrat_20, COL_MUTED,
                                  COLUMN_X[column], ROW_Y[row] + 8);
    if (captionOut) *captionOut = label;
    return createTextBox(COLUMN_X[column] + 140, ROW_Y[row], COLUMN_W - 140, maxLength, accepted, value);
}

lv_obj_t* createDropdown(lv_coord_t x, lv_coord_t y, lv_coord_t w, const char* options,
                         lv_event_cb_t callback) {
    lv_obj_t* list = lv_dropdown_create(s_screen);
    themeStyleDropdown(list);
    lv_dropdown_set_options(list, options);
    lv_obj_set_pos(list, x, y);
    lv_obj_set_width(list, w);
    lv_obj_add_event_cb(list, callback, LV_EVENT_VALUE_CHANGED, NULL);
    return list;
}

void createWifiColumn(const Settings& s) {
    createLabel("WiFi", &lv_font_montserrat_20, COL_TEXT, COLUMN_X[0], 74);
    createButton("Scan for networks", COLUMN_X[0], ROW_Y[0] - 4, COLUMN_W, onScan);
    s_networkList = createDropdown(COLUMN_X[0], ROW_Y[1], COLUMN_W, "Not scanned yet", onNetworkChosen);
    s_ssid = createTextBox(COLUMN_X[0], ROW_Y[2], COLUMN_W, 32, nullptr, s.wifiSsid);
    lv_textarea_set_placeholder_text(s_ssid, "Network name");
    s_pass = createTextBox(COLUMN_X[0], ROW_Y[3], COLUMN_W, 64, nullptr, "");
    lv_textarea_set_password_mode(s_pass, true);
    lv_textarea_set_placeholder_text(s_pass, "Password (blank keeps saved)");
}

// Choosing from a list closes the keyboard
void onListChosen(lv_event_t*) {
    hideKeyboard();
}

// A caption and list in the middle column
lv_obj_t* createLinkRow(lv_obj_t*& caption, const char* text, lv_coord_t y, const char* options,
                        lv_event_cb_t callback, uint8_t selected) {
    caption = createLabel(text, &lv_font_montserrat_20, COL_MUTED, COLUMN_X[1], y + 8);
    lv_obj_t* list = createDropdown(COLUMN_X[1] + 140, y, COLUMN_W - 140, options, callback);
    lv_dropdown_set_selected(list, selected);
    return list;
}

// Under the WiFi column. Takes effect after saving, which restarts the display.
void createSetupNetworkRow(const Settings& s) {
    createLabel("Setup WiFi", &lv_font_montserrat_20, COL_MUTED, COLUMN_X[0], EXTRA_ROW_Y + 8);
    s_apList = createDropdown(COLUMN_X[0] + 140, EXTRA_ROW_Y, COLUMN_W - 140, "On\nOff", onListChosen);
    lv_dropdown_set_selected(s_apList, s.apEnabled ? 0 : 1);
}

// Speed and parity share their rows with IP address and port
void createLinkOptions(const Settings& s) {
    static char bauds[48];
    size_t used = 0;
    for (uint8_t i = 0; i < settingsRtuBaudCount() && used < sizeof(bauds); i++) {
        used += snprintf(bauds + used, sizeof(bauds) - used, "%s%u", i ? "\n" : "", (unsigned)settingsRtuBaud(i));
    }
    s_baud = createLinkRow(s_baudLabel, "Speed", ROW_Y[1], bauds, onListChosen, s.rtuBaud);
    s_parity = createLinkRow(s_parityLabel, "Parity", ROW_Y[2], "None\nEven\nOdd", onListChosen, s.rtuParity);
    lv_obj_t* caption;
    s_link = createLinkRow(caption, "Connection", EXTRA_ROW_Y, "TCP\nRS485", onLinkChosen, s.modbusLink);
    showLinkOptions();
}

void createInverterColumn(const Settings& s) {
    createLabel("Inverter", &lv_font_montserrat_20, COL_TEXT, COLUMN_X[1], 74);
    createLabel("Type", &lv_font_montserrat_20, COL_MUTED, COLUMN_X[1], ROW_Y[0] + 8);
    s_type = createDropdown(COLUMN_X[1] + 140, ROW_Y[0], COLUMN_W - 140,
                            "Sigenergy\nDeye\nGoodWe\nSimulation", onTypeChanged);
    lv_dropdown_set_selected(s_type, s.inverterType);

    char buf[8];
    s_ip = createNumberRow(1, 1, "IP address", 15, "0123456789.", s.inverterIp, &s_ipLabel);
    snprintf(buf, sizeof(buf), "%u", (unsigned)s.inverterPort);
    s_port = createNumberRow(1, 2, "Port", 5, "0123456789", buf, &s_portLabel);
    createLinkOptions(s);
    snprintf(buf, sizeof(buf), "%u", (unsigned)s.modbusUnitId);
    s_unit = createNumberRow(1, 3, "Unit ID", 3, "0123456789", buf);
}

void createTimeZoneRow(const Settings& s) {
    static char names[400];
    size_t used = 0;
    for (uint8_t i = 0; i < settingsTimeZoneCount() && used < sizeof(names); i++) {
        used += snprintf(names + used, sizeof(names) - used, "%s%s", i ? "\n" : "", settingsTimeZoneName(i));
    }
    createLabel("Time zone", &lv_font_montserrat_20, COL_MUTED, COLUMN_X[2], ROW_Y[2] + 8);
    s_timeZone = createDropdown(COLUMN_X[2] + 140, ROW_Y[2], COLUMN_W - 140, names, onListChosen);
    lv_dropdown_set_selected(s_timeZone, s.timeZone);
}

// A caption and list for one make's option, in the third column
lv_obj_t* createOptionRow(lv_obj_t*& caption, const char* text, lv_coord_t y, const char* options,
                          lv_event_cb_t callback, uint8_t selected) {
    caption = createLabel(text, &lv_font_montserrat_20, COL_MUTED, COLUMN_X[2], y + 8);
    lv_obj_t* list = createDropdown(COLUMN_X[2] + 140, y, COLUMN_W - 140, options, callback);
    lv_dropdown_set_selected(list, selected);
    return list;
}

// List orders match GoodweGridSource, DeyePhase and DeyeGridSource. GoodWe and Deye
// share a row; only the chosen make's rows are visible.
void createMakeOptions(const Settings& s) {
    s_goodweGrid = createOptionRow(s_goodweGridLabel, "GoodWe grid", ROW_Y[3],
                                   "Grid meter\nInverter", onListChosen, s.goodweGrid);
    s_deyePhase = createOptionRow(s_deyePhaseLabel, "Deye type", ROW_Y[3],
                                  "Three-phase\nSingle-phase", onDeyePhaseChosen, s.deyePhase);
    s_deyeGrid = createOptionRow(s_deyeGridLabel, "Deye grid", EXTRA_ROW_Y,
                                 "169 Grid\n172 CT clamp", onListChosen, s.deyeGrid);
    showMakeOptions();
}

void createBatteryColumn(const Settings& s) {
    createLabel("Battery and updates", &lv_font_montserrat_20, COL_TEXT, COLUMN_X[2], 74);
    char buf[16];
    snprintf(buf, sizeof(buf), "%g", (double)s.batteryCapacityKwh);
    s_capacity = createNumberRow(2, 0, "Capacity kWh", 7, "0123456789.", buf);
    snprintf(buf, sizeof(buf), "%u", (unsigned)s.pollSeconds);
    s_poll = createNumberRow(2, 1, "Poll seconds", 2, "0123456789", buf);
    createTimeZoneRow(s);
    createMakeOptions(s);
}

void createLowerArea(const Settings& s) {
    s_message = createLabel("", &lv_font_montserrat_20, COL_TEXT, 16, 382);

    s_brightnessLabel = createLabel("", &lv_font_montserrat_20, COL_TEXT, 16, 410);
    s_brightness = lv_slider_create(s_screen);
    lv_obj_set_pos(s_brightness, 240, 416);
    lv_obj_set_size(s_brightness, 720, 14);
    lv_obj_set_style_bg_color(s_brightness, lv_color_hex(THEME_TRACK), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_brightness, lv_color_hex(THEME_MUTED), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_brightness, lv_color_hex(THEME_TEXT), LV_PART_KNOB);
    lv_slider_set_range(s_brightness, 5, 100);
    lv_slider_set_value(s_brightness, s.backlightPct, LV_ANIM_OFF);
    lv_obj_add_event_cb(s_brightness, onBrightness, LV_EVENT_VALUE_CHANGED, NULL);
    showBrightnessValue();

    s_addressLabel = createLabel("", &lv_font_montserrat_20, COL_MUTED, 16, 448);
    refreshAddress();

    lv_obj_t* reset = createButton("Reset to AP setup mode", 16, 490, 270, onReset);
    lv_obj_set_style_bg_color(reset, lv_color_hex(COL_RED), 0);
    s_updateButton = createButton("Check for updates", 298, 490, 235, onUpdate);   // left of the memory readout
    OnlineInfo online;
    otaOnlineGetInfo(online);
    s_shownOnlineSerial = online.serial;                   // an old result is not shown again
    showOnline(online, false);
    createLabel("Save restarts the display to apply changes. Back discards them.",
                &lv_font_montserrat_14, COL_MUTED, 16, 566);
}

// Bottom right, beside the reset button
void createMemoryReadout() {
    s_memLabel = createLabel("", &lv_font_montserrat_14, COL_MUTED, 0, 0);
    lv_obj_set_style_text_align(s_memLabel, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(s_memLabel, LV_ALIGN_TOP_RIGHT, -16, 486);
    refreshMemory();
}

void createKeyboard() {
    s_keyboard = lv_keyboard_create(s_screen);         // created last so it is on top
    themeStyleKeyboard(s_keyboard);
    lv_obj_set_size(s_keyboard, 1024, KEYBOARD_H);
    lv_obj_add_event_cb(s_keyboard, onKeyboardDone, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_keyboard, onKeyboardDone, LV_EVENT_CANCEL, NULL);
    hideKeyboard();
}

}  // namespace

void settingsUiOpen() {
    if (s_screen) return;
    Settings s;
    settingsGetCopy(s);
    s_savedBrightness = s.backlightPct;

    s_dashboard = lv_scr_act();
    s_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_screen, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);

    createButton("Back", 16, 10, 120, onBack);
    createLabel("Settings", &lv_font_montserrat_28, COL_TEXT, 452, 18);
    createButton("Save", 888, 10, 120, onSave);
    createWifiColumn(s);
    createSetupNetworkRow(s);
    createInverterColumn(s);
    createBatteryColumn(s);
    createLowerArea(s);
    createMemoryReadout();
    createKeyboard();
    memset(&s, 0, sizeof(s));                          // held the WiFi password

    s_timer = lv_timer_create(onTick, TICK_MS, NULL);
    lv_scr_load(s_screen);
    ESP_LOGI(TAG_SETTINGS, "Opened. Free: internal %u KB, PSRAM %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}
