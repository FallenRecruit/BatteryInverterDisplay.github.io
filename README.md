# Battery Inverter Live Status Display (ESP-IDF)

Live status display for a home battery inverter (Sigenergy, Deye or GoodWe) on a Waveshare
ESP32-S3-Touch-LCD-7B (1024x600). It shows solar, grid, house load, battery power, battery
charge and time to full or empty. It is configured on the touch screen or from a web page.

> **No inverter driver has been tested on a real inverter.** All three have only been tested
> against a simulator that was partly adjusted to match them. See [Inverters](#inverters).

## Why ESP-IDF

An Arduino version of this project ran well until WiFi was started: the picture then tore, shifted
and wrapped. With this ESP-IDF build the screen stayed stable in testing. These settings are in
`sdkconfig.defaults`; keep them (the build stops if the first three are missing):

| Setting | Purpose |
|---|---|
| `CONFIG_SPIRAM_XIP_FROM_PSRAM` | Run code and read-only data from PSRAM |
| `CONFIG_ESP32S3_DATA_CACHE_LINE_64B` | 64-byte data cache line |
| `CONFIG_LCD_RGB_RESTART_IN_VSYNC` | Restart the screen transfer every frame |
| `CONFIG_ESP_MAIN_TASK_AFFINITY_CPU1` | Screen interrupt on core 1, away from WiFi on core 0 |

Which of the changes cured it was never isolated. The Waveshare driver keeps its 30 MHz pixel
clock and 10-line bounce buffer.

## Build and upload

You need **ESP-IDF 5.5.5**. LVGL 8.4.0 is included in `components/lvgl`, and no component
downloads are needed. In PowerShell, from this folder, activate ESP-IDF once per window
(note the leading dot; adjust the path to your install):

```powershell
. C:\Users\Fallen\esp-idf-v5.5.5\export.ps1
```

```powershell
$env:IDF_COMPONENT_MANAGER = "0"
```

Build, then upload through the board's UART USB port (change `COM9` if needed):

```powershell
idf.py -B C:\Users\Fallen\idf-build\inverter build
```

```powershell
idf.py -B C:\Users\Fallen\idf-build\inverter -p COM9 flash monitor
```

- `-B` keeps build output out of this (synced) folder. Leave the monitor with `Ctrl+]`.
- Close other serial monitors first; only one program can use the COM port.
- `sdkconfig` is generated. After changing `sdkconfig.defaults`, delete `sdkconfig` and rebuild.
- A normal upload keeps your saved settings. `erase-flash` removes them.

## Installing on a display (install script)

To put the firmware on another display, or repair one, over USB without ESP-IDF on that PC:

1. After a build, pack it. From this folder:

   ```powershell
   .\tools\make_release.ps1 -Zip
   ```

   This writes `..\release\InverterDisplay-<version>-<build id>\` (next to this project, so it is not in
   the project zips) and a `.zip` of it. It refuses to pack a build older than the source files (use
   `-Force` to override) and never overwrites an existing release.
2. On the PC with the display, unzip it, connect the display's **UART** USB socket and double-click
   `install.bat`. Choose the port if asked and press Enter. It flashes, checks the written data,
   restarts the display and reports the version and whether it joined WiFi.

- It needs **esptool**. The script looks for one in `PATH`, in Python (`py -m esptool`) and in an
  ESP-IDF install, and if none is found says so; it never downloads anything. Install it with
  `py -m pip install esptool`.
- **Settings and WiFi are kept** (the script never writes the settings area). For a display that
  should start fresh use `install.bat -EraseSettings` (asks you to type ERASE).
- Other options: `-Port COM9 -Yes` (no questions, for several displays in a row), `-DryRun` (show
  what would run), `-NoCheck`, `-Baud`, `-Esptool <path>`.
- The USB port number can change when a display is replugged; the script lists the ports with their
  names (the display's UART socket shows as a USB serial chip such as CH340 or CH343).
- A display that already runs this firmware can instead be updated from its web page, see below.

## Firmware updates over WiFi

The flash has two 4 MB app slots. An update is written into the one that is not running, so the
working version is not overwritten. No internet service is involved and nothing is locked.

1. Build the new version. The file is `inverter_display.bin` in the build folder
   (`C:\Users\Fallen\idf-build\inverter`). Upload only that file, not the bootloader or
   partition table.
2. Open the display's web page (home WiFi or the setup network), unlock it, and under
   **Firmware update** choose the file and tap **Upload**.
3. The display shows the running and new versions. Tap **Install** within 2 minutes, or it
   cancels. Only tap it if you started the update.
4. It restarts and asks **Keep this version?** Check the screen and touch, then tap **Keep**.
   **Keep** works once the screen and web server have started; it does not need your inverter or
   home WiFi. If **Keep** is not accepted within 90 seconds of starting, or you tap **Go back**,
   the previous version returns.

- A restart, crash or power cut before **Keep** also brings the previous version back.
- Files that are damaged, cut short, for another chip or not this project are refused. These
  checks catch mistakes; the files are **not signed**, so they do not prove who built a file.
- Saving settings and starting another update are blocked until the questions are answered.
- Versions are shown as `1.1.0 (build id)`. The number is `PROJECT_VER` in the top
  `CMakeLists.txt`; the id changes with every different build.
- A build made before this feature does not ask **Keep**: if uploaded, it is replaced again at the
  next restart.
- Changes to the **bootloader, partition table or the settings they depend on** cannot be sent
  this way. Upload those by USB. A USB upload goes into the first slot and starts it.
- **First install:** a display with the older single-app layout needs one USB upload. Saved
  settings stay, as long as the flash is not erased.

## Updating from GitHub Pages

The display can fetch a published firmware itself, instead of you uploading a file. It only does
this when you ask: tap **Check for updates** at the bottom of the touch settings screen, or use
the same button under **Firmware update** on the web page.

1. **Check for updates** reads a small `manifest.json` from the **update address** and compares its
   version and build with what is running. It says *Update available*, *Up to date*, or why it could
   not check.
2. If one is available, tap **Download update** (touch) or **Download and install** (web page). The
   display downloads the file and checks its size and SHA-256 checksum against the manifest.
3. From here it is exactly the same as an uploaded file: tap **Install** on the screen, the new
   version runs on trial, and you tap **Keep**, or the previous version returns (see above).

What it needs and what protects it:

- **WiFi with internet access and the correct time.** The connection is HTTPS, and the server's
  certificate is checked against the list of trusted authorities built into the firmware, which
  needs the clock set (it arrives from the internet a few seconds after WiFi connects; if it has not,
  the check asks again and waits up to 12 seconds). It does not work in setup mode.
- **The update address** is a setting (web page, Device section; default is this project's GitHub
  Pages, `https://fallenrecruit.github.io/BatteryInverterDisplay.github.io/firmware/manifest.json`). It
  must start with `https://`; leave it blank to turn the feature off. Redirects are not followed, and the
  firmware file must sit in the same folder as the manifest, with a plain file name.
- **Nothing is installed without a tap on the screen**, and nothing is checked or downloaded unless you ask.
- **The files are not signed.** HTTPS proves the file came from that address; it does not prove who
  made it. Anyone who can change the published files (for example, whoever controls your GitHub
  account) could offer firmware to your displays, so protect that account. The tap on **Install** is
  your last check.
- GitHub Pages can take a few minutes to show a new push (its caches), so a check right after
  publishing may still report the old version.
- **A weak or busy WiFi link** can make the connection fail or crawl. Each connection is tried up to
  three times, and a failed check says *Could not connect securely*: just tap it again. In testing,
  when the link had up to 40% packet loss, about half of the checks failed before this retry was added,
  and the 1.6 MB download took about 50 seconds (about 10 seconds on a good link).
- A different build with the **same version number** is offered as an update too; one with a **lower**
  version number is not (the display says yours is newer). Raise `PROJECT_VER` for every release.
- If GitHub ever changes to a certificate authority that is not in the firmware's list, checks fail
  with *Could not connect securely*. Update by uploading a file or over USB in that case.

### Publishing a new version

1. Raise `PROJECT_VER` in the top `CMakeLists.txt` and build.
2. Run `.\tools\make_pages.ps1`. It writes `docs\firmware\manifest.json` and the `.bin` (replacing the
   older `.bin` there) and a small `docs\index.html`. It refuses a build older than the source files.
3. Commit and push `docs\` to GitHub. Each new `.bin` adds about 1.6 MB to the repository's history.
4. **One-time setup:** in the repository on GitHub, **Settings > Pages**, set the source to
   **Deploy from a branch**, branch **main**, folder **/docs**. The manifest is then at
   `https://<user>.github.io/<repository>/firmware/manifest.json`.

The manifest looks like this (`size` and `sha256` describe the `.bin` exactly):

```json
{"project": "inverter_display", "version": "1.4.0", "build": "d370fabd",
 "file": "inverter_display-1.4.0-d370fabd.bin", "size": 1674816, "sha256": "..."}
```

The reading and checking of the manifest is in `main/UpdateManifest.cpp`. Its tests run on a PC,
without the display: `tools/tests/UpdateManifestTest.cpp` (the compile command is at the top of that file).

## First setup

1. With no saved network, or if it cannot connect within 20 seconds, the display starts the
   WiFi network **InverterDisplay-Setup** (password `inverter123`). A yellow line at the bottom shows this.
2. Join it. The setup page should open by itself; otherwise open `http://192.168.4.1`.
3. Enter the passcode (**1111**) and tap **Unlock**. Enter your **2.4 GHz** network and
   password, choose the inverter, then **Save and Reboot**.
4. The display's IP address is at the bottom of the touch settings screen. Open it in a browser to
   change settings.

A DHCP reservation in your router stops that address changing. You can also do all of this on
the screen: tap the gear and enter the passcode.

### Turning the setup network off

By default, a display with no saved network, or one that cannot join it within 20 seconds, starts its
own WiFi network **InverterDisplay-Setup** (a fixed, published password). With the **Setup network**
setting **Off** it never does:

- **A saved network that does not answer:** the display keeps trying to join it, and never opens
  its own network. The header shows **Connecting...**.
- **No saved network:** WiFi stays idle, so the touch screen can still scan for networks and you can
  set one up there. The header shows **No WiFi**.
- **Reaching it:** with the setup network off, a phone cannot reach the display unless the display
  has joined your WiFi. Use the touch screen to change WiFi or turn it back on.
- **Way back:** **Reset to AP setup mode** (touch screen) turns the setup network back on, as well as
  forgetting the WiFi network.
- It applies after saving, which restarts the display. Set it on the touch screen (under the WiFi
  column) or on the web page.

## Passcode

The touch settings screen, the web page and every `/api` address need the passcode **1111**.
It is `SETTINGS_PASSCODE` in `main/Passcode.h`; changing it means rebuilding and uploading.

- After 5 wrong attempts in a row, attempts are refused for 30 seconds (even the right code).
  The touch screen and the web count separately. A restart clears the lock.
- The on-screen prompt closes after 30 seconds without a touch. The settings screen itself
  stays open until you tap **Back** or **Save**. The web page asks again when reloaded.
- Programs send the header `X-Passcode: 1111`. For an address typed into a browser, add
  `code=1111` to it. That leaves the code in the browser history.

**If WiFi drops**, the display reconnects by itself. **If it is in setup mode and has a saved
network** (for example, the router was slow after a power cut), it retries that network after
3 minutes with nobody on the setup network, and keeps repeating. While it retries, the setup
network disappears for up to 20 seconds. To change a network that no longer exists, use the
touch screen or join the setup network.

## Settings

| Setting | Notes |
|---|---|
| WiFi name and password | A blank password keeps the saved one only if the name is unchanged |
| Setup network (touch: **Setup WiFi**) | **On** (default) or **Off**. See [Turning the setup network off](#turning-the-setup-network-off) |
| Inverter type | Choosing a type fills in its usual unit ID. **Simulation** is the default |
| Connection | **Modbus TCP** (default) or **RS485** (Modbus RTU), for every inverter type |
| Inverter IP and port | TCP only; port 502 is usual |
| RS485 speed and parity | RS485 only; default 9600, none (always 8 data bits, 1 stop bit) |
| Unit ID | The inverter's Modbus address, for either connection |
| Poll interval | 1 to 60 seconds, default 5 |
| Battery capacity | Used for time to full or empty |
| Minimum / maximum charge | Web page only; defaults 10% and 100% |
| Device name | Web page only |
| Time zone | For Energy Today's midnight; default UTC; daylight saving is handled |
| Deye type | Three-phase (default) or Single-phase; they use different registers |
| Deye grid reading | Single-phase only: register 169 (default) or 172, the CT clamp |
| GoodWe grid totals | Grid meter (default) or Inverter; only affects Energy Today with GoodWe |
| Brightness | Touch screen only, 5 to 100% |
| Update address | Web page only. The `https://` address of `manifest.json` for **Check for updates**; blank turns it off |

Saving restarts the display. **Reset to AP setup mode** (touch screen) forgets only the WiFi network.

## Screens

Three screens in a row: **dashboard**, **Power Flow**, **Energy Today**. Swipe left for the next
one and right to go back. The display always starts on the dashboard.

Each has a **header bar**: the inverter type, three page dots, a live indicator (**Live**, **Stale**,
**Connecting...**, **WiFi offline** or **Setup mode**) and the gear. A **line at the bottom** with the
WiFi name, inverter status and IP address appears **only when there is a problem**.
With **RS485** selected, missing WiFi (including setup mode) is **not** treated as a problem: the
header and bottom line report only on the inverter readings.

The **dashboard** has six tiles: Solar, Grid and House Load; then battery charge (with a level bar),
Battery Power, and Time to Full or Empty (`Full`, `Empty` or `Idle` when there is no time to show).

The **Grid** tile also shows the inverter's grid state under the number: **On Grid** (green text),
**Off Grid** (filled orange) or **Fault** (filled red). GoodWe can also report **Waiting**, **Updating**
or **Self-test**; a value with no known meaning shows **Unknown mode**. It fades with old data.

| Type | Where it comes from (**unverified on real hardware**) |
|---|---|
| GoodWe | Work mode, register 35187: 0 Waiting, 1 On Grid, 2 Off Grid, 3 Fault, 4 Updating, 5 Self-test |
| Sigenergy | Register 30009: 0 On Grid; 1 (automatic) and 2 (manual) both Off Grid |
| Deye | Not shown yet: its register has not been researched (see `TODO.md`) |
| Simulation | Always On Grid |

On **Power Flow**, cards for Solar, Grid, House and Battery are joined to a central **Inverter**
circle. Dots move along a line in the direction of the power; a line is plain grey when idle (0.05 kW
or less). The battery card also shows its charge and the time to full or empty. The dots stop and the
values fade when the data is old.

### Energy Today

A 24-hour **clock** in your time zone is in the header, left of the live indicator (`--:--` until the
internet time arrives).

It is laid out like Power Flow: cards for Solar, Grid, House and Battery around a **Today** circle.
A line takes colour once energy has passed through it today.

Today's kWh, from the **inverter's own all-time counters**: today = latest value minus the value
at the start of the day. Solar and House have one value each. Grid shows **Import** (red) and
**Export** (green); Battery shows **Charged** and **Discharged**. The bar on the **House** card is an
**estimate** of where its energy came from: yellow solar, blue battery, red grid. The battery
percentage is the live one. No moving dots.

- **Set your time zone** (web page, or the touch settings). It is **UTC** until you do. The time
  comes from `pool.ntp.org`, so the display needs internet access.
- Readings are taken once a minute. Old readings (over 5 minutes) fade with a message.
- The note under the **Energy Today** title says `Today, from midnight`, or `Since HH:MM today` when the display did not
  see the start of the day (first use, switched off over midnight, inverter or type changed, or
  counters that went backwards). While it stays on past midnight it counts from midnight, to
  within about a minute.
- The day's starting values are saved (about once a day), so a restart during the day keeps the
  totals, including what happened while it was off.
- **Sigenergy:** counters from protocol V2.7 (PV 30088, load 30094, battery 30200/30204, grid
  30216/30220). Older firmware may not have them (the note shows `Modbus error 0x02`).
  **Unverified on real hardware.** They are read with two extra requests, at least 1.1 s apart.
- **Simulation:** its counters start at zero on every restart, so its day restarts too.
- **Deye:** counters at 516 to 535 (three-phase) or 72 to 97 (single-phase), from community projects.
  Set **Deye type** to match your inverter. **Unverified on real hardware.**
- **GoodWe:** PV, house and battery counters at 35191 to 35210, from the community library. For grid
  import and export, the **GoodWe grid totals** setting chooses **Grid meter** (default; what crosses
  your grid connection) or **Inverter** (what crosses the inverter's AC port, so usually not the same
  figures). Changing it starts today's totals again. **Unverified on real hardware.**
- `modbus_sim.py` provides counters for all three makes; they start again when it restarts, and run at
  its sped-up simulated time (by default one real minute counts as one hour).

## Colours

All screens share one palette (`main/Theme.h`), taken from the first version of this display:
solar **yellow**; house load **purple**; grid import **red**, export **green**; battery power and
time **blue** (Empty is red); battery level **green**, **orange** below 35%, **red** below 15%.

## Reading the screen

- **Grid:** the title and colour show the direction: `Grid Import` (red) or `Grid Export` (green).
  The number has no minus sign.
- **Battery power:** the title shows `Battery Charging` or `Battery Discharging`.
- **Time to full / empty:** from battery capacity, charge limits and a 5-reading average of
  battery power. Shows `Idle` when the battery is neither charging nor discharging.
- **Faded values, `Stale` and a red `NO NEW DATA for N s`:** no successful reading for 30 seconds (or
  for two poll intervals plus 10 seconds, if that is longer). The last good values stay visible.
- **Memory:** shown at the bottom right of the **settings screen** (gear, then passcode): free memory
  in KB (`min` = lowest since start). The keyboard covers it while open. (An earlier version also showed the
  largest free block; finding it walks the whole heap with interrupts off and made the screen lose sync.)

| Inverter status | Meaning / first things to check |
|---|---|
| `OK` | Last reading succeeded |
| `Waiting for WiFi` | Not connected to your network (always so in setup mode) |
| `Modbus connect failed` | No TCP connection: IP, port, inverter or simulator running, firewall |
| `Modbus CRC error` | RS485: damaged reply. Check speed and parity, and the wiring |
| `RS485 port error` | RS485: the display could not use its serial port |
| `Modbus timeout` | No reply: unit ID, gateway, busy device. RS485: also wiring (try swapping A and B), speed, parity |
| `Modbus connection closed` | The other end closed it; some devices allow only one client |
| `Modbus error 0xNN` | The device refused. `02` usually means a register it does not have |
| `Modbus bad response` | The reply failed a validity check |
| `... out of range` | A value was implausible, so the whole reading was rejected |
| `Grid sensor not connected` | Sigenergy reports no grid sensor |

## Inverters

**Modbus TCP** and **Modbus RTU over RS485** are supported, with the same registers. Register
tables are at the top of each `main/Inv*.cpp`.

### RS485

The display's RS485 port (GPIO16 send, GPIO15 receive) switches direction by itself. Choose
**RS485** as the connection, then set speed, parity and unit ID to match the inverter. The IP
address and port are ignored. The inverter readings then do not need WiFi, and the main screens give
no WiFi warnings. The web page, the clock and Energy Today still need it. In setup mode, the setup
network's name, password and address are at the bottom of the **touch settings screen**.

- **Wiring:** A to A and B to B, plus ground if both ends have it. Labels differ between makers; if
  nothing is received, swap A and B.
- **One controller only:** RS485 allows one device that asks. Do not share a port already used by
  a smart meter, a battery or another monitor.
- **Sigenergy:** its protocol gives 9600, no parity, address 247, and at least 1 second between requests.
- **GoodWe:** GoodWe's third-party Modbus document for its high-voltage storage inverters gives
  9600, no parity, address 247. It does not name the EHA, and no pin layout for the EHA was found.
- **Deye:** no source for speed or parity was found: **9600, none is a guess to start from**. The
  unit ID is the inverter's "Modbus SN", usually 1. Which RS485 socket and pins to use depends on
  the model; check its manual.
- Tested between the display and a USB-RS485 adapter with the simulator (9600 no parity, and 115200
  even parity). **Not tested with any real inverter.**

| Type | Unit ID | Function | Source of the register map | Not verified / limits |
|---|---|---|---|---|
| Deye hybrid, three-phase | 1 | 3 | Live values: project notes written from memory | Every address and sign |
| Deye hybrid, single-phase | 1 | 3 | Community projects (see below) | Every address and sign |
| GoodWe ET | 247 | 3 | Project notes; solar and load layout from the community library [marcelblijleven/goodwe](https://github.com/marcelblijleven/goodwe) | Every address; battery and meter directions |
| Sigenergy | 247 | 4 | [Sigenergy Modbus Protocol V2.7](https://www.sigenergy.com/uploads/us_download/1755488219226583.pdf) | Everything on real hardware; see below |

- **Deye:** the usual WiFi logger stick (port 8899) speaks Solarman V5, which is **not**
  supported. Use the display's own **RS485** connection, or real Modbus TCP, for example through an
  RS485-to-network gateway.
  - **Single-phase** registers come from community projects (StephanJoubert/home_assistant_solarman,
    davidrapan/ha-solarman, kellerza/sunsynk). None says which sign is charging or importing; the
    display assumes the same as three-phase. Check both directions on your inverter.
  - If grid power does not match Deye's app, try the other **Deye grid reading**. House load
    (register 178) may not include every circuit, depending on wiring.
  - Not supported: large single-phase models that scale the grid readings by 10, and solar inputs 3 and 4.
- **GoodWe:** the native protocol (UDP 8899) is not supported. Your LAN/WiFi module must offer
  Modbus TCP.
  - **EHA-G20 (ESA series):** the community library uses the same registers as ET for it. Enable Modbus
    TCP in GoodWe's **SolarGo** app. Community reports say a wired LAN connection works and disagree
    about WiFi. Solar from a separate solar inverter (a second meter) is **not** included.
- **Sigenergy:**
  - V2.7 has no live house load register. Load is **calculated** as plant active power + grid
    power. It ignores third-party solar and Sigenergy AC EV chargers. If the result is clearly
    negative, the status shows `Sigenergy load out of range` and values stop updating.
  - Section 4.1 of the document says to use function 4, section 6.1 says 3. The driver uses 4.
  - The document asks for at least 1 second between requests; the driver makes one per poll.
  - Newer protocol versions exist and were not checked.

### Checking registers on a real inverter

Set the inverter's IP, port and unit ID, then read raw values in a browser:

`http://DISPLAY-IP/api/modbus?fc=3&addr=588&count=1&code=1111`

`fc` is 3 or 4, `count` is 1 to 125. It always uses the **saved** connection and address. Over TCP,
each request opens a new connection while the driver may hold another, so a device that allows one
client may refuse it. Over RS485, requests take turns with normal polling. Do not call it rapidly. Compare the values with the maker's app at the same moment,
including while charging, discharging, importing and exporting to check directions.

## Testing with the simulator

`tools/modbus_sim.py` is a stand-in inverter for testing the display without a real one. It needs
only Python 3.8 or newer. From this project folder:

```powershell
python tools\modbus_sim.py --port 1502 --preset charging
```

For RS485, connect a USB-RS485 adapter to the display and name its port (this needs `pyserial`;
match the display's speed and parity with `--baud` and `--parity N`, `E` or `O`):

```powershell
python tools\modbus_sim.py --port 1502 --serial COM6 --baud 9600 --parity N
```

Set the display's inverter IP to the PC's address, port 1502, and the unit ID above. Windows may
ask to allow Python through the firewall. Type `help` for commands, for example `preset
discharging`, `mode timeout`, `mode ok`, `gridmode off` (also `on`, `manual`, `wait`, `fault`,
`updating`, `selftest`; for the Grid tile), or `auto` for changing values (expect small differences
then, because readings are not taken at the same instant). One run serves every make, including
single-phase Deye; there, the simulator's CT clamp reads 0.25 kW more than its grid power, so you
can see which one is selected.

A passing simulator test does **not** verify a register map: lines for GoodWe load and the
Sigenergy grid sensor status were added to match the drivers. `--strict` breaks the Sigenergy
driver, which reads one block that includes registers the simulator does not define.

## Web API

Everything under `/api` needs the passcode (see [Passcode](#passcode)). Without it the reply
is 401, or 429 while locked.

| Request | Result |
|---|---|
| `GET /` | Settings page (asks for the passcode) |
| `GET /api/settings` | Current settings; the WiFi password is always blank |
| `POST /api/settings` | JSON body with `Content-Type: application/json`; saves and restarts |
| `GET /api/scan` | `{"scanning":true}` until results are ready; ask again |
| `GET /api/status` | Live readings, status and WiFi state |
| `GET /api/modbus?fc=&addr=&count=` | Raw registers from the saved inverter |
| `GET /api/ota` | Running version and update state |
| `POST /api/ota` | The `.bin` file as the body, `Content-Type: application/octet-stream`; then asks on screen |
| `POST /api/ota/online` | JSON `{"action":"check"}` or `{"action":"download"}`; starts it. `GET /api/ota` then shows `online` |

## Known issues and security

- **Several access points with one network name:** the display joins the strongest one it can see
  (it scans all channels) and joins again at once if the link drops. If it still drops now and then, give
  it its own network name on the access point nearest to it; a name that exists on a single access point
  was stable in testing. The serial log shows each join and drop (access point, reason, signal).
- **Slow new network connections:** opening a TCP connection from the display, and sometimes to
  it, often took about 1 second and occasionally 3 seconds or more. Pings and already-open
  connections were fine. In one rapid test only 20 of 40 new Modbus connections finished within the
  2-second limit. The drivers keep their connection open. A later test (2026-12-06, signal about
  -65 dBm) timed lookups and connections to GitHub: most connections took 40 to 70 ms, but many took
  exactly 1, 1.5, 2 or 3 seconds (a lost packet being sent again), one timed out after 8 seconds, and 2 of 36
  name lookups failed after 6 to 7 seconds. The WiFi link itself loses packets at times (a ping test showed
  between 5% and 42% loss on different minutes, with the router at 0%). The cause of that is not known, and
  the update code is built to cope with it (see Updating from GitHub Pages).
- Once, during testing, every `/api/modbus` request got no reply within 10 seconds. It did not
  happen in later runs and was not explained.
- **The passcode is weak protection.** There is no HTTPS, so it travels unencrypted and can be
  seen by someone watching the network. 1111 is easy to guess; the 30-second lock only slows
  guessing (all 4-digit codes would take under a day). In setup mode, anyone nearby who knows
  the fixed WiFi password reaches the same page. Physical access allows reflashing the board.
  Firmware uploads use the same passcode; **tapping Install on the display** is the protection
  against someone else installing firmware. Anyone who knows the passcode can still upload a file
  and make the question appear.
- The WiFi password is stored **unencrypted** in the board's flash.
- The ESP-IDF task watchdog only logs a warning if a core is starved; it does not restart.

## Project layout

| Path | Contents |
|---|---|
| `main/main.cpp`, `Board.*` | Start-up, board and brightness |
| `main/Settings.*` | Settings stored in NVS |
| `main/Inverter.*`, `Inv*.cpp`, `PollTask.*` | Data model, drivers, background polling |
| `main/ModbusClient.*`, `ModbusTcp.*`, `ModbusRtu.*` | Modbus over TCP and over RS485 |
| `main/NetManager.*`, `CaptiveDns.*` | WiFi, setup mode, captive portal |
| `main/WebConfig.*`, `web_page.html` | Web page and API |
| `main/UI.*`, `HeaderBar.*`, `SettingsUI.*` | Swiping, header bar, problem line, touch settings |
| `main/DashboardUI.*` | Dashboard tiles |
| `main/PowerFlowUI.*` | Power Flow screen |
| `main/EnergyUI.*` | Energy Today screen |
| `main/Cards.*` | Cards, centre circle and lines shared by the screens |
| `main/font_num_*.c`, `tools/make_font.ps1` | Large number fonts (Montserrat, SIL Open Font License) and their generator |
| `main/EnergyDay.*`, `Clock.*` | Today's totals from counters; internet time |
| `main/OtaUpdate.*`, `OtaUI.*` | Firmware updates and their screens |
| `main/OtaOnline.*`, `UpdateManifest.*` | Check for and download updates from a web address; reading the manifest |
| `tools/make_release.ps1`, `install.ps1`, `install.bat` | Pack a build and flash it onto a display over USB |
| `tools/modbus_sim.py` | Simulated inverter (Modbus TCP and RS485) for testing the display |
| `tools/make_pages.ps1`, `tools/tests/` | Publish a build for GitHub Pages; PC tests of the manifest code |
| `components/waveshare` | Waveshare drivers. Edited only: LVGL task stack 12 KB (`lvgl_port.h`). `arduino_shim/Arduino.h` is a three-function stand-in for one driver |
| `components/lvgl`, `components/lv_conf.h` | LVGL 8.4.0 and its settings (heap in PSRAM) |
| `AGENTS.md` | Rules and hardware facts for further development |
| `TODO.md` | Items kept for later |

Brightness note: the board's brightness value is inverted (0 is brightest).
`boardSetBacklightPct()` handles this.
