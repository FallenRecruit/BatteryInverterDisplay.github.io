// Inverter.cpp - factory and helpers
#include "Inverter.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

void inverterDataInit(InverterData& d) {
    memset(&d, 0, sizeof(d));
    d.hoursToFullOrEmpty = -1.0f;
    inverterSetStatus(d, "Starting");
}

void inverterSetStatus(InverterData& d, const char* text) {
    strncpy(d.status, text, sizeof(d.status) - 1);
    d.status[sizeof(d.status) - 1] = '\0';
}

InverterDriver* inverterCreate(const Settings& s) {
    switch (s.inverterType) {
        case INV_SIGENERGY: return createSigenergyDriver(s);
        case INV_DEYE:      return createDeyeDriver(s);
        case INV_GOODWE:    return createGoodweDriver(s);
        case INV_SIM:       return createSimDriver(s);
        default:            return nullptr;
    }
}

float computeTimeRemaining(float socPct, float batteryKw, float capacityKwh,
                           float minSocPct, float maxSocPct) {
    if (!(capacityKwh > 0.0f)) return -1.0f;

    float hours;
    if (batteryKw > 0.05f) {                                   // charging
        hours = (maxSocPct - socPct) / 100.0f * capacityKwh / batteryKw;
    } else if (batteryKw < -0.05f) {                           // discharging
        hours = (socPct - minSocPct) / 100.0f * capacityKwh / -batteryKw;
    } else {
        return -1.0f;                                          // idle
    }
    return hours < 0.0f ? 0.0f : hours;
}

BatteryState batteryState(const InverterData& d) {
    if (d.hoursToFullOrEmpty < 0.0f) return BATTERY_IDLE;
    bool atLimit = d.hoursToFullOrEmpty == 0.0f;          // computeTimeRemaining() clamps to 0
    if (d.batteryAvgKw > 0.0f) return atLimit ? BATTERY_FULL : BATTERY_CHARGING;
    return atLimit ? BATTERY_EMPTY : BATTERY_DISCHARGING;
}

void formatTimeRemaining(char* buf, size_t bufLen, float hours) {
    if (hours < 0.0f) {
        snprintf(buf, bufLen, "Idle");
        return;
    }
    if (hours >= 99.0f) {
        snprintf(buf, bufLen, ">99h");
        return;
    }
    int totalMin = (int)(hours * 60.0f + 0.5f);
    int h = totalMin / 60;
    int m = totalMin % 60;
    if (h == 0) snprintf(buf, bufLen, "%dm", m);
    else        snprintf(buf, bufLen, "%dh %dm", h, m);
}
