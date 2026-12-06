// Clock.h - local time from the internet (SNTP) in the chosen time zone
#pragma once

#include <stdint.h>
#include "Settings.h"

// Call once, after netBegin(). Time arrives later, when the internet is reachable.
void clockStart(const Settings& s);

// Asks for the time again right now. After a lossy start the automatic retries back off for minutes.
// Safe from any task; does nothing if time sync was never started.
void clockRequestSync();

// Local date as yyyymmdd and minute of the day. False until the time is known.
bool clockNow(uint32_t& day, uint16_t& minuteOfDay);
