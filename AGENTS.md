# Project: Battery Inverter Live Status Display (ESP-IDF port)

Live status display for home battery inverters (Sigenergy, Deye, GoodWe) on a
Waveshare ESP32-S3-Touch-LCD-7B (1024x600). Everything is configured on the device
(touch UI and web page). Nothing is hardcoded.

## RULES FOR THE AI AGENT (read first)
1. Do ONE stage at a time (the user tells you which). After every change run `idf.py build` and fix errors.
2. Make small edits. Do not rewrite files that already work.
3. NEVER invent GPIO pins, register addresses, function names, config options or library APIs. Check ESP-IDF
   function and CONFIG_ names against the installed 5.5.5 sources. If unsure, STOP and ask the user.
4. Do NOT edit the Waveshare driver files in components/waveshare without asking.
5. Keep functions short, names clear, comments only for non-obvious logic.
6. No blocking calls in the LVGL task (WiFi and flash work belongs in other tasks). No std::string in hot paths.
7. Use LVGL v8 API ONLY. Never use v9 functions (lv_display_*, lv_screen_*, etc.).
8. Do NOT work ahead. Only create the files the current stage asks for.
9. ESP-IDF only: no Arduino code or libraries. The one exception is components/waveshare/arduino_shim/Arduino.h,
   our own three-function stand-in so the unchanged gt911.cpp compiles.
10. At the end of each stage print: files changed, how to test, anything the user must do by hand.
11. Ask before anything downloads (including IDF component manager dependencies).

## Hardware facts (taken from Waveshare headers, do not change)
- ESP32-S3, 16 MB flash, 8 MB OPI PSRAM. 7" RGB panel 1024x600, RGB565 (16 bit), pixel clock 30 MHz.
- Touch: GT911 on I2C (SDA = GPIO8, SCL = GPIO9, I2C_NUM_0, 400 kHz), INT = GPIO4, reset via IO expander.
- IO expander ("IO_EXTENSION", I2C address 0x24, NOT a CH422G): registers Mode 0x02, Output 0x03, Input 0x04,
  PWM 0x05, ADC 0x06. Pins: IO1 = touch reset, IO2 = backlight control, IO3 = LCD reset,
  IO4 = SD card CS, IO5 = USB/CAN select (0 = USB, 1 = CAN). Never write IO5 yourself; leave it as the Waveshare init sets it.
- The panel has no direct backlight/reset/DISP GPIO (all are -1 in rgb_lcd_port.h). Backlight goes only through the expander.
- GPIOs used by the display/touch (never use them for anything else):
  0,1,2,3,4,5,7,8,9,10,14,17,18,21,38,39,40,41,42,45,46,47,48. GPIO 35-37 are PSRAM. Do not use any other GPIO in this project, except for RS485 below.
- RS485 (user approved 2026-11-27): SP3485 on UART1, TX = GPIO16, RX = GPIO15 (Waveshare ESP-IDF example
  05-RS485). The board switches send/receive by itself: no direction pin. Verified over real wiring to a
  USB-RS485 adapter at 9600 8N1 and 115200 8E1; no echo of our own bytes was seen with nothing attached.
  With RS485 selected the swipe screens ignore WiFi state in the header and bottom line (user request
  2026-11-27); the settings screen shows the setup network details in AP mode.
- The Waveshare driver owns the I2C bus on GPIO8/9. Do NOT call Wire.begin() and do not create another I2C bus.

## Toolchain
- ESP-IDF 5.5.5 at C:\Users\Fallen\esp-idf-v5.5.5. Not on the permanent PATH; in each PowerShell session:
  `. C:\Users\Fallen\esp-idf-v5.5.5\export.ps1`
- Build: `idf.py -B C:\Users\Fallen\idf-build\inverter build` (build output stays out of Nextcloud and paths stay short).
  Flash: same -B plus `-p COM9 flash`. Serial log is on COM9 at 115200.
- sdkconfig.defaults is the source of truth. sdkconfig is generated: delete it after changing the defaults.
- Required for screen stability (do not remove without asking): XIP from PSRAM, 64-byte data cache line,
  LCD_RGB_RESTART_IN_VSYNC, app_main pinned to core 1 (the LCD interrupt runs on the core that creates the panel).
- LVGL 8.4.0 is vendored in components/lvgl. Its config is components/lv_conf.h (LVGL heap in PSRAM,
  Montserrat 14, 20, 28, 48 enabled).
- JSON: cJSON, ESP-IDF's built-in 'json' component (user approved). No ArduinoJson.

## Waveshare driver files (copied unchanged into components/waveshare)
gt911.cpp/.h, i2c.cpp/.h, io_extension.cpp/.h, lvgl_port.cpp/.h, rgb_lcd_port.cpp/.h, touch.cpp/.h
Keep 30 MHz pixel clock and the 10-line bounce buffer. Under Arduino, 20 lines, 0 lines and 24 MHz were all worse.

### Include rules (important)
- gt911.h has NO include guard. Include ONLY "lvgl_port.h" in our own files. NEVER include gt911.h directly.
- Do not define a macro or variable called TAG (the Waveshare code uses it). Use names such as TAG_NET.

### Board init sequence (copy exactly, order matters)
    static esp_lcd_panel_handle_t panel = NULL;
    static esp_lcd_touch_handle_t tp = NULL;
    tp    = touch_gt911_init();
    panel = waveshare_esp32_s3_rgb_lcd_init();
    ESP_ERROR_CHECK(lvgl_port_init(panel, tp));
Put this in boardInit() in Board.cpp. Nothing else goes in Board.

### LVGL port facts (lvgl_port.h)
- Anti-tearing mode 3 (2 RGB frame buffers in PSRAM + LVGL direct mode). Rotation 0. Leave as is.
- The LVGL task runs on core 1, priority 2, stack 6 KB. ONE ALLOWED EDIT: raise LVGL_PORT_TASK_STACK_SIZE to (12 * 1024)
  before building the settings screen.
- Locking: lvgl_port_lock(-1) blocks until the mutex is free (the demo uses -1; the header comment is misleading).
  lvgl_port_unlock() releases it.
- Any LVGL call from app_main, the web server, the poll task or any non-LVGL task MUST be between
  lvgl_port_lock(-1) and lvgl_port_unlock().
- LVGL event callbacks and lv_timer callbacks already run inside the LVGL task. Do NOT lock inside them.
- The poll task must never call LVGL. It writes InverterData; the UI reads it from an lv_timer.
- NEVER call heap_caps_get_largest_free_block(), heap_caps_get_info(), heap_caps_check_integrity() or
  heap_caps_print_heap_info() from the LVGL task or on a timer. They walk the heap with interrupts off
  (measured on this board: 0.7 to 2 ms for the PSRAM heap). The RGB screen's refill interrupt on core 1 can
  wait only about 0.45 ms (10-line bounce buffer at 30 MHz); longer and the picture loses sync (shifted or
  wrapped image, a band of lines at the left edge). This was the cause of the Settings-screen glitch
  (2026-12-07). heap_caps_get_free_size/total_size/minimum_free_size are cheap (under 12 us) and fine.
  Any new long critical section on core 1 needs the same test: tools/ jitter test idea = a 100 us timer on core 1
  recording the longest gap between ticks, which must stay well under 450 us.

## Backlight (CONFIRMED from Waveshare source code)
- On/off: expander IO2, digital. wavesahre_rgb_lcd_bl_on() is IO_EXTENSION_Output(IO_EXTENSION_IO_2, 1);
  wavesahre_rgb_lcd_bl_off() is the same with 0. (The function name spelling is Waveshare's; keep it.)
- Brightness: IO_EXTENSION_Pwm_Output(value) takes 0..100 and is INVERTED: 0 = brightest, higher = darker
  (Waveshare slider examples pass 100 - brightness). It caps at 97 internally so the screen cannot go off.
  (higher would turn the screen off) and writes a 0..255 duty to expander register 0x05.
- touch_gt911_init() already writes the expander outputs, so IO2 goes high early. boardInit() ends with boardBlOn().
- NEVER call boardBlOff() / wavesahre_rgb_lcd_bl_off() or write IO2 low except from an explicit user action
  (screen-off button or timeout). Do NOT turn the backlight off at startup "to avoid a black screen".
- boardSetBacklightPct(pct) takes ordinary brightness (100 = brightest), clamps to 5..100, then inverts.
  The Settings slider range is 5..100.
- IO_EXTENSION_Output() does a read-modify-write on a cached byte (Last_io_value). Call IO_EXTENSION_* from one context
  at a time (setup, or the LVGL task). Never call it from the poll task.
- Do not call IO_EXTENSION_Init() or DEV_I2C_Init() yourself; touch_gt911_init() already does.
- Do not use PWM/ledc on any ESP32 GPIO for the backlight.

## Goal: values to show
Grid import/export (kW), Solar production (kW), Battery SoC (%), Battery charge/discharge (kW),
Battery time to full / time to empty, House load (kW).

## Sign conventions (normalised, used everywhere in code and UI)
- gridKw:    + = importing from grid, - = exporting
- batteryKw: + = charging, - = discharging
- solarKw >= 0, loadKw >= 0
Each driver converts the inverter's own convention to this one.

## File architecture
- main/main.cpp       : app_main() only. Keep it tiny. Other app files also live in main/.
- Board.h/.cpp        : boardInit(), backlight helpers (see Backlight)
- Settings.h/.cpp     : struct Settings, load/save with Preferences (NVS), defaults, global g_settings   [DONE]
- NetManager.h/.cpp   : WiFi STA connect; if no SSID saved or connect fails after 20 s, start AP mode
- WebConfig.h/.cpp    : esp_http_server config page (main/web_page.html, embedded) + JSON API
- CaptiveDns.h/.cpp   : small DNS responder for the captive portal in AP mode
- ModbusClient.h/.cpp : what both links share, and modbusCreateClient(settings). Drivers use only this.
- ModbusTcp.h/.cpp    : minimal Modbus TCP client (function 0x03 and 0x04)
- ModbusRtu.h/.cpp    : Modbus RTU on RS485; one mutex shares the port between tasks
- Inverter.h/.cpp     : InverterData, InverterDriver, factory, computeTimeRemaining(), formatTimeRemaining(), MovingAverage   [DONE]
- InvSim.cpp [DONE], InvDeye.cpp / InvGoodWe.cpp / InvSigenergy.cpp [STUBS, filled in the driver phase]:
                        one file each, NO per-driver header. Each file defines its class inside an anonymous namespace
                        and exposes one factory function declared in Inverter.h (createDeyeDriver etc.).
- PollTask.h/.cpp     : FreeRTOS task on core 0 polling the selected driver every N seconds   [DONE]
- UI.h/.cpp           : LVGL dashboard
- OtaUpdate.h/.cpp    : receive, check, install, keep or roll back firmware; OtaUI.h/.cpp its screens
- SettingsUI.h/.cpp   : LVGL touch settings screen

## Reference implementation
The Arduino project in ..\BatteryInverterDisplayLargeTouch is the reference for behaviour (Settings, Inverter,
InvSim, PollTask, UI, NetManager, WebConfig). Do not modify it. Keep its struct and function names when porting.
Replace Arduino APIs: Preferences -> nvs, WiFi -> esp_wifi/esp_netif/esp_event, WebServer -> esp_http_server,
DNSServer -> a small DNS responder task, millis() -> esp_timer_get_time()/1000, Serial -> ESP_LOGx.
LVGL's printf has no float support: format with snprintf into a char buffer, then lv_label_set_text().
Only set label text or colour when it changes.

## Data model
    struct InverterData {
      float gridKw, solarKw, batteryKw, loadKw;
      float socPct;
      float hoursToFullOrEmpty;   // computed; <0 means idle/unknown
      bool  valid;                // false until the first successful poll
      uint32_t lastOkMillis;
      char  status[32];           // "OK", "Connecting", "Modbus error 0x0B", ...
      GridMode gridMode;          // NONE (not reported), on/off grid or working state
    };
Shared between PollTask and UI with a FreeRTOS mutex (separate from the LVGL mutex). Copy the struct under the mutex, then release.

## Drivers
    class InverterDriver { public: virtual bool poll(InverterData& out) = 0; virtual const char* name() = 0; };
- inverterType: 0 Sigenergy, 1 Deye, 2 GoodWe, 3 Simulation (fake slowly changing values, used for UI work).
- On a failed read: keep the last good values, set status text, return false. Never silently guess a value.
- Register tables are const arrays at the top of each driver file, one entry per value:
  {name, function (3 or 4), address, count (1 or 2), signed, scale}. Mark every uncertain entry with // VERIFY.
- If a register is listed as TBD below, do not invent it: leave the table entry out, and have the driver report
  status "Register map incomplete".

### Connection notes
- Sigenergy: Modbus TCP, default port 502, plant-level unit ID 247.
- Deye: the WiFi logger stick usually speaks Solarman V5 on port 8899 (NOT plain Modbus TCP).
  Real Modbus TCP needs an RS485-to-Ethernet/WiFi gateway on the inverter RS485 port. Host and port are
  therefore configurable. Modbus TCP or RTU only. Solarman V5 is out of scope unless the user asks.
- GoodWe: native protocol is UDP 8899. Modbus TCP on port 502 exists on newer LAN/WiFi modules for ET/EH.
  Modbus TCP or RTU only; unit ID 247.
- RS485 / RTU (user asked 2026-11-27, Settings.modbusLink 0 TCP default, 1 RS485; rtuBaud index into
  {9600, 19200, 38400, 57600, 115200}; rtuParity none/even/odd; 8 data bits, 1 stop). Same register maps.
  Sigenergy protocol V2.7: 9600 8N1, plant address 247, at least 1 s between requests. GoodWe 'Modbus
  Protocol Hybrid' (third-party document from GoodWe's ESA downloads, 2024-02-02, HV storage inverters;
  EHA not named): 9600 default, address 247, no parity. It also lists PV power 35105/35109, battery
  power 35182, SoC 37007, meter power 36025, energy 35191/35203/35206/35209 (0.1 kWh) and meter float
  totals 36015 sell / 36017 buy (units not stated). Directions and the EHA itself remain unverified.
  Deye: speed and parity NOT found in any source; 9600 none is only a default. Inverter RS485 pinouts:
  none for the EHA; community-only for Deye, and they differ by model. RS485 allows one master.

### Modbus TCP framing (for the Modbus phase; use WiFiClient, no library)
Request = 12 bytes, all multi-byte fields BIG-endian:
  MBAP header: transaction id (2), protocol id = 0x0000 (2), length = 6 (2), unit id (1)
  PDU:         function code (1: 0x03 or 0x04), start address (2), register count (2)
Response: MBAP header (7 bytes), function code (1), byte count (1), then count*2 data bytes (big-endian registers).
Exception response: function code has bit 7 set (fc | 0x80) followed by one exception code byte.
There is NO CRC in Modbus TCP (CRC is only for RTU over RS485). Validate: transaction id matches, protocol id is 0,
function code matches, byte count == 2 * count. 32-bit values are two registers; confirm word order per vendor.
Use WiFiClient::connect(ip, port, timeoutMs), setTimeout(), write(), and read with a deadline. Never block longer than 2 s.

### Register maps (UNVERIFIED, from memory. The user will check them against vendor documents)
Deye hybrid, FC 0x03, unit 1:
  battery SoC 588 U16 (%); battery power 590 S16 (W, + = discharge, so invert);
  grid power 625 S16 (W, + = import); load power 653 S16 (W); PV1 power 672 and PV2 power 673 U16 (W), sum them.
GoodWe ET, FC 0x03, unit 247:
  PV power = PV1..PV4 at 35105, 35109, 35113, 35117, each U32 (W; 0xFFFFFFFF counts as 0), summed;
  battery power 35182 S32 (W, check sign); SoC 37007 U16 (%); meter active power 36025 S32 (W, check sign);
  load 35172 S16, ONE register (W). 32-bit values: first register is the high word (check). All // VERIFY.
  PV and load layout follow github.com/marcelblijleven/goodwe (community library, user approved 2026-11-26);
  35103 is PV1 voltage there and in tools/modbus_sim.py. modbus_sim.py serves 35172 since 2026-11-26 (added to match
  the driver, so it does NOT verify that register).
Sigenergy, FC 0x04, unit 247 (plant level). From "Sigenergy Modbus Protocol" V2.7 (2025-05-23,
  sigenergy.com/uploads/us_download/1755488219226583.pdf); all // VERIFY until tested on real hardware:
  30004 U16 grid sensor status (1 = connected); 30005 S32 grid power (/1000 = kW, + = import);
  30014 U16 /10 SoC; 30031 S32 plant active power (/1000); 30035 S32 PV power (/1000);
  30037 S32 battery power (/1000, + = charging). First register of a 32-bit value is the high word.
  Energy counters, all-time, U64 /100 kWh, // VERIFY: 30088 PV, 30094 load, 30200 battery charged,
  30204 discharged, 30216 grid imported, 30220 exported (two block reads, each after a 1.1 s gap).
  The protocol asks for at least 1000 ms between requests: one block read (30004..30038) per poll.
  V2.7 section 4.1 says read-only registers use 0x04; section 6.1 says 0x03. Check on the real inverter.
  V2.7 has no live house load register: load = plant active (30031) + grid (30005), which ignores
  third-party PV (30194) and AC EV chargers (user approved 2026-11-26). A community integration lists
  30282 "general load power" (newer protocol, not checked in a Sigenergy document); it is not used.

### Grid mode (user asked 2026-11-30; register numbers and values supplied by the user, VERIFY)
- GoodWe work mode, FC 3, 35187 U16: 0 Wait, 1 On-Grid, 2 Off-Grid, 3 Fault, 4 Updating, 5 Self-test.
- Sigenergy on/off grid, 30009 U16: 0 on grid, 1 off grid (auto), 2 off grid (manual); 1 and 2 both
  show Off Grid. It is inside the existing 30004..30038 block read.
- Deye: none yet; do not guess one. Other values show "Unknown mode". Shown on the Grid tile only.
- Later work the user has listed is in TODO.md.

## Time to full / empty
Settings: batteryCapacityKwh, minSocPct (default 10), maxSocPct (default 100).
Smooth batteryKw with a 5-sample moving average first.
- Charging (batteryKw > 0.05): hours = (maxSoc - soc) / 100 * capacity / batteryKw
- Discharging (batteryKw < -0.05): hours = (soc - minSoc) / 100 * capacity / -batteryKw
- Otherwise show "Idle". Display as "2h 15m". Guard against divide by zero and negative results.

## Settings (all stored in NVS via Preferences)
wifiSsid, wifiPass, inverterType, inverterIp, inverterPort (default 502), modbusUnitId
(defaults: Sigenergy 247, Deye 1, GoodWe 247), pollSeconds (default 5), batteryCapacityKwh,
minSocPct, maxSocPct, deviceName, backlightPct (only used when HAVE_BL_PWM is 1).

## UI requirements (1024x600, dark theme)
- Look (user choice 2026-11-27): modelled on the user's first version (sibling folder InverterDisplay, read-only).
  All three swipe screens have a header bar (HeaderBar.*): inverter type, page dots, live state
  (Live / Stale / Connecting... / WiFi offline / Setup mode), gear button top right.
- Dashboard (DashboardUI.*): 3 x 2 tiles with a stripe in the value's colour, large centred value, unit below.
  Row 1 Solar, Grid, House Load; row 2 Battery charge (with bar), Battery Power, Time to Full / Empty.
- Power Flow (PowerFlowUI.*): Solar/Grid/House/Battery cards joined by straight lines to a central
  "Inverter" circle; several dots move along each active line.
- The bottom status line (WiFi, inverter status, IP) shows ONLY on problems: setup mode, WiFi down, old data,
  or an inverter status not starting with "OK". The settings screen shows the IP address.
- Colours: solar yellow; house load purple; grid red importing, green exporting; battery power and time blue;
  battery level green, orange below 35 %, red below 15 %.
- Updates: one lv_timer every 500 ms copies InverterData under its mutex and updates the labels. Do not touch LVGL from other tasks.
- Settings screen (touch): WiFi scan list with an on-screen lv_keyboard for the password, inverter type dropdown,
  IP/port/unit ID textareas with a number keyboard, battery capacity, poll seconds, Save and Back buttons,
  and "Reset to AP setup mode" with a confirm dialog. Backlight slider only if HAVE_BL_PWM is 1.
- Only built-in LVGL widgets (label, arc, bar, dropdown, textarea, keyboard, roller, slider, button, list, msgbox,
  and line). Screens are swiped with LV_EVENT_GESTURE + lv_scr_load_anim (user approved 2026-11-26).
- Colours: ONE palette for every screen in main/Theme.h, taken from the user's first version (user choice
  2026-11-27). Add no colour literals in screen files. web_page.html repeats the surface colours.
- Screens: dashboard <-> Power Flow (PowerFlowUI.*) <-> Energy Today (EnergyUI.*).
  Energy Today (user request 2026-11-27) uses the same cards and centre circle as Power Flow, no dots;
  the House card has a bar split by energy source. Shared drawing code is in Cards.*: use it.
  Energy (user choices 2026-11-26): inverter's own counters, TODAY only. InverterDriver::readEnergy() (default
  unsupported; all four drivers implement it), read once a minute by the poll task. EnergyDay.* turns
  all-time counters into today's totals (pure logic; baseline saved in NVS namespace "energy").
  Deye and GoodWe totals added 2026-11-27 (user approved), all UNVERIFIED community maps, 0.1 kWh units:
  - Deye three-phase hybrid, FC 3, U32 LOW word first: battery charge 516, discharge 518, grid import 522,
    export 524, load 527, PV 534 (StephanJoubert/home_assistant_solarman, davidrapan/ha-solarman,
    kellerza/sunsynk).
  - Deye SINGLE-phase (user asked 2026-11-27; Settings.deyePhase, 0 three-phase default, 1 single), FC 3,
    UNVERIFIED, from the same projects' deye_hybrid.yaml / single_phase.py: SoC 184, battery power 190 S16,
    grid 169 S16 (default) or 172 CT clamp (Settings.deyeGrid, user asked for the switch), load 178 S16,
    PV1 186, PV2 187. Energy U32 low word first: charge 72, discharge 74, import 78 (low) + 80 (high; NOT
    adjacent), export 81, load 85, PV 96. No source states the power directions: assumed + = discharging /
    importing, as three-phase. In sunsynk a negative scale means "signed", not inverted. Not supported:
    large models with x10 grid registers, PV3/PV4 (sources disagree about 189).
  - GoodWe, FC 3, U32 HIGH word first: PV 35191, load 35203, battery charge 35206, discharge 35209
    (marcelblijleven/goodwe). Grid, Settings.goodweGrid (user asked for the switch): 0 (default) = meter,
    IEEE floats in Wh, export 36015, import 36017; 1 = inverter AC port, export 35195, import 35200.
  - The user's target GoodWe is the single-phase EHA-G20 (ESA series), which that library handles with the
    same layout; their panels connect directly to it. A second meter for another solar inverter
    (registers 36133+) is not supported. Modbus TCP must be enabled in the SolarGo app.
  Clock.* = SNTP (pool.ntp.org) + Settings.timeZone, an index into an append-only list.
  The user has no real inverter yet.
- Fonts: Montserrat 14, 20, 28, 48 (enabled in components/lv_conf.h), plus two large number fonts
  main/font_num_80.c and font_num_64.c (printable ASCII, no LV_SYMBOL icons; user approved 2026-11-27),
  generated by tools/make_font.ps1. Do not edit them by hand.
- lv_conf.h uses LV_MEM_CUSTOM 1 (PSRAM heap), so lv_mem_monitor() reports nothing useful. After building each screen,
  log free internal and PSRAM heap instead.

## Networking and web config
- Boot: load Settings. If wifiSsid is empty or STA connect fails in 20 s, start AP "InverterDisplay-Setup"
  (password "inverter123") with a DNS captive portal to 192.168.4.1. The screen shows the AP name in this mode.
  With a saved network, setup mode retries it after 3 minutes with no device on the setup network, and repeats.
- Dashboard values fade and the status line warns when there is no new data for 30 s (or two poll intervals
  plus 10 s, if longer).
- Settings.apEnabled (user asked 2026-12-06; default 1, NVS "apOn"): 0 means the setup AP NEVER starts. A saved
  network that fails is retried forever; with no saved network WiFi idles in STA mode (NetMode NET_OFF) so
  scans still work. "Reset to AP setup mode" must set it back to 1: it is the way back in.
- Several access points may share one network name (the user has two). NetManager scans ALL channels and joins
  the strongest (scan_method/sort_method), logs every join and drop with the access point and reason, and
  rejoins at once when an established link drops. Do not go back to the default fast scan, which joins the
  first match (possibly the far one): on the user's two-access-point network that gave a flapping link, and
  every drop kills the Modbus connection (reported 2026-12-07; stable on a single-access-point name).
- The web server also runs in STA mode at the device IP, so the device can be reconfigured later.
- WiFi scans must be asynchronous (esp_wifi_scan_start(NULL, false), then WIFI_EVENT_SCAN_DONE). Never block the LVGL task.
- Web page: single HTML+CSS+vanilla JS page in a PROGMEM string, mobile friendly. Fields: WiFi (scan and select),
  inverter type/IP/port/unit ID, battery capacity/min/max SoC, poll seconds, device name, Save and Reboot.
- API: GET /api/settings, POST /api/settings (JSON), GET /api/scan, GET /api/status (live InverterData as JSON).
  GET /api/modbus?fc=3&addr=588&count=1 reads raw registers for register verification (added in the Modbus phase).
- GET /api/settings must never return the WiFi password (send an empty string).
- The memory readout is on the settings screen, not the dashboard (user request 2026-11-26).
- Passcode 1111 (SETTINGS_PASSCODE in main/Passcode.h, user request 2026-11-26) guards the touch settings
  screen (PasscodeUI.*) and every /api route (X-Passcode header or ?code=). Every new /api route must set
  needsPasscode in the ROUTES table. 5 wrong tries lock that interface for 30 s.
- Web requests are handled by the esp_http_server task and must not block for long.

## Firmware updates (user asked 2026-11-30)
- partitions.csv: nvs 0x9000 (unchanged, so settings survive), ota_0 and ota_1 4 MB each at 0x10000 and
  0x410000, otadata at 0x810000. No factory app. Changing the layout or bootloader needs USB: ask first.
- CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y. A new app must stay on trial until Keep is tapped; never mark
  it valid automatically. Keep is accepted only after uiInit() and webConfigStart() succeeded
  (otaSetHealthy). Keep it independent of the inverter and home WiFi. 90 s limit, started by otaBegin()
  early in app_main: do not move that call later.
- Install needs a tap on the screen (2 min limit). Do not add a way to approve over the network.
- OtaUpdate.* does the flash work (web server task and a worker task on core 0); OtaUI.* only reads
  state and calls otaAnswer(). New code that restarts or saves from the web must respect the update state.
- No eFuses, secure boot, signing or flash encryption: the user put locking the chip on hold.
- tools/install.ps1 flashes a packed release (tools/make_release.ps1) over USB with esptool. It must never
  write the nvs area (0x9000) unless -EraseSettings, and must never download anything. Keep both scripts
  plain ASCII (Windows PowerShell 5.1) and re-test the flash list when the partition layout changes.
- Update from a web address (user asked 2026-12-06): OtaOnline.* + UpdateManifest.*; Settings.updateUrl
  (NVS "updUrl", default = the project's GitHub Pages manifest, blank = off). Rules: https only, certificate
  checked with esp_crt_bundle_attach and only after the SNTP clock is known, no redirects, the file name must
  be a plain name beside the manifest, size and SHA-256 must match the manifest, project name must match.
  NEVER check or download by itself (no timer, no boot-time check), and NEVER skip the on-screen Install:
  the download feeds the same otaUpload...() calls as the web upload. The files are unsigned (README says so).
  UpdateManifest.* must stay free of ESP-IDF calls so tools/tests/UpdateManifestTest.cpp keeps running on a PC.
  The display's WiFi link is lossy (see README Known issues), so each connection is tried 3 times with a 15 s
  timeout, and a missing clock is requested again (clockRequestSync) and waited for up to 12 s. Keep that.
- tools/make_pages.ps1 writes docs/firmware (manifest.json + the latest .bin only) for GitHub Pages
  (Settings > Pages > main /docs); pushing it is a public action, so ask first.

## Stages (one at a time)
1. Screen stability test: board init, changing LVGL test screen, WiFi off / setup AP / home WiFi, scan, flash writes.
   GATE: continue only if the user confirms the screen stays stable.
2. Settings (NVS), data model, simulation driver, poll task.
3. Dashboard UI with memory readout.
4. WiFi manager, setup AP with captive portal, web config page and API.
5. Touch settings screen.
6. Modbus TCP client + /api/modbus.
7. Real drivers: Deye, then GoodWe, then Sigenergy.
8. Polish: stale-data indicator, WiFi reconnect, watchdog safety, README.md.
After each stage, save a zip of this folder in the parent directory without replacing older ones.
