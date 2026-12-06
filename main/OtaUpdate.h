// OtaUpdate.h - over-the-air firmware updates into the spare app slot.
// Nothing is installed until someone taps Install on the screen. The new version then
// runs on trial: unless Keep is tapped in time, the previous version comes back.
#pragma once

#include <stddef.h>
#include <stdint.h>

// Where an update stands. The file arrives either from the web page's upload (WebConfig) or from
// a web address (OtaOnline); both use the otaUpload...() calls below and the same questions.
enum OtaState : uint8_t {
    OTA_IDLE,
    OTA_RECEIVING,       // a file is arriving
    OTA_ASK_INSTALL,     // file checked; waiting for Install on the screen
    OTA_INSTALLING,      // about to restart into it
    OTA_TRIAL,           // new version running; waiting for Keep on the screen
    OTA_ROLLING_BACK     // about to restart into the previous version
};

struct OtaInfo {
    OtaState state;
    bool     healthy;          // screen and web server started, so Keep is allowed
    bool     rolledBack;       // the last update installed was not kept
    uint8_t  percent;          // while receiving
    uint16_t secondsLeft;      // to answer, in OTA_ASK_INSTALL and OTA_TRIAL
    char     version[48];      // running now: "1.1.0 (build id)"
    char     newVersion[48];   // the uploaded file, once its start has been checked
    char     message[64];      // outcome of the last action, may be empty
};

// Enough of a file to identify it; otaUploadStart() needs at least this much
const size_t OTA_HEADER_BYTES = 24 + 8 + 256;

// First thing after NVS in app_main: if this start is a trial, its time limit begins here
void otaBegin();

// The screen and the web server are up
void otaSetHealthy();

void otaGetInfo(OtaInfo& out);         // thread-safe copy

// The answer to the question on the screen. Ignored unless 'asked' is still the state.
// Never blocks on flash, so the LVGL task may call it.
void otaAnswer(OtaState asked, bool yes);

// ---- Receiving a file (one task only: the web server) ---------------------
// Each returns nullptr on success, otherwise the reason; the upload is then over.
const char* otaUploadStart(const uint8_t* data, size_t length, size_t totalBytes);
const char* otaUploadWrite(const uint8_t* data, size_t length);
const char* otaUploadFinish();          // checks the whole file, then asks on screen
void otaUploadAbort(const char* reason);
