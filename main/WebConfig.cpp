// WebConfig.cpp
// Settings are read and changed through settingsGetCopy()/settingsCommit(), because the
// touch screen can save too. Changes take effect after the reboot that follows a save.
#include "WebConfig.h"
#include "ModbusClient.h"
#include "NetManager.h"
#include "OtaOnline.h"
#include "OtaUpdate.h"
#include "UpdateManifest.h"
#include "Passcode.h"
#include "PollTask.h"
#include "Settings.h"

#include <memory>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "lwip/sockets.h"

extern const char WEB_PAGE_START[] asm("_binary_web_page_html_start");

namespace {

const char*    TAG_WEB = "web";
const size_t   MAX_BODY_BYTES = 2048;
const size_t   MAX_DISCARD_BYTES = 16 * 1024;
const uint64_t REBOOT_DELAY_US = 1500 * 1000;      // lets the response reach the browser

// Takes ownership of doc
esp_err_t sendJson(httpd_req_t* req, const char* status, cJSON* doc) {
    char* text = doc ? cJSON_PrintUnformatted(doc) : nullptr;
    cJSON_Delete(doc);
    if (!text) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t result = httpd_resp_sendstr(req, text);
    cJSON_free(text);
    return result;
}

esp_err_t sendError(httpd_req_t* req, const char* status, const char* message) {
    cJSON* doc = cJSON_CreateObject();
    cJSON_AddStringToObject(doc, "error", message);
    return sendJson(req, status, doc);
}

// Two decimals, so a float such as 10.1f does not print as 10.1000003814697
void addNumber(cJSON* doc, const char* key, float value) {
    cJSON_AddNumberToObject(doc, key, round((double)value * 100.0) / 100.0);
}

// ---- GET handlers --------------------------------------------------------

esp_err_t handleRoot(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, WEB_PAGE_START, HTTPD_RESP_USE_STRLEN);
}

esp_err_t handleGetSettings(httpd_req_t* req) {
    Settings s;
    settingsGetCopy(s);
    cJSON* doc = cJSON_CreateObject();
    cJSON_AddStringToObject(doc, "wifiSsid", s.wifiSsid);
    cJSON_AddStringToObject(doc, "wifiPass", "");              // never sent back
    cJSON_AddBoolToObject(doc, "wifiPassSet", s.wifiPass[0] != '\0');
    cJSON_AddNumberToObject(doc, "inverterType", s.inverterType);
    cJSON_AddStringToObject(doc, "inverterIp", s.inverterIp);
    cJSON_AddNumberToObject(doc, "inverterPort", s.inverterPort);
    cJSON_AddNumberToObject(doc, "modbusUnitId", s.modbusUnitId);
    cJSON_AddNumberToObject(doc, "goodweGrid", s.goodweGrid);
    cJSON_AddNumberToObject(doc, "deyePhase", s.deyePhase);
    cJSON_AddNumberToObject(doc, "deyeGrid", s.deyeGrid);
    cJSON_AddNumberToObject(doc, "modbusLink", s.modbusLink);
    cJSON_AddNumberToObject(doc, "rtuBaud", s.rtuBaud);
    cJSON_AddNumberToObject(doc, "rtuParity", s.rtuParity);
    cJSON_AddNumberToObject(doc, "apEnabled", s.apEnabled);
    cJSON_AddStringToObject(doc, "updateUrl", s.updateUrl);
    cJSON_AddNumberToObject(doc, "pollSeconds", s.pollSeconds);
    addNumber(doc, "batteryCapacityKwh", s.batteryCapacityKwh);
    addNumber(doc, "minSocPct", s.minSocPct);
    addNumber(doc, "maxSocPct", s.maxSocPct);
    cJSON_AddStringToObject(doc, "deviceName", s.deviceName);
    cJSON_AddNumberToObject(doc, "timeZone", s.timeZone);
    cJSON* zones = cJSON_AddArrayToObject(doc, "timeZones");    // names, for the page's list
    for (uint8_t i = 0; i < settingsTimeZoneCount(); i++) {
        cJSON_AddItemToArray(zones, cJSON_CreateString(settingsTimeZoneName(i)));
    }
    return sendJson(req, "200 OK", doc);
}

esp_err_t handleStatus(httpd_req_t* req) {
    InverterData d;
    pollTaskGetData(d);
    NetInfo net;
    netGetInfo(net);

    cJSON* doc = cJSON_CreateObject();
    cJSON_AddBoolToObject(doc, "valid", d.valid);
    cJSON_AddStringToObject(doc, "status", d.status);
    addNumber(doc, "gridKw", d.gridKw);
    cJSON_AddStringToObject(doc, "gridMode", gridModeText(d.gridMode));
    addNumber(doc, "solarKw", d.solarKw);
    addNumber(doc, "batteryKw", d.batteryKw);
    addNumber(doc, "loadKw", d.loadKw);
    addNumber(doc, "socPct", d.socPct);
    addNumber(doc, "hoursToFullOrEmpty", d.hoursToFullOrEmpty);
    cJSON_AddNumberToObject(doc, "ageMs", d.valid ? (double)(inverterMillis() - d.lastOkMillis) : -1.0);
    cJSON_AddBoolToObject(doc, "apMode", net.mode == NET_AP);
    cJSON_AddBoolToObject(doc, "wifiConnected", net.connected);
    cJSON_AddStringToObject(doc, "ssid", net.ssid);
    cJSON_AddStringToObject(doc, "ip", net.ip);
    return sendJson(req, "200 OK", doc);
}

// Returns {"scanning":true} until results are ready; the page asks again
esp_err_t handleScan(httpd_req_t* req) {
    static NetNetwork networks[NET_SCAN_MAX];          // only the server task runs this
    int count = 0;
    NetScanState state = netScan(networks, count);
    if (state == NET_SCAN_FAILED) {
        return sendError(req, "500 Internal Server Error", "Could not scan for WiFi networks");
    }
    cJSON* doc = cJSON_CreateObject();
    cJSON_AddBoolToObject(doc, "scanning", state == NET_SCAN_RUNNING);
    if (state == NET_SCAN_DONE) {
        cJSON* list = cJSON_AddArrayToObject(doc, "networks");
        for (int i = 0; i < count; i++) {
            cJSON* n = cJSON_CreateObject();
            cJSON_AddStringToObject(n, "ssid", networks[i].ssid);
            cJSON_AddNumberToObject(n, "rssi", networks[i].rssi);
            cJSON_AddBoolToObject(n, "open", networks[i].open);
            cJSON_AddItemToArray(list, n);
        }
    }
    return sendJson(req, "200 OK", doc);
}

// ---- GET /api/modbus?fc=3&addr=588&count=1 -------------------------------
// Raw register reads for checking register maps. The target is always the saved
// inverter address, so a request cannot point the display at another host.

bool queryNumber(const char* query, const char* key, long lo, long hi, long& out) {
    char text[8];
    if (httpd_query_key_value(query, key, text, sizeof(text)) != ESP_OK) return false;
    char* end = nullptr;
    long value = strtol(text, &end, 10);
    if (end == text || *end != '\0' || value < lo || value > hi) return false;
    out = value;
    return true;
}

void addRegisters(cJSON* doc, const uint16_t* registers, long count) {
    cJSON* values = cJSON_AddArrayToObject(doc, "registers");
    cJSON* hex = cJSON_AddArrayToObject(doc, "hex");
    for (long i = 0; i < count; i++) {
        char text[8];
        snprintf(text, sizeof(text), "%04X", registers[i]);
        cJSON_AddItemToArray(values, cJSON_CreateNumber(registers[i]));
        cJSON_AddItemToArray(hex, cJSON_CreateString(text));
    }
}

esp_err_t handleModbus(httpd_req_t* req) {
    char query[96];
    long function, address, count;
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK
        || !queryNumber(query, "fc", 3, 4, function)
        || !queryNumber(query, "addr", 0, 65535, address)
        || !queryNumber(query, "count", 1, MODBUS_MAX_REGISTERS, count)
        || address + count > 65536) {
        return sendError(req, "400 Bad Request", "Use fc=3 or 4, addr=0-65535, count=1-125");
    }
    Settings s;
    settingsGetCopy(s);

    static uint16_t registers[MODBUS_MAX_REGISTERS];   // only the server task runs this
    std::unique_ptr<ModbusClient> client(modbusCreateClient(s));
    ModbusStatus status = client->read((uint8_t)function, (uint16_t)address, (uint16_t)count, registers);

    cJSON* doc = cJSON_CreateObject();
    cJSON_AddBoolToObject(doc, "ok", status == MODBUS_OK);
    if (s.modbusLink == MODBUS_LINK_RS485) {
        cJSON_AddStringToObject(doc, "link", "rs485");
        cJSON_AddNumberToObject(doc, "baud", settingsRtuBaud(s.rtuBaud));
    } else {
        cJSON_AddStringToObject(doc, "link", "tcp");
        cJSON_AddStringToObject(doc, "host", s.inverterIp);
        cJSON_AddNumberToObject(doc, "port", s.inverterPort);
    }
    cJSON_AddNumberToObject(doc, "unit", s.modbusUnitId);
    cJSON_AddNumberToObject(doc, "fc", function);
    cJSON_AddNumberToObject(doc, "addr", address);
    cJSON_AddNumberToObject(doc, "count", count);
    if (status == MODBUS_OK) {
        addRegisters(doc, registers, count);
        return sendJson(req, "200 OK", doc);
    }
    char text[32];
    modbusStatusText(status, client->exceptionCode(), text, sizeof(text));
    cJSON_AddStringToObject(doc, "error", text);
    return sendJson(req, "502 Bad Gateway", doc);
}

// ---- POST /api/settings --------------------------------------------------
// Each reader leaves the field unchanged when the key is absent, and returns
// false when a value is present but invalid.

const cJSON* field(const cJSON* in, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(in, key);
    return cJSON_IsNull(item) ? nullptr : item;
}

bool readText(const cJSON* in, const char* key, char* dst, size_t dstSize) {
    const cJSON* item = field(in, key);
    if (!item) return true;
    if (!cJSON_IsString(item) || strlen(item->valuestring) >= dstSize) return false;
    strlcpy(dst, item->valuestring, dstSize);
    return true;
}

template <typename T>
bool readInt(const cJSON* in, const char* key, long lo, long hi, T& dst) {
    const cJSON* item = field(in, key);
    if (!item) return true;
    if (!cJSON_IsNumber(item)) return false;
    double n = item->valuedouble;
    if (!(n >= lo && n <= hi) || n != floor(n)) return false;
    dst = (T)n;
    return true;
}

bool readFloat(const cJSON* in, const char* key, float lo, float hi, float& dst) {
    const cJSON* item = field(in, key);
    if (!item) return true;
    if (!cJSON_IsNumber(item)) return false;
    float n = (float)item->valuedouble;
    if (!(n >= lo && n <= hi)) return false;
    dst = n;
    return true;
}

const char* applyWifi(const cJSON* in, Settings& s) {
    char ssid[sizeof(s.wifiSsid)];
    char pass[sizeof(s.wifiPass)] = "";
    strlcpy(ssid, s.wifiSsid, sizeof(ssid));
    if (!readText(in, "wifiSsid", ssid, sizeof(ssid))) return "WiFi name is too long";
    if (!readText(in, "wifiPass", pass, sizeof(pass))) return "WiFi password is too long";
    if (!readInt(in, "apEnabled", 0, 1, s.apEnabled)) return "Setup network must be on or off";
    return settingsApplyWifi(s, ssid, pass);
}

const char* applyInverter(const cJSON* in, Settings& s) {
    uint8_t oldType = s.inverterType;
    if (!readInt(in, "inverterType", INV_SIGENERGY, INV_SIM, s.inverterType)) return "Unknown inverter type";
    if (s.inverterType != oldType) s.modbusUnitId = settingsDefaultUnitId(s.inverterType);

    if (!readText(in, "inverterIp", s.inverterIp, sizeof(s.inverterIp))) return "Inverter IP is too long";
    in_addr parsed;
    if (inet_pton(AF_INET, s.inverterIp, &parsed) != 1) return "Inverter IP is not a valid address";

    if (!readInt(in, "inverterPort", 1, 65535, s.inverterPort)) return "Port must be 1 to 65535";
    if (!readInt(in, "modbusUnitId", 1, 247, s.modbusUnitId)) return "Unit ID must be 1 to 247";
    if (!readInt(in, "pollSeconds", 1, 60, s.pollSeconds)) return "Poll interval must be 1 to 60 seconds";
    if (!readInt(in, "goodweGrid", GOODWE_GRID_METER, GOODWE_GRID_INVERTER, s.goodweGrid))
        return "Unknown GoodWe grid totals choice";
    if (!readInt(in, "deyePhase", DEYE_THREE_PHASE, DEYE_SINGLE_PHASE, s.deyePhase))
        return "Unknown Deye type";
    if (!readInt(in, "deyeGrid", DEYE_GRID_POWER, DEYE_GRID_CT, s.deyeGrid))
        return "Unknown Deye grid reading";
    if (!readInt(in, "modbusLink", MODBUS_LINK_TCP, MODBUS_LINK_RS485, s.modbusLink))
        return "Unknown connection type";
    if (!readInt(in, "rtuBaud", 0, settingsRtuBaudCount() - 1, s.rtuBaud))
        return "Unknown RS485 speed";
    if (!readInt(in, "rtuParity", RTU_PARITY_NONE, RTU_PARITY_ODD, s.rtuParity))
        return "Unknown RS485 parity";
    return nullptr;
}

const char* applyBatteryAndDevice(const cJSON* in, Settings& s) {
    if (!readFloat(in, "batteryCapacityKwh", 0.5f, 500.0f, s.batteryCapacityKwh))
        return "Capacity must be 0.5 to 500 kWh";
    if (!readFloat(in, "minSocPct", 0.0f, 90.0f, s.minSocPct)) return "Minimum charge must be 0 to 90 %";
    if (!readFloat(in, "maxSocPct", 0.0f, 100.0f, s.maxSocPct)) return "Maximum charge must be 0 to 100 %";
    if (!(s.maxSocPct > s.minSocPct)) return "Maximum charge must be above minimum charge";
    if (!readText(in, "deviceName", s.deviceName, sizeof(s.deviceName))) return "Device name is too long";
    if (!readInt(in, "timeZone", 0, settingsTimeZoneCount() - 1, s.timeZone)) return "Unknown time zone";
    if (!readText(in, "updateUrl", s.updateUrl, sizeof(s.updateUrl))) return "Update address is too long";
    if (s.updateUrl[0] != '\0' && !updateUrlIsValid(s.updateUrl)) return "Update address must start with https://";
    return nullptr;
}

void scheduleReboot() {
    static esp_timer_handle_t timer = nullptr;
    if (timer) return;                                  // already scheduled
    esp_timer_create_args_t args = {};
    args.callback = [](void*) { esp_restart(); };
    args.name = "reboot";
    ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
    ESP_ERROR_CHECK(esp_timer_start_once(timer, REBOOT_DELAY_US));
}

// Validates everything before changing anything
esp_err_t applyAndSave(httpd_req_t* req, const cJSON* in) {
    Settings next;
    settingsGetCopy(next);
    const char* error = applyWifi(in, next);
    if (!error) error = applyInverter(in, next);
    if (!error) error = applyBatteryAndDevice(in, next);
    if (error) return sendError(req, "400 Bad Request", error);

    if (!settingsCommit(next)) {
        return sendError(req, "500 Internal Server Error", "Could not write settings");
    }
    ESP_LOGI(TAG_WEB, "Settings saved, rebooting");
    cJSON* reply = cJSON_CreateObject();
    cJSON_AddBoolToObject(reply, "ok", true);
    cJSON_AddBoolToObject(reply, "rebooting", true);
    esp_err_t result = sendJson(req, "200 OK", reply);
    scheduleReboot();
    return result;
}

bool hasContentType(httpd_req_t* req, const char* wanted) {
    char type[48] = "";
    esp_err_t err = httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof(type));
    if (err != ESP_OK && err != ESP_ERR_HTTPD_RESULT_TRUNC) return false;
    return strncmp(type, wanted, strlen(wanted)) == 0;
}

// Reads and drops an unwanted body, so the error reply is not lost when the socket closes
void discardBody(httpd_req_t* req) {
    char chunk[128];
    size_t left = req->content_len < MAX_DISCARD_BYTES ? req->content_len : MAX_DISCARD_BYTES;
    while (left > 0) {
        int n = httpd_req_recv(req, chunk, left < sizeof(chunk) ? left : sizeof(chunk));
        if (n <= 0) break;
        left -= (size_t)n;
    }
    memset(chunk, 0, sizeof(chunk));
}

// ESP_FAIL closes the connection after the reply
esp_err_t rejectBody(httpd_req_t* req, const char* status, const char* message) {
    discardBody(req);
    sendError(req, status, message);
    return ESP_FAIL;
}

bool readBody(httpd_req_t* req, char* body, size_t length) {
    size_t received = 0;
    while (received < length) {
        int n = httpd_req_recv(req, body + received, length - received);
        if (n <= 0) return false;                       // includes the receive timeout
        received += (size_t)n;
    }
    return true;
}

esp_err_t handlePostSettings(httpd_req_t* req) {
    // Other websites cannot send this content type here without a CORS preflight
    if (!hasContentType(req, "application/json")) {
        return rejectBody(req, "415 Unsupported Media Type", "Content-Type must be application/json");
    }
    OtaInfo update;
    otaGetInfo(update);
    if (update.state != OTA_IDLE) {                     // saving restarts the display
        return rejectBody(req, "409 Conflict", "Finish the firmware update on the display first");
    }
    if (req->content_len == 0 || req->content_len > MAX_BODY_BYTES) {
        return rejectBody(req, "400 Bad Request", "Missing or oversized request body");
    }
    static char body[MAX_BODY_BYTES];                   // only the server task runs this
    if (!readBody(req, body, req->content_len)) return ESP_FAIL;

    cJSON* in = cJSON_ParseWithLength(body, req->content_len);
    esp_err_t result = cJSON_IsObject(in) ? applyAndSave(req, in)
                                          : sendError(req, "400 Bad Request", "Invalid JSON");
    cJSON_Delete(in);
    memset(body, 0, sizeof(body));                      // may have held a password
    return result;
}

// In setup mode every unknown URL redirects to the page (captive portal)
esp_err_t handleNotFound(httpd_req_t* req, httpd_err_code_t) {
    NetInfo net;
    netGetInfo(net);
    if (net.mode != NET_AP) return sendError(req, "404 Not Found", "Not found");
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://" NET_AP_IP_TEXT "/");
    // iOS needs some content to detect a captive portal
    return httpd_resp_sendstr(req, "Redirecting to the setup page");
}

// ---- Firmware update -----------------------------------------------------

const size_t   OTA_CHUNK_BYTES = 4096;
const size_t   OTA_MAX_BODY_BYTES = 4 * 1024 * 1024;
const int      OTA_MAX_TIMEOUTS = 6;                      // in a row, about 30 s
const int64_t  OTA_MAX_UPLOAD_US = 180LL * 1000 * 1000;   // the server does nothing else meanwhile

const char* onlineStateName(OnlineState state) {
    switch (state) {
        case ONLINE_CHECKING:    return "checking";
        case ONLINE_UP_TO_DATE:  return "upToDate";
        case ONLINE_AVAILABLE:   return "available";
        case ONLINE_DOWNLOADING: return "downloading";
        case ONLINE_FAILED:      return "failed";
        default:                 return "idle";
    }
}

const char* otaStateName(OtaState state) {
    switch (state) {
        case OTA_RECEIVING:    return "receiving";
        case OTA_ASK_INSTALL:  return "ask";
        case OTA_INSTALLING:   return "installing";
        case OTA_TRIAL:        return "trial";
        case OTA_ROLLING_BACK: return "rollingBack";
        default:               return "idle";
    }
}

esp_err_t handleGetOta(httpd_req_t* req) {
    OtaInfo info;
    otaGetInfo(info);
    cJSON* doc = cJSON_CreateObject();
    cJSON_AddStringToObject(doc, "state", otaStateName(info.state));
    cJSON_AddStringToObject(doc, "version", info.version);
    cJSON_AddStringToObject(doc, "newVersion", info.newVersion);
    cJSON_AddStringToObject(doc, "message", info.message);
    cJSON_AddBoolToObject(doc, "rolledBack", info.rolledBack);
    cJSON_AddNumberToObject(doc, "percent", info.percent);
    cJSON_AddNumberToObject(doc, "secondsLeft", info.secondsLeft);
    OnlineInfo online;
    otaOnlineGetInfo(online);
    cJSON* found = cJSON_AddObjectToObject(doc, "online");          // "Check for updates" and the download
    cJSON_AddStringToObject(found, "state", onlineStateName(online.state));
    cJSON_AddStringToObject(found, "latest", online.latest);
    cJSON_AddStringToObject(found, "message", online.message);
    return sendJson(req, "200 OK", doc);
}

// POST {"action":"check"} or {"action":"download"}. Both only start the work; the page asks GET /api/ota.
esp_err_t handlePostOtaOnline(httpd_req_t* req) {
    if (!hasContentType(req, "application/json")) {
        return rejectBody(req, "415 Unsupported Media Type", "Content-Type must be application/json");
    }
    if (req->content_len == 0 || req->content_len > 128) {
        return rejectBody(req, "400 Bad Request", "Missing or oversized request body");
    }
    static char body[128];                                          // only the server task runs this
    if (!readBody(req, body, req->content_len)) return ESP_FAIL;
    cJSON* in = cJSON_ParseWithLength(body, req->content_len);
    const cJSON* action = cJSON_GetObjectItemCaseSensitive(in, "action");
    bool check = cJSON_IsString(action) && strcmp(action->valuestring, "check") == 0;
    bool download = cJSON_IsString(action) && strcmp(action->valuestring, "download") == 0;
    cJSON_Delete(in);
    if (!check && !download) return sendError(req, "400 Bad Request", "Action must be check or download");
    const char* refused = check ? otaOnlineStartCheck() : otaOnlineStartDownload();
    if (refused) return sendError(req, "409 Conflict", refused);
    cJSON* reply = cJSON_CreateObject();
    cJSON_AddBoolToObject(reply, "ok", true);
    return sendJson(req, "200 OK", reply);
}

// Receives some of the body, at least 'wanted' bytes of it. Returns the count, or 0 on failure.
size_t receiveChunk(httpd_req_t* req, char* buf, size_t wanted, size_t room, int64_t deadlineUs) {
    size_t got = 0;
    int timeouts = 0;
    while (got < wanted) {
        if (esp_timer_get_time() > deadlineUs) return 0;
        int n = httpd_req_recv(req, buf + got, room - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < OTA_MAX_TIMEOUTS) continue;
        if (n <= 0) return 0;
        timeouts = 0;
        got += (size_t)n;
    }
    return got;
}

// Refuses an upload. The rest of the file is read first, or the browser may never see why.
esp_err_t rejectUpload(httpd_req_t* req, char* buf, size_t unread, const char* message) {
    int64_t deadline = esp_timer_get_time() + OTA_MAX_UPLOAD_US;
    // beyond twice the slot size it is not worth reading; the connection just closes
    while (unread > 0 && unread <= 2 * OTA_MAX_BODY_BYTES) {
        size_t room = unread < OTA_CHUNK_BYTES ? unread : OTA_CHUNK_BYTES;
        size_t n = receiveChunk(req, buf, 1, room, deadline);
        if (n == 0) break;
        unread -= n;
    }
    sendError(req, "400 Bad Request", message);
    return ESP_FAIL;
}

// The body is the .bin file itself
esp_err_t handlePostOta(httpd_req_t* req) {
    // Like the settings: another website cannot send this type without a CORS preflight
    if (!hasContentType(req, "application/octet-stream")) {
        return rejectBody(req, "415 Unsupported Media Type", "Content-Type must be application/octet-stream");
    }
    static char buf[OTA_CHUNK_BYTES];                    // only the server task runs this
    size_t total = req->content_len;
    if (total < OTA_HEADER_BYTES || total > OTA_MAX_BODY_BYTES) {
        return rejectUpload(req, buf, total, "File is too small or too large");
    }
    int64_t deadline = esp_timer_get_time() + OTA_MAX_UPLOAD_US;
    size_t room = total < sizeof(buf) ? total : sizeof(buf);
    size_t n = receiveChunk(req, buf, OTA_HEADER_BYTES, room, deadline);
    if (n == 0) return ESP_FAIL;
    size_t left = total - n;
    const char* error = otaUploadStart((const uint8_t*)buf, n, total);
    if (error) return rejectUpload(req, buf, left, error);

    while (left > 0) {
        room = left < sizeof(buf) ? left : sizeof(buf);
        n = receiveChunk(req, buf, 1, room, deadline);
        if (n == 0) {
            otaUploadAbort("The upload stopped before the end");
            return ESP_FAIL;
        }
        left -= n;
        error = otaUploadWrite((const uint8_t*)buf, n);
        if (error) return rejectUpload(req, buf, left, error);
    }
    error = otaUploadFinish();
    if (error) return sendError(req, "400 Bad Request", error);

    cJSON* reply = cJSON_CreateObject();
    cJSON_AddBoolToObject(reply, "ok", true);
    return sendJson(req, "200 OK", reply);
}

// ---- Passcode ------------------------------------------------------------

// The page sends the X-Passcode header. ?code= works for addresses typed into a browser.
bool findPasscode(httpd_req_t* req, char* code, size_t size) {
    esp_err_t err = httpd_req_get_hdr_value_str(req, "X-Passcode", code, size);
    if (err == ESP_OK || err == ESP_ERR_HTTPD_RESULT_TRUNC) return true;   // too long = wrong
    char query[96];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) return false;
    err = httpd_query_key_value(query, "code", code, size);
    return err == ESP_OK || err == ESP_ERR_HTTPD_RESULT_TRUNC;
}

// Returns true when allowed; otherwise the refusal has been sent
bool checkPasscode(httpd_req_t* req) {
    static PasscodeGate gate;                          // only the server task runs this
    char code[16] = "";
    char message[64];
    const char* status = "401 Unauthorized";
    if (!findPasscode(req, code, sizeof(code))) {
        snprintf(message, sizeof(message), "Passcode required");      // not counted as a guess
    } else {
        uint32_t wait = 0;
        PasscodeResult result = gate.check(code, wait);
        if (result == PASSCODE_OK) return true;
        if (result == PASSCODE_LOCKED) {
            status = "429 Too Many Requests";
            snprintf(message, sizeof(message), "Too many wrong tries. Wait %u s", (unsigned)wait);
        } else {
            snprintf(message, sizeof(message), "Wrong passcode");
        }
    }
    discardBody(req);
    sendError(req, status, message);
    return false;
}

struct Route {
    const char* uri;
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t*);
    bool needsPasscode;
};

// Anything under /api must have needsPasscode set. "/" is only the page itself.
const Route ROUTES[] = {
    {"/",             HTTP_GET,  handleRoot,         false},
    {"/api/settings", HTTP_GET,  handleGetSettings,  true},
    {"/api/settings", HTTP_POST, handlePostSettings, true},
    {"/api/scan",     HTTP_GET,  handleScan,         true},
    {"/api/status",   HTTP_GET,  handleStatus,       true},
    {"/api/modbus",   HTTP_GET,  handleModbus,       true},
    {"/api/ota",      HTTP_GET,  handleGetOta,       true},
    {"/api/ota",      HTTP_POST, handlePostOta,      true},
    {"/api/ota/online", HTTP_POST, handlePostOtaOnline, true},
};

esp_err_t dispatch(httpd_req_t* req) {
    const Route* route = (const Route*)req->user_ctx;
    if (route->needsPasscode && !checkPasscode(req)) {
        return req->content_len > 0 ? ESP_FAIL : ESP_OK;    // ESP_FAIL closes the connection
    }
    return route->handler(req);
}

}  // namespace

bool webConfigStart() {
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.core_id = 0;                                 // keep core 1 for the screen
    config.stack_size = 8 * 1024;
    config.lru_purge_enable = true;                     // phones open many probe connections
    config.max_uri_handlers = sizeof(ROUTES) / sizeof(ROUTES[0]);

    httpd_handle_t server = nullptr;
    if (httpd_start(&server, &config) != ESP_OK) return false;
    for (const Route& r : ROUTES) {
        httpd_uri_t uri = {};
        uri.uri = r.uri;
        uri.method = r.method;
        uri.handler = dispatch;
        uri.user_ctx = (void*)&r;
        if (httpd_register_uri_handler(server, &uri) != ESP_OK) return false;
    }
    if (httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, handleNotFound) != ESP_OK) return false;
    ESP_LOGI(TAG_WEB, "Server started");
    return true;
}
