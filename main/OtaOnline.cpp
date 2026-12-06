// OtaOnline.cpp
// HTTPS with the certificate bundle built into ESP-IDF, so the server's certificate is always checked.
// That needs the right time, so nothing starts until the internet clock is known.
// Redirects are not followed: they could lead away from the address the user chose, or to plain http.
#include "OtaOnline.h"
#include "Clock.h"
#include "NetManager.h"
#include "OtaUpdate.h"
#include "Settings.h"
#include "UpdateManifest.h"

#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"

namespace {

const char*    TAG_ONLINE = "online";
const int      HTTP_TIMEOUT_MS = 15000;                    // connect + secure handshake: lost packets cost seconds here
const int      CONNECT_ATTEMPTS = 3;                       // a lost packet on a weak WiFi link should not end it
const int      MAX_READ_TIMEOUTS = 6;                      // in a row
const int      CLOCK_WAIT_STEPS = 24;                      // x 0.5 s, for the internet time after asking again
const size_t   MANIFEST_MAX_BYTES = 2048;
const size_t   CHUNK_BYTES = 4096;
const int64_t  DOWNLOAD_MAX_US = 300LL * 1000 * 1000;
const uint32_t WORKER_STACK = 12 * 1024;                   // the TLS handshake needs room

SemaphoreHandle_t s_mutex;
OnlineInfo        s_info;
UpdateManifest    s_manifest;                              // the one the last check found
char              s_manifestUrl[UPDATE_URL_MAX];
bool              s_haveManifest = false;

char    s_text[MANIFEST_MAX_BYTES + 1];                    // only the worker task uses these
uint8_t s_chunk[CHUNK_BYTES];

struct Lock {
    Lock()  { xSemaphoreTake(s_mutex, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(s_mutex); }
};

void setInfo(OnlineState state, const char* message) {
    Lock lock;
    s_info.state = state;
    s_info.serial++;
    snprintf(s_info.message, sizeof(s_info.message), "%s", message);
}

void fail(const char* message) {
    ESP_LOGW(TAG_ONLINE, "%s", message);
    setInfo(ONLINE_FAILED, message);
}

// "1.4.0" and the first 4 bytes of the build's checksum, as the display shows them elsewhere
void runningVersion(char* version, size_t versionSize, char* build, size_t buildSize) {
    const esp_app_desc_t* app = esp_app_get_description();
    snprintf(version, versionSize, "%s", app->version);
    snprintf(build, buildSize, "%02x%02x%02x%02x", app->app_elf_sha256[0], app->app_elf_sha256[1],
             app->app_elf_sha256[2], app->app_elf_sha256[3]);
}

// ---- One HTTPS request ---------------------------------------------------

struct Connection {
    esp_http_client_handle_t client = nullptr;
    void close() {
        if (!client) return;
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        client = nullptr;
    }
    ~Connection() { close(); }
};

// Opens 'url' and reads the headers. On success 'length' is the body size (0 if not stated).
// 'retryable' is set when the failure was in getting through, not an answer from the server.
bool openUrl(const char* url, Connection& c, int64_t& length, char* error, size_t errorSize, bool& retryable) {
    retryable = false;
    esp_http_client_config_t config = {};
    config.url = url;
    config.crt_bundle_attach = esp_crt_bundle_attach;      // checks the certificate against the built-in list
    config.timeout_ms = HTTP_TIMEOUT_MS;
    config.disable_auto_redirect = true;
    config.keep_alive_enable = false;
    config.buffer_size = 2048;
    config.user_agent = "InverterDisplay";
    c.client = esp_http_client_init(&config);
    if (!c.client) {
        snprintf(error, errorSize, "Out of memory");
        return false;
    }
    esp_err_t err = esp_http_client_open(c.client, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG_ONLINE, "open failed: %s", esp_err_to_name(err));
        snprintf(error, errorSize, "Could not connect securely. Check the address, WiFi and clock");
        retryable = true;
        return false;
    }
    length = esp_http_client_fetch_headers(c.client);
    int status = esp_http_client_get_status_code(c.client);
    if (length < 0) {
        snprintf(error, errorSize, "The server did not answer properly");
        retryable = true;
        return false;
    }
    if (status == 404)                    snprintf(error, errorSize, "Nothing is published at that address (404)");
    else if (status >= 300 && status < 400) snprintf(error, errorSize, "The address redirects (HTTP %d). Use the final address", status);
    else if (status != 200)               snprintf(error, errorSize, "The server answered HTTP %d", status);
    else                                  return true;
    return false;
}

// Tries a few times when the failure was in getting through (the display's WiFi link is not always good)
bool openWithRetries(const char* url, Connection& c, int64_t& length, char* error, size_t errorSize) {
    for (int attempt = 1; attempt <= CONNECT_ATTEMPTS; attempt++) {
        c.close();
        bool retryable = false;
        if (openUrl(url, c, length, error, errorSize, retryable)) return true;
        if (!retryable || attempt == CONNECT_ATTEMPTS) return false;
        ESP_LOGW(TAG_ONLINE, "Attempt %d of %d did not get through, trying again", attempt, CONNECT_ATTEMPTS);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    return false;
}

// Reads up to 'size' bytes (less at the end of the body). Returns the count, or -1 on failure.
int readSome(Connection& c, uint8_t* buffer, size_t size) {
    int timeouts = 0;
    for (;;) {
        int n = esp_http_client_read(c.client, (char*)buffer, (int)size);
        if (n == -ESP_ERR_HTTP_EAGAIN && ++timeouts < MAX_READ_TIMEOUTS) continue;
        return n < 0 ? -1 : n;
    }
}

// ---- Preconditions -------------------------------------------------------

// After a lossy start the clock can stay unset for minutes. Ask again now and give it a few seconds.
bool waitForClock() {
    uint32_t day;
    uint16_t minute;
    if (clockNow(day, minute)) return true;
    clockRequestSync();
    for (int i = 0; i < CLOCK_WAIT_STEPS && !clockNow(day, minute); i++) vTaskDelay(pdMS_TO_TICKS(500));
    return clockNow(day, minute);
}

// Fills 's'. Returns nullptr when a request can be made now, otherwise why not.
const char* readyToTalk(Settings& s) {
    settingsGetCopy(s);
    if (!updateUrlIsValid(s.updateUrl)) return "No update address is set. It must start with https://";
    NetInfo net;
    netGetInfo(net);
    if (!net.connected) return "Not connected to WiFi";
    if (!waitForClock()) return "The internet time is not known yet. Try again in a minute";
    return nullptr;
}

// ---- Checking ------------------------------------------------------------

void runCheck() {
    Settings s;
    const char* notReady = readyToTalk(s);
    if (notReady) { fail(notReady); return; }

    char error[96];
    Connection c;
    int64_t length = 0;
    if (!openWithRetries(s.updateUrl, c, length, error, sizeof(error))) { fail(error); return; }
    if (length > (int64_t)MANIFEST_MAX_BYTES) { fail("The update information is too large"); return; }

    size_t used = 0;
    for (;;) {
        int n = readSome(c, (uint8_t*)s_text + used, MANIFEST_MAX_BYTES - used);
        if (n < 0) { fail("The connection broke while reading the update information"); return; }
        if (n == 0) break;
        used += (size_t)n;
        if (used >= MANIFEST_MAX_BYTES) { fail("The update information is too large"); return; }
    }
    UpdateManifest manifest;
    const char* bad = manifestParse(s_text, used, manifest);
    if (bad) { fail(bad); return; }
    if (strcmp(manifest.project, esp_app_get_description()->project_name) != 0) {
        fail("That update is for a different project");
        return;
    }

    char version[32], build[17];
    runningVersion(version, sizeof(version), build, sizeof(build));
    char latest[56];                                       // version (31) + " (" + build id (16) + ")"
    snprintf(latest, sizeof(latest), "%s (%s)", manifest.version, manifest.build);
    char message[160];
    UpdateRelation relation = updateCompare(version, build, manifest);
    {
        Lock lock;
        snprintf(s_info.latest, sizeof(s_info.latest), "%s", latest);
        if (relation == UPDATE_AVAILABLE) {
            s_manifest = manifest;
            snprintf(s_manifestUrl, sizeof(s_manifestUrl), "%s", s.updateUrl);
            s_haveManifest = true;
        } else {
            s_haveManifest = false;
        }
    }
    if (relation == UPDATE_AVAILABLE) {
        snprintf(message, sizeof(message), "Update available: %s. You have %s (%s)", latest, version, build);
        ESP_LOGI(TAG_ONLINE, "%s", message);
        setInfo(ONLINE_AVAILABLE, message);
    } else if (relation == UPDATE_SAME_BUILD) {
        snprintf(message, sizeof(message), "Up to date: %s (%s)", version, build);
        setInfo(ONLINE_UP_TO_DATE, message);
    } else {
        snprintf(message, sizeof(message), "You have %s, which is newer than the published %s", version, manifest.version);
        setInfo(ONLINE_UP_TO_DATE, message);
    }
}

// ---- Downloading ---------------------------------------------------------

void hexOf(const unsigned char (&digest)[32], char (&hex)[65]) {
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", digest[i]);
}

void runDownload() {
    UpdateManifest manifest;
    char manifestUrl[UPDATE_URL_MAX];
    {
        Lock lock;
        manifest = s_manifest;
        snprintf(manifestUrl, sizeof(manifestUrl), "%s", s_manifestUrl);
    }
    char fileUrl[UPDATE_URL_MAX];
    if (!updateFileUrl(manifestUrl, manifest, fileUrl, sizeof(fileUrl))) { fail("The update file address is too long"); return; }
    Settings s;
    const char* notReady = readyToTalk(s);
    if (notReady) { fail(notReady); return; }

    char error[96] = "";
    Connection c;
    int64_t length = 0;
    if (!openWithRetries(fileUrl, c, length, error, sizeof(error))) { fail(error); return; }
    if (length != (int64_t)manifest.size) { fail("The file's size is not the size in the update information"); return; }

    mbedtls_sha256_context hash;
    mbedtls_sha256_init(&hash);
    mbedtls_sha256_starts(&hash, 0);                       // 0 = SHA-256

    int64_t deadline = esp_timer_get_time() + DOWNLOAD_MAX_US;
    size_t total = 0;
    bool started = false;
    size_t held = 0;                                       // bytes waiting for the first check of the file's start
    while (total < manifest.size) {
        if (esp_timer_get_time() > deadline) { snprintf(error, sizeof(error), "The download took too long"); break; }
        size_t wanted = manifest.size - total;
        if (wanted > CHUNK_BYTES - held) wanted = CHUNK_BYTES - held;
        int n = readSome(c, s_chunk + held, wanted);
        if (n <= 0) { snprintf(error, sizeof(error), "The connection broke during the download"); break; }
        mbedtls_sha256_update(&hash, s_chunk + held, (size_t)n);
        total += (size_t)n;
        held += (size_t)n;
        const char* refused = nullptr;
        if (!started) {
            if (held < OTA_HEADER_BYTES && total < manifest.size) continue;      // need the file's start first
            refused = otaUploadStart(s_chunk, held, manifest.size);
            started = refused == nullptr;
        } else {
            refused = otaUploadWrite(s_chunk, held);
        }
        held = 0;
        if (refused) {                                     // the update code has already closed the upload
            mbedtls_sha256_free(&hash);
            fail(refused);
            return;
        }
    }
    unsigned char digest[32];
    mbedtls_sha256_finish(&hash, digest);
    mbedtls_sha256_free(&hash);
    char hex[65];
    hexOf(digest, hex);

    if (total != manifest.size || !started) {
        if (started) otaUploadAbort(error);
        fail(error[0] ? error : "The download did not finish");
        return;
    }
    if (strcmp(hex, manifest.sha256) != 0) {
        otaUploadAbort("The file does not match its checksum");
        fail("The file does not match its checksum");
        return;
    }
    const char* rejected = otaUploadFinish();              // checks the whole image, then asks on the screen
    if (rejected) { fail(rejected); return; }
    ESP_LOGI(TAG_ONLINE, "Downloaded %s, waiting for Install on the screen", manifest.file);
    setInfo(ONLINE_IDLE, "Downloaded. Tap Install on the display");
}

// ---- Starting ------------------------------------------------------------

void checkTask(void*) {
    runCheck();
    vTaskDelete(nullptr);
}

void downloadTask(void*) {
    runDownload();
    vTaskDelete(nullptr);
}

const char* startWorker(TaskFunction_t task, const char* name, OnlineState busyState, const char* busyText) {
    {
        Lock lock;
        if (s_info.state == ONLINE_CHECKING || s_info.state == ONLINE_DOWNLOADING) return "Already busy. Wait a moment";
        s_info.state = busyState;                          // set before the task runs, so a poll sees it
        s_info.serial++;
        snprintf(s_info.message, sizeof(s_info.message), "%s", busyText);
    }
    // Core 0 with the WiFi stack. Priority above the screen's inverter polling, below the network task.
    if (xTaskCreatePinnedToCore(task, name, WORKER_STACK, nullptr, 4, nullptr, 0) != pdPASS) {
        setInfo(ONLINE_FAILED, "Out of memory");
        return "Out of memory";
    }
    return nullptr;
}

}  // namespace

void otaOnlineInit() {
    s_mutex = xSemaphoreCreateMutex();
    configASSERT(s_mutex);
    memset(&s_info, 0, sizeof(s_info));
    s_info.state = ONLINE_IDLE;
}

void otaOnlineGetInfo(OnlineInfo& out) {
    Lock lock;
    out = s_info;
}

const char* otaOnlineStartCheck() {
    OtaInfo update;
    otaGetInfo(update);
    if (update.state != OTA_IDLE) return "Finish the firmware update on the display first";
    return startWorker(checkTask, "ota_check", ONLINE_CHECKING, "Checking for updates...");
}

const char* otaOnlineStartDownload() {
    {
        Lock lock;
        if (s_info.state != ONLINE_AVAILABLE || !s_haveManifest) return "Check for updates first";
    }
    OtaInfo update;
    otaGetInfo(update);
    if (update.state != OTA_IDLE) return "Finish the firmware update on the display first";
    return startWorker(downloadTask, "ota_download", ONLINE_DOWNLOADING, "Downloading...");
}
