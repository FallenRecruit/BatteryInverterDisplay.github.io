// Passcode.h - the passcode for the touch settings screen and the web API
#pragma once

#include <stdint.h>

#define SETTINGS_PASSCODE "1111"

enum PasscodeResult : uint8_t { PASSCODE_OK, PASSCODE_WRONG, PASSCODE_LOCKED };

// Checks attempts and slows down guessing: after 5 wrong ones in a row, every attempt
// is refused for 30 s. Each gate counts separately and must be used from one task only.
class PasscodeGate {
public:
    // On PASSCODE_LOCKED, waitSeconds says how long is left
    PasscodeResult check(const char* attempt, uint32_t& waitSeconds);

private:
    uint8_t _wrongInARow = 0;
    int64_t _lockedUntilUs = 0;
};
