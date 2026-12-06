// UpdateManifest.h - what a published update looks like, and how it is checked.
// Pure logic with no ESP-IDF calls (it only needs cJSON), so tools/tests can run it on a PC.
#pragma once

#include <stddef.h>
#include <stdint.h>

// manifest.json, published next to the firmware file:
//   {"project":"inverter_display","version":"1.4.0","build":"d370fabd",
//    "file":"inverter_display-1.4.0-d370fabd.bin","size":1505152,"sha256":"<64 hex digits>"}
struct UpdateManifest {
    char     project[32];
    char     version[32];
    char     build[17];        // 4 to 16 hex digits
    char     file[96];         // a plain file name, found in the same folder as the manifest
    uint32_t size;             // bytes
    char     sha256[65];       // 64 lower-case hex digits
};

const size_t   UPDATE_URL_MAX = 128;                          // including the terminator
const uint32_t UPDATE_MAX_BYTES = 4u * 1024 * 1024;           // one app slot

// "https://host/path": https only, no spaces, no user name or password in it
bool updateUrlIsValid(const char* url);

// Returns nullptr and fills 'out', or the reason the text is not a usable manifest.
// Nothing is trusted: names, sizes and hashes are all checked here.
const char* manifestParse(const char* json, size_t length, UpdateManifest& out);

enum UpdateRelation : uint8_t {
    UPDATE_AVAILABLE,          // the published version is newer, or the same number but another build
    UPDATE_SAME_BUILD,         // already running it
    UPDATE_RUNNING_NEWER       // the running version number is higher than the published one
};
UpdateRelation updateCompare(const char* runningVersion, const char* runningBuild, const UpdateManifest& m);

// The firmware file's address: the manifest's folder plus its file name. False if it does not fit.
bool updateFileUrl(const char* manifestUrl, const UpdateManifest& m, char* out, size_t outSize);
