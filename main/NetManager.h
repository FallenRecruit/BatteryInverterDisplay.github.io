// NetManager.h - WiFi station mode with fallback to a setup access point
#pragma once

#include <stdint.h>
#include "Settings.h"

#define NET_AP_SSID     "InverterDisplay-Setup"
#define NET_AP_PASSWORD "inverter123"
#define NET_AP_IP_TEXT  "192.168.4.1"

enum NetMode : uint8_t {
    NET_CONNECTING,   // first station connection attempt
    NET_STA,          // joined the saved network (may drop later, see 'connected')
    NET_AP,           // setup access point
    NET_OFF           // no network saved and the setup network is turned off: WiFi is idle
};

struct NetInfo {
    NetMode mode;
    bool    connected;   // station link is up
    char    ssid[33];    // saved network, or the setup AP name in NET_AP
    char    ip[16];      // "--" when there is no address
};

struct NetNetwork {
    char   ssid[33];
    int8_t rssi;
    bool   open;
};

enum NetScanState : uint8_t { NET_SCAN_RUNNING, NET_SCAN_DONE, NET_SCAN_FAILED };

const int NET_SCAN_MAX = 20;

// Call once, after nvs_flash_init(). Returns at once; connecting happens in its own task.
void netBegin(const Settings& s);

void netGetInfo(NetInfo& out);        // thread-safe copy, usable from any task

// Non-blocking. Call repeatedly while it returns NET_SCAN_RUNNING; it starts a scan
// when none is running. On NET_SCAN_DONE 'out' (NET_SCAN_MAX entries) holds 'count' results.
NetScanState netScan(NetNetwork* out, int& count);
