// OtaOnline.h - look for a newer firmware on a web address, and download it into the update slot.
// It only ever runs when someone asks (a button on the screen or the web page). A downloaded
// file then goes through exactly the same steps as an uploaded one: Install on the screen,
// a trial start, Keep on the screen (see OtaUpdate.h).
#pragma once

#include <stdint.h>

enum OnlineState : uint8_t {
    ONLINE_IDLE,          // nothing asked yet
    ONLINE_CHECKING,
    ONLINE_UP_TO_DATE,
    ONLINE_AVAILABLE,     // a different or newer version is published
    ONLINE_DOWNLOADING,
    ONLINE_FAILED
};

struct OnlineInfo {
    uint32_t    serial;         // goes up with every change, so a screen can tell a new result from an old one
    OnlineState state;
    char        latest[56];     // "1.4.0 (build id)" once a check has worked
    char        message[160];   // what happened, in words; may be empty
};

// Call once at start-up
void otaOnlineInit();

void otaOnlineGetInfo(OnlineInfo& out);          // thread-safe copy

// Both start a short-lived task and return at once (safe in the LVGL task). They return
// nullptr when started, otherwise the reason it could not be.
const char* otaOnlineStartCheck();
const char* otaOnlineStartDownload();            // only after a check found something
