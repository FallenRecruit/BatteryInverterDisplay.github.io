// OtaUI.h - the update questions and progress, over whatever screen is showing
#pragma once

// Call once, after uiInit(). LVGL task only (or while holding lvgl_port_lock).
void otaUiInit();
