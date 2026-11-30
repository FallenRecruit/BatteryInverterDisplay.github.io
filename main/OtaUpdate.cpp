// OtaUpdate.cpp
// All flash work happens in the web server task (receiving) or in a short-lived
// worker task (installing, keeping, rolling back), never in the LVGL task.
#include "OtaUpdate.h"

#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static_assert(OTA_HEADER_BYTES == sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t)
              + sizeof(esp_app_desc_t), "OTA_HEADER_BYTES does not match the image layout");

namespace {

const char*    TAG_OTA = "ota";
const uint32_t INSTALL_WAIT_S = 120;       // to tap Install
const uint32_t TRIAL_WAIT_S   = 90;        // from start-up, to tap Keep
const uint32_t SHOW_MS        = 1500;      // lets the screen show what happens next
const uint32_t ANSWER_POLL_MS = 100;
const size_t   ERASE_BYTES    = 4096;

enum Answer : uint8_t { ANSWER_NONE, ANSWER_YES, ANSWER_NO };

SemaphoreHandle_t s_mutex;                 // guards s_info, s_answer and s_deadlineUs
OtaInfo s_info = {};
Answer  s_answer = ANSWER_NONE;
int64_t s_deadlineUs = 0;

const esp_partition_t* s_target = nullptr;       // upload state: web server task only,
esp_ota_handle_t       s_handle = 0;             // then the worker once it is checked
size_t                 s_total = 0;
size_t                 s_written = 0;

struct Lock {
    Lock()  { xSemaphoreTake(s_mutex, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(s_mutex); }
};

// The version number and the first bytes of the build's checksum. The text may come
// from an uploaded file, so it is not assumed to be terminated.
void describe(const esp_app_desc_t& app, char* out, size_t size) {
    snprintf(out, size, "%.*s (%02x%02x%02x%02x)", (int)strnlen(app.version, sizeof(app.version)),
             app.version, app.app_elf_sha256[0], app.app_elf_sha256[1],
             app.app_elf_sha256[2], app.app_elf_sha256[3]);
}

void setState(OtaState state, const char* message) {
    Lock lock;
    s_info.state = state;
    snprintf(s_info.message, sizeof(s_info.message), "%s", message);
}

// Starts a question with a time limit
void ask(OtaState state, uint32_t seconds) {
    Lock lock;
    s_info.state = state;
    s_info.message[0] = '\0';
    s_answer = ANSWER_NONE;
    s_deadlineUs = esp_timer_get_time() + (int64_t)seconds * 1000000;
}

// ANSWER_NONE means the time ran out
Answer waitForAnswer() {
    for (;;) {
        {
            Lock lock;
            if (s_answer != ANSWER_NONE) return s_answer;
            if (esp_timer_get_time() >= s_deadlineUs) return ANSWER_NONE;
        }
        vTaskDelay(pdMS_TO_TICKS(ANSWER_POLL_MS));
    }
}

// ---- Installing ----------------------------------------------------------

// Wipes the start of a file that is not wanted, so it can never be started
void discard(const char* message) {
    esp_err_t err = esp_partition_erase_range(s_target, 0, ERASE_BYTES);
    if (err != ESP_OK) ESP_LOGW(TAG_OTA, "Could not wipe the unused file: %s", esp_err_to_name(err));
    ESP_LOGI(TAG_OTA, "%s", message);
    setState(OTA_IDLE, message);
}

void install() {
    setState(OTA_INSTALLING, "");
    vTaskDelay(pdMS_TO_TICKS(SHOW_MS));
    esp_err_t err = esp_ota_set_boot_partition(s_target);    // checks the file again
    if (err != ESP_OK) {
        ESP_LOGE(TAG_OTA, "Cannot select the new version: %s", esp_err_to_name(err));
        discard("Could not install the update");
        return;
    }
    ESP_LOGI(TAG_OTA, "Restarting into the new version");
    esp_restart();
}

void installTask(void*) {
    Answer answer = waitForAnswer();
    if (answer == ANSWER_YES) install();
    else discard(answer == ANSWER_NO ? "Update cancelled on the display"
                                     : "Nobody tapped Install in time");
    vTaskDelete(nullptr);
}

// ---- Trial of a new version ----------------------------------------------

void rollBack(const char* reason) {
    ESP_LOGW(TAG_OTA, "Going back to the previous version: %s", reason);
    setState(OTA_ROLLING_BACK, reason);
    vTaskDelay(pdMS_TO_TICKS(SHOW_MS));
    esp_err_t err = esp_ota_mark_app_invalid_rollback_and_reboot();
    // Only reached on failure. A restart during a trial also makes the bootloader go back.
    ESP_LOGE(TAG_OTA, "Rollback call failed: %s", esp_err_to_name(err));
    esp_restart();
}

void trialTask(void*) {
    Answer answer = waitForAnswer();
    if (answer == ANSWER_YES) {
        esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
        if (err != ESP_OK) rollBack("Could not confirm the update");
        ESP_LOGI(TAG_OTA, "New version kept");
        setState(OTA_IDLE, "Update kept");
    } else {
        rollBack(answer == ANSWER_NO ? "Go back was tapped" : "Nobody tapped Keep in time");
    }
    vTaskDelete(nullptr);
}

bool startWorker(TaskFunction_t task, const char* name) {
    // Core 0, above the poll and web tasks: it must run even if the screen's core is stuck
    return xTaskCreatePinnedToCore(task, name, 6 * 1024, nullptr, 6, nullptr, 0) == pdPASS;
}

// ---- Checking the start of a file ----------------------------------------

const char* checkHeader(const uint8_t* data, esp_app_desc_t& app) {
    esp_image_header_t image;
    memcpy(&image, data, sizeof(image));
    memcpy(&app, data + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t), sizeof(app));
    if (image.magic != ESP_IMAGE_HEADER_MAGIC || app.magic_word != ESP_APP_DESC_MAGIC_WORD)
        return "Not an app firmware file";
    if (image.chip_id != ESP_CHIP_ID_ESP32S3) return "File is for a different chip";
    const esp_app_desc_t* running = esp_app_get_description();
    if (strncmp(app.project_name, running->project_name, sizeof(app.project_name)) != 0)
        return "File is not firmware for this display";
    return nullptr;
}

// Moves from idle to receiving, so only one update can be under way
const char* claimUpload() {
    Lock lock;
    if (s_info.state == OTA_TRIAL) return "Tap Keep or Go back on the display first";
    if (s_info.state != OTA_IDLE) return "Another update is in progress";
    s_info.state = OTA_RECEIVING;
    s_info.percent = 0;
    s_info.newVersion[0] = '\0';
    s_info.message[0] = '\0';
    return nullptr;
}

// Ends an upload that failed before or after the flash write was open
const char* fail(const char* reason) {
    ESP_LOGW(TAG_OTA, "Upload failed: %s", reason);
    setState(OTA_IDLE, reason);
    return reason;
}

}  // namespace

void otaBegin() {
    s_mutex = xSemaphoreCreateMutex();
    configASSERT(s_mutex);
    describe(*esp_app_get_description(), s_info.version, sizeof(s_info.version));

    const esp_partition_t* running = esp_ota_get_running_partition();
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;    // stays so after a USB upload
    bool trial = esp_ota_get_state_partition(running, &state) == ESP_OK
              && state == ESP_OTA_IMG_PENDING_VERIFY;
    s_info.rolledBack = !trial && esp_ota_get_last_invalid_partition() != nullptr;
    ESP_LOGI(TAG_OTA, "Version %s in %s%s", s_info.version, running->label,
             trial ? ", ON TRIAL" : "");
    if (!trial) return;
    ask(OTA_TRIAL, TRIAL_WAIT_S);
    if (!startWorker(trialTask, "ota_trial")) esp_restart();     // goes back
}

void otaSetHealthy() {
    Lock lock;
    s_info.healthy = true;
}

void otaGetInfo(OtaInfo& out) {
    Lock lock;
    out = s_info;
    int64_t left = s_deadlineUs - esp_timer_get_time();
    bool asking = out.state == OTA_ASK_INSTALL || out.state == OTA_TRIAL;
    out.secondsLeft = asking && left > 0 ? (uint16_t)((left + 999999) / 1000000) : 0;
}

void otaAnswer(OtaState asked, bool yes) {
    Lock lock;
    if (s_info.state != asked || s_answer != ANSWER_NONE) return;
    if (asked != OTA_ASK_INSTALL && asked != OTA_TRIAL) return;
    if (asked == OTA_TRIAL && yes && !s_info.healthy) return;
    s_answer = yes ? ANSWER_YES : ANSWER_NO;
}

const char* otaUploadStart(const uint8_t* data, size_t length, size_t totalBytes) {
    const char* busy = claimUpload();
    if (busy) return busy;                              // leaves the other update alone
    esp_app_desc_t app;
    if (length < OTA_HEADER_BYTES) return fail("File is too short");
    const char* error = checkHeader(data, app);
    if (error) return fail(error);

    s_target = esp_ota_get_next_update_partition(nullptr);
    if (!s_target) return fail("No space for updates");
    if (totalBytes > s_target->size) return fail("File is too large");
    // Erases as it goes, rather than the whole slot at once
    if (esp_ota_begin(s_target, OTA_WITH_SEQUENTIAL_WRITES, &s_handle) != ESP_OK)
        return fail("Could not start writing");
    s_total = totalBytes;
    s_written = 0;
    {
        Lock lock;
        s_info.rolledBack = false;                      // that slot is being replaced
        describe(app, s_info.newVersion, sizeof(s_info.newVersion));
    }
    ESP_LOGI(TAG_OTA, "Receiving %u bytes into %s", (unsigned)totalBytes, s_target->label);
    return otaUploadWrite(data, length);
}

const char* otaUploadWrite(const uint8_t* data, size_t length) {
    if (esp_ota_write(s_handle, data, length) != ESP_OK) {
        esp_ota_abort(s_handle);
        return fail("Could not write the file");
    }
    s_written += length;
    Lock lock;
    s_info.percent = (uint8_t)((uint64_t)s_written * 100 / s_total);
    return nullptr;
}

void otaUploadAbort(const char* reason) {
    esp_ota_abort(s_handle);
    fail(reason);
}

const char* otaUploadFinish() {
    esp_err_t err = esp_ota_end(s_handle);              // verifies the file's checksum
    if (err != ESP_OK) {
        ESP_LOGW(TAG_OTA, "Check failed: %s", esp_err_to_name(err));
        return fail("File is damaged or incomplete");
    }
    ask(OTA_ASK_INSTALL, INSTALL_WAIT_S);
    if (!startWorker(installTask, "ota_install")) return fail("Out of memory");
    return nullptr;
}
