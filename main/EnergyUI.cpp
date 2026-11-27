// EnergyUI.cpp - today's kWh on cards laid out like the Power Flow screen
#include "EnergyUI.h"
#include "Cards.h"
#include "Clock.h"
#include "HeaderBar.h"
#include "Settings.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

const uint32_t OLD_AFTER_MS = 5 * 60 * 1000;      // readings normally arrive every minute
const double   FLOW_MIN_KWH = 0.05;               // less than this leaves a line or the bar grey
const uint16_t FULL_DAY_SLACK_MIN = 5;            // a baseline this close to midnight is "today"

const lv_coord_t SIDE_CARD_W = 310;
const lv_coord_t SIDE_CARD_H = 160;               // taller: Grid has two values
const lv_coord_t BAR_W = 262;
const lv_coord_t BAR_H = 14;
const int        SOURCE_COUNT = 3;                // solar, battery, grid

enum NodeIndex { NODE_SOLAR, NODE_GRID, NODE_BATTERY, NODE_HOUSE, NODE_COUNT };

lv_obj_t* s_screen;
lv_obj_t* s_note;                                 // under the title
lv_obj_t* s_clock;                                // top right, left of the live state
Card      s_batteryCard;
CardValue s_solar, s_house, s_imported, s_exported, s_charged, s_discharged;
lv_obj_t* s_sources[SOURCE_COUNT];                // segments of the House card's bar
lv_obj_t* s_links[NODE_COUNT];
char      s_inverterName[16];
char      s_zoneName[24];
bool      s_faded = false;

// ---- Building ------------------------------------------------------------

void createLinks() {
    // card positions match the line ends below; LVGL keeps pointers to the points
    static const lv_point_t ends[NODE_COUNT][2] = {
        {{HUB_X, 200}, {HUB_X, HUB_Y - HUB_R}},
        {{334, HUB_Y}, {HUB_X - HUB_R, HUB_Y}},
        {{HUB_X, 446}, {HUB_X, HUB_Y + HUB_R}},
        {{690, HUB_Y}, {HUB_X + HUB_R, HUB_Y}},
    };
    for (int i = 0; i < NODE_COUNT; i++) s_links[i] = linkCreate(s_screen, ends[i]);
}

void createSolarCard() {
    Card card = cardCreate(s_screen, "Solar", 357, 72, 310, 128, THEME_SOLAR);
    s_solar = cardValueCreate(card, "kWh", THEME_SOLAR, 0, 40);
    lv_obj_align(uiLabel(card.box, "Produced", &lv_font_montserrat_20, THEME_TEXT),
                 LV_ALIGN_BOTTOM_MID, 0, -8);
}

// One of the Grid card's rows: a caption on the left, the value to its right
CardValue createGridRow(const Card& card, const char* caption, uint32_t color, lv_coord_t y) {
    lv_obj_t* label = uiLabel(card.box, caption, &lv_font_montserrat_20, THEME_TEXT);
    lv_obj_set_pos(label, 24, y + 20);
    return cardValueCreate(card, "kWh", color, 40, y);
}

void createGridCard() {
    Card card = cardCreate(s_screen, "Grid", 24, HUB_Y - SIDE_CARD_H / 2, SIDE_CARD_W, SIDE_CARD_H,
                           THEME_MUTED);
    s_imported = createGridRow(card, "Import", THEME_IMPORT, 46);
    s_exported = createGridRow(card, "Export", THEME_EXPORT, 100);
}

// A bar split by where the house's energy came from
void createSourceBar(const Card& card) {
    lv_obj_t* track = uiShape(card.box, BAR_W, BAR_H, BAR_H / 2, THEME_TRACK);
    lv_obj_align(track, LV_ALIGN_TOP_MID, 0, 108);
    lv_obj_set_style_clip_corner(track, true, 0);
    const uint32_t colors[SOURCE_COUNT] = {THEME_SOLAR, THEME_BATTERY, THEME_IMPORT};
    for (int i = 0; i < SOURCE_COUNT; i++) {
        s_sources[i] = uiShape(track, 0, BAR_H, 0, colors[i]);
        lv_obj_add_flag(s_sources[i], LV_OBJ_FLAG_HIDDEN);
    }
}

void createHouseCard() {
    Card card = cardCreate(s_screen, "House", 690, HUB_Y - SIDE_CARD_H / 2, SIDE_CARD_W, SIDE_CARD_H,
                           THEME_LOAD);
    s_house = cardValueCreate(card, "kWh", THEME_LOAD, 0, 44);
    createSourceBar(card);
    lv_obj_align(uiLabel(card.box, "Used", &lv_font_montserrat_20, THEME_TEXT),
                 LV_ALIGN_BOTTOM_MID, 0, -8);
}

CardValue createBatteryColumn(const char* caption, lv_coord_t centreX) {
    CardValue v = cardValueCreate(s_batteryCard, "kWh", THEME_BATTERY, centreX, 40);
    lv_obj_align(uiLabel(s_batteryCard.box, caption, &lv_font_montserrat_20, THEME_TEXT),
                 LV_ALIGN_BOTTOM_MID, centreX, -8);
    return v;
}

void createBatteryCard() {
    s_batteryCard = cardCreate(s_screen, "Battery", 262, 446, 500, 128, THEME_BATTERY);
    s_charged = createBatteryColumn("Charged", -122);
    s_discharged = createBatteryColumn("Discharged", 122);
}

void createHeading() {
    lv_obj_set_pos(uiLabel(s_screen, "Energy Today", &lv_font_montserrat_28, THEME_TEXT),
                   20, HEADER_H + 10);
    s_note = uiLabel(s_screen, "", &lv_font_montserrat_20, THEME_MUTED);
    lv_obj_set_pos(s_note, 20, HEADER_H + 50);
}

void createClock() {
    s_clock = uiLabel(s_screen, "--:--", &lv_font_montserrat_28, THEME_TEXT);
    lv_obj_align(s_clock, LV_ALIGN_TOP_RIGHT, -300, 15);
}

// ---- Updating ------------------------------------------------------------

void setKwh(CardValue& v, double kwh, bool known) {
    char buf[16] = "--";
    if (known) {
        const char* format = kwh < 99.995 ? "%.2f" : kwh < 999.95 ? "%.1f" : "%.0f";
        snprintf(buf, sizeof(buf), format, kwh);
    }
    cardValueSet(v, buf);
}

void updateTotals(const EnergyView& e) {
    bool known = e.haveTotals;
    setKwh(s_solar, e.today[ENERGY_SOLAR], known);
    setKwh(s_house, e.today[ENERGY_HOME], known);
    setKwh(s_imported, e.today[ENERGY_IMPORTED], known);
    setKwh(s_exported, e.today[ENERGY_EXPORTED], known);
    setKwh(s_charged, e.today[ENERGY_CHARGED], known);
    setKwh(s_discharged, e.today[ENERGY_DISCHARGED], known);
}

// A line takes its card's colour once any energy has gone through it today
void updateLinks(const EnergyView& e) {
    const double through[NODE_COUNT] = {
        e.today[ENERGY_SOLAR],
        e.today[ENERGY_IMPORTED] + e.today[ENERGY_EXPORTED],
        e.today[ENERGY_CHARGED] + e.today[ENERGY_DISCHARGED],
        e.today[ENERGY_HOME],
    };
    const uint32_t colors[NODE_COUNT] = {THEME_SOLAR, THEME_MUTED, THEME_BATTERY, THEME_LOAD};
    for (int i = 0; i < NODE_COUNT; i++) {
        linkSetColor(s_links[i], colors[i], e.haveTotals && through[i] >= FLOW_MIN_KWH);
    }
}

void setSegment(lv_obj_t* segment, lv_coord_t x, lv_coord_t w) {
    if (w <= 0) {
        lv_obj_add_flag(segment, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (lv_obj_get_style_x(segment, LV_PART_MAIN) != x ||
        lv_obj_get_style_width(segment, LV_PART_MAIN) != w) {
        lv_obj_set_x(segment, x);
        lv_obj_set_width(segment, w);
    }
    lv_obj_clear_flag(segment, LV_OBJ_FLAG_HIDDEN);
}

double clampTo(double v, double top) { return v < 0 ? 0 : v > top ? top : v; }

// An estimate of where today's home energy came from: solar is what was neither exported
// nor stored; the rest is shared between battery and grid in proportion to what they gave
void updateSources(const EnergyView& e) {
    double home = e.haveTotals ? e.today[ENERGY_HOME] : 0;
    double solar = clampTo(e.today[ENERGY_SOLAR] - e.today[ENERGY_EXPORTED] - e.today[ENERGY_CHARGED], home);
    double rest = home - solar;
    double given = e.today[ENERGY_DISCHARGED] + e.today[ENERGY_IMPORTED];
    double battery = given > 0 ? rest * e.today[ENERGY_DISCHARGED] / given : 0;
    double grid = given > 0 ? rest * e.today[ENERGY_IMPORTED] / given : 0;

    const double share[SOURCE_COUNT] = {solar, battery, grid};
    double total = solar + battery + grid, before = 0;
    for (int i = 0; i < SOURCE_COUNT; i++) {
        lv_coord_t start = 0, end = 0;
        if (total >= FLOW_MIN_KWH) {
            start = (lv_coord_t)lround(BAR_W * before / total);
            end = (lv_coord_t)lround(BAR_W * (before + share[i]) / total);
        }
        setSegment(s_sources[i], start, end - start);
        before += share[i];
    }
}

void formatPeriod(char* buf, size_t size, const EnergyView& e) {
    if (e.sinceMinute <= FULL_DAY_SLACK_MIN) {
        snprintf(buf, size, "Today, from midnight\n(%s time)", s_zoneName);
    } else {
        snprintf(buf, size, "Since %02u:%02u today\n(%s time)",
                 (unsigned)(e.sinceMinute / 60), (unsigned)(e.sinceMinute % 60), s_zoneName);
    }
}

// Returns true when the totals shown are too old to trust
bool updateNote(const EnergyView& e) {
    char text[160];
    bool problem = false, old = false;
    if (e.state == ENERGY_NOT_AVAILABLE) {
        snprintf(text, sizeof(text), "Energy totals are not\navailable for %s yet", s_inverterName);
    } else if (e.state == ENERGY_WAITING_CLOCK) {
        snprintf(text, sizeof(text), "Waiting for the time\nfrom the internet");
    } else if (!e.haveTotals) {
        problem = e.status[0] != '\0';
        snprintf(text, sizeof(text), "Waiting for today's totals\n%s", e.status);
    } else {
        uint32_t ageMs = inverterMillis() - e.updatedMillis;
        old = ageMs >= OLD_AFTER_MS;
        if (old) {
            problem = true;
            snprintf(text, sizeof(text), "No new totals for %u min\n%s", (unsigned)(ageMs / 60000), e.status);
        } else {
            formatPeriod(text, sizeof(text), e);
        }
    }
    uiSetText(s_note, text);
    uiSetTextColor(s_note, problem ? THEME_ERROR : THEME_MUTED);
    return old;
}

void updateBatteryTitle(const InverterData& live) {
    if (!live.valid) return;
    char title[24];
    snprintf(title, sizeof(title), "Battery   %d%%", (int)(live.socPct + 0.5f));
    uiSetText(s_batteryCard.title, title);
}

void setFaded(bool faded) {
    if (faded == s_faded) return;
    s_faded = faded;
    lv_obj_t* values[] = {s_solar.value, s_house.value, s_imported.value, s_exported.value,
                          s_charged.value, s_discharged.value};
    for (lv_obj_t* value : values) {
        lv_obj_set_style_opa(value, faded ? LV_OPA_60 : LV_OPA_COVER, 0);     // stays readable
    }
}

// Local time in the chosen zone, 24-hour
void updateClock() {
    if (!s_clock) createClock();                  // after the header bar, so it is on top
    char text[8] = "--:--";                       // until the internet time arrives
    uint32_t day;
    uint16_t minute;
    if (clockNow(day, minute)) {
        snprintf(text, sizeof(text), "%02u:%02u", (unsigned)(minute / 60), (unsigned)(minute % 60));
    }
    uiSetText(s_clock, text);
}

}  // namespace

lv_obj_t* energyCreate() {
    strlcpy(s_inverterName, inverterTypeName(g_settings.inverterType), sizeof(s_inverterName));
    strlcpy(s_zoneName, settingsTimeZoneName(g_settings.timeZone), sizeof(s_zoneName));

    s_screen = uiScreen();
    createLinks();                                // first, so the cards are on top
    hubCreate(s_screen, "Today");
    createSolarCard();
    createGridCard();
    createHouseCard();
    createBatteryCard();
    createHeading();
    return s_screen;
}

void energyUpdate(const EnergyView& energy, const InverterData& live) {
    updateClock();
    updateTotals(energy);
    updateLinks(energy);
    updateSources(energy);
    updateBatteryTitle(live);
    setFaded(updateNote(energy));
}
