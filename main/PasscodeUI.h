// PasscodeUI.h - on-screen passcode prompt
#pragma once

// Covers the current screen with a passcode prompt and calls onUnlocked() after the right
// code. Back, the keyboard's close key or 30 s without touch dismiss it. LVGL task only.
void passcodeUiOpen(void (*onUnlocked)());
