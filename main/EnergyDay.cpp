// EnergyDay.cpp
#include "EnergyDay.h"

namespace {

const double ROUNDING_KWH = 0.005;

bool wentBackwards(const EnergyCounters& now, const double (&before)[ENERGY_COUNT]) {
    for (int i = 0; i < ENERGY_COUNT; i++) {
        if (now.kwh[i] < before[i] - ROUNDING_KWH) return true;   // reset or another device
    }
    return false;
}

// True when the previous reading was taken just before midnight, so it marks the day's start
bool canCarryOverMidnight(const EnergyDayState& s, const EnergyCounters& now, uint32_t day,
                          int64_t nowSecond, uint32_t sourceId) {
    return s.haveLast && s.lastSourceId == sourceId && s.lastDay != day
        && nowSecond - s.lastReadSecond <= ENERGY_CARRY_SECONDS
        && !wentBackwards(now, s.last.kwh);
}

}  // namespace

bool energyDayUpdate(EnergyDayState& state, const EnergyCounters& now, uint32_t day,
                     uint16_t minuteOfDay, int64_t nowSecond, uint32_t sourceId,
                     double (&today)[ENERGY_COUNT]) {
    EnergyBaseline& base = state.baseline;
    bool newBaseline = !state.haveBaseline || base.day != day || base.sourceId != sourceId
                    || wentBackwards(now, base.start);
    if (newBaseline) {
        bool carry = canCarryOverMidnight(state, now, day, nowSecond, sourceId);
        const EnergyCounters& from = carry ? state.last : now;
        for (int i = 0; i < ENERGY_COUNT; i++) base.start[i] = from.kwh[i];
        base.day = day;
        base.sourceId = sourceId;
        base.sinceMinute = carry ? 0 : minuteOfDay;
        state.haveBaseline = true;
    }
    for (int i = 0; i < ENERGY_COUNT; i++) {
        double used = now.kwh[i] - base.start[i];
        today[i] = used > 0.0 ? used : 0.0;
    }
    state.haveLast = true;
    state.last = now;
    state.lastDay = day;
    state.lastSourceId = sourceId;
    state.lastReadSecond = nowSecond;
    return newBaseline;
}
