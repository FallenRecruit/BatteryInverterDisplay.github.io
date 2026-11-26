// Passcode.cpp
#include "Passcode.h"

#include <string.h>
#include "esp_timer.h"

namespace {

const uint8_t MAX_WRONG = 5;
const int64_t LOCK_US = 30LL * 1000 * 1000;

}  // namespace

PasscodeResult PasscodeGate::check(const char* attempt, uint32_t& waitSeconds) {
    waitSeconds = 0;
    int64_t now = esp_timer_get_time();
    if (now < _lockedUntilUs) {                    // even the right code waits
        waitSeconds = (uint32_t)((_lockedUntilUs - now + 999999) / 1000000);
        return PASSCODE_LOCKED;
    }
    if (strcmp(attempt, SETTINGS_PASSCODE) == 0) {
        _wrongInARow = 0;
        return PASSCODE_OK;
    }
    if (++_wrongInARow >= MAX_WRONG) {
        _wrongInARow = 0;
        _lockedUntilUs = now + LOCK_US;
        waitSeconds = (uint32_t)(LOCK_US / 1000000);
        return PASSCODE_LOCKED;
    }
    return PASSCODE_WRONG;
}
