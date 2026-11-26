// EnergyUI.cpp
#include "EnergyUI.h"
#include "Clock.h"
#include "FlowDiagram.h"
#include "Settings.h"

#include <stdio.h>
#include <string.h>

namespace {

const uint32_t OLD_AFTER_MS = 5 * 60 * 1000;      // readings normally arrive every minute
const double   RING_MIN_KWH = 0.05;
const uint16_t FULL_DAY_SLACK_MIN = 5;            // a baseline this close to midnight is "today"

FlowDiagram s_diagram;                            // static: LVGL points into it
lv_obj_t*   s_note;                               // under the title
lv_obj_t*   s_clock;                              // top right, left of the gear
char        s_inverterName[16];
char        s_zoneName[24];
bool        s_faded = false;

void formatKwh(char* buf, size_t size, const char* prefix, double kwh) {
    const char* format = kwh < 99.995 ? "%s%.2f kWh" : kwh < 999.95 ? "%s%.1f kWh" : "%s%.0f kWh";
    snprintf(buf, size, format, prefix, kwh);
}

void setKwh(lv_obj_t* label, const char* prefix, double kwh, bool known) {
    char buf[32] = "--";
    if (known) formatKwh(buf, sizeof(buf), prefix, kwh);
    flowSetText(label, buf);
}

void updateTotals(const EnergyView& e) {
    bool known = e.haveTotals;
    setKwh(s_diagram.solarValue, "", e.today[ENERGY_SOLAR], known);
    setKwh(s_diagram.homeValue, "", e.today[ENERGY_HOME], known);
    setKwh(s_diagram.gridValue, LV_SYMBOL_LEFT " ", e.today[ENERGY_EXPORTED], known);
    setKwh(s_diagram.gridValue2, LV_SYMBOL_RIGHT " ", e.today[ENERGY_IMPORTED], known);
    setKwh(s_diagram.batteryValue, LV_SYMBOL_DOWN " ", e.today[ENERGY_CHARGED], known);
    setKwh(s_diagram.batteryValue2, LV_SYMBOL_UP " ", e.today[ENERGY_DISCHARGED], known);
}

double clampTo(double v, double top) { return v < 0 ? 0 : v > top ? top : v; }

// An estimate of where today's home energy came from: solar is what was neither exported
// nor stored; the rest is shared between battery and grid in proportion to what they gave
void updateRing(const EnergyView& e) {
    double home = e.haveTotals ? e.today[ENERGY_HOME] : 0;
    double solar = clampTo(e.today[ENERGY_SOLAR] - e.today[ENERGY_EXPORTED] - e.today[ENERGY_CHARGED], home);
    double rest = home - solar;
    double given = e.today[ENERGY_DISCHARGED] + e.today[ENERGY_IMPORTED];
    double battery = given > 0 ? rest * e.today[ENERGY_DISCHARGED] / given : 0;
    double grid = given > 0 ? rest * e.today[ENERGY_IMPORTED] / given : 0;
    flowDiagramSetHomeShares(s_diagram, (float)solar, (float)battery, (float)grid, (float)RING_MIN_KWH);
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
    flowSetText(s_note, text);
    flowSetTextColor(s_note, problem ? THEME_ERROR : THEME_MUTED);
    return old;
}

// Local time in the chosen zone, 24-hour
void updateClock() {
    char text[8] = "--:--";                       // until the internet time arrives
    uint32_t day;
    uint16_t minute;
    if (clockNow(day, minute)) {
        snprintf(text, sizeof(text), "%02u:%02u", (unsigned)(minute / 60), (unsigned)(minute % 60));
    }
    flowSetText(s_clock, text);
}

void createClock() {
    s_clock = lv_label_create(s_diagram.screen);
    lv_obj_set_style_text_font(s_clock, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(s_clock, lv_color_hex(THEME_TEXT), 0);
    lv_label_set_text(s_clock, "--:--");
    lv_obj_align(s_clock, LV_ALIGN_TOP_RIGHT, -84, 16);
}

}  // namespace

lv_obj_t* energyCreate() {
    flowDiagramCreate(s_diagram, "Energy Today", true, false);
    strlcpy(s_inverterName, inverterTypeName(g_settings.inverterType), sizeof(s_inverterName));
    strlcpy(s_zoneName, settingsTimeZoneName(g_settings.timeZone), sizeof(s_zoneName));

    s_note = lv_label_create(s_diagram.screen);
    lv_obj_set_style_text_font(s_note, &lv_font_montserrat_20, 0);
    lv_label_set_text(s_note, "");
    lv_obj_set_pos(s_note, 16, 62);
    createClock();
    return s_diagram.screen;
}

void energyUpdate(const EnergyView& energy, const InverterData& live) {
    updateClock();
    updateTotals(energy);
    updateRing(energy);
    if (live.valid) {
        char soc[8];
        snprintf(soc, sizeof(soc), "%d%%", (int)(live.socPct + 0.5f));
        flowSetText(s_diagram.socValue, soc);
        flowSetText(s_diagram.batteryIcon, flowBatterySymbol(live.socPct));
    }
    bool old = updateNote(energy);
    if (old != s_faded) {
        s_faded = old;
        flowDiagramSetFaded(s_diagram, old);
    }
}
