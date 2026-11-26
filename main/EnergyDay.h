// EnergyDay.h - turns the inverter's all-time counters into today's totals (no I/O)
#pragma once

#include <stdint.h>
#include "Inverter.h"

// The counter values that count as "zero" for one day. This is what gets saved.
struct EnergyBaseline {
    uint32_t day;            // yyyymmdd, local time
    uint16_t sinceMinute;    // minute of that day the baseline stands for; 0 = midnight
    uint32_t sourceId;       // which inverter the counters came from
    double   start[ENERGY_COUNT];
};

struct EnergyDayState {
    EnergyBaseline baseline;
    bool           haveBaseline;
    // the previous reading, kept in memory only, to carry across midnight
    bool           haveLast;
    EnergyCounters last;
    uint32_t       lastDay;
    uint32_t       lastSourceId;
    int64_t        lastReadSecond;
};

// A reading this long after the previous one cannot stand in for the value at midnight
const int64_t ENERGY_CARRY_SECONDS = 300;

// Feeds one reading and fills today[]. Returns true when the baseline changed and
// should be saved. 'nowSecond' is any steadily increasing count of seconds.
bool energyDayUpdate(EnergyDayState& state, const EnergyCounters& now, uint32_t day,
                     uint16_t minuteOfDay, int64_t nowSecond, uint32_t sourceId,
                     double (&today)[ENERGY_COUNT]);
