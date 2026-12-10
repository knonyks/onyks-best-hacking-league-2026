<p align="center">
  <img src="presentation/figures/logo_onyks.png" alt="ONYKS" width="260">
</p>

# ONYKS – finding a shelter without GPS, internet or grid power

> 🏆 **Winner of the HARDWARE category** at the **BEST Hacking League 2026** hackathon.
> Built in 25 hours, December 5–6, 2026, in Warsaw, Poland.

In a crisis such as an armed conflict, a natural disaster or a long blackout, the cellular network, the internet and
grid power stop working. GPS may be jammed or spoofed, so a phone can no longer show the way.
At that point people need answers to two questions: **where is the nearest shelter** and **what hazards lie on the way there**.

**ONYKS** is a distributed system of devices that talk over **LoRa 433 MHz** radio, with no infrastructure at all:

- **Shelters (transmitters)**: stationary ESP32 boards with a LoRa module and an OLED screen. About every 5 s each one
  broadcasts its ID, its position and a list of nearby hazards (fire, gas, flooding, collapsed tunnel).
- **User receiver**: a handheld, battery-powered device with a 2.9" e-paper display, offline maps on an SD card,
  GPS, a barometer and a LoRa receiver. It draws the shelters, the hazards, your position and the direction to your
  destination on the map. **When GPS is jammed or spoofed, it works out your position from the signal strength (RSSI)
  of at least three shelters.**

## Photos

| User receiver | Shelter (transmitter) |
|:---:|:---:|
| <img src="docs/figures/zdjecie_odbiornik.jpg" alt="ONYKS receiver" width="360"> | <img src="docs/figures/zdjecie_bunkier.jpg" alt="Shelter transmitter" width="360"> |

### Receiver screens

| Navigation: shelters B1–B3, hazards, destination and barometer | Spoofed GPS, position from LoRa trilateration |
|:---:|:---:|
| <img src="docs/figures/screen_nav.png" alt="Navigation screen" width="400"> | <img src="docs/figures/screen_nav_gps_suspect.png" alt="GPS jammed" width="400"> |
| **Terrain map (contour lines)** | **Menu** |
| <img src="docs/figures/screen_terrain.png" alt="Terrain map" width="400"> | <img src="docs/figures/screen_menu.png" alt="Menu" width="400"> |

### Enclosures (CAD, 3D printed)

| Receiver | Shelter |
|:---:|:---:|
| <img src="docs/figures/cad_obudowa_widok.png" alt="Receiver enclosure" width="360"> | <img src="docs/figures/cad_bunkier_widok.png" alt="Shelter enclosure" width="360"> |

## Key features

- **Offline maps**: roads from OpenStreetMap and contour lines from the Copernicus elevation model, several zoom levels,
  panned and zoomed with the rotary encoder.
- **Shelters and hazards** received over LoRa and drawn on the map: `B1`, `B2`… and `OGIEN` (fire), `GAZ` (gas),
  `WODA` (water), `TUNEL` (collapsed tunnel).
- **Three position sources** with automatic fallback: GPS → RSSI trilateration from ≥ 3 shelters → last trusted position.
- **GPS jamming and spoofing detection**: an impossible jump in position, or disagreement with the LoRa position.
- **Barometer**: pressure, altitude, 3-hour trend and a storm warning (`UWAGA: BURZA`).
- **Off-grid operation**: Li-ion battery charged with a **hand crank** (a DC motor used as a generator). The e-paper
  display draws power only when the image changes, and the GPS runs in power-save mode.
- Operated with **one knob and two buttons**, landscape and portrait screen orientation, and **Tetris** for the wait in the shelter.

## How it works

```mermaid
flowchart LR
    B1["Shelter B1<br/>ESP32 + SX1278 + OLED"] -- "LoRa 433 MHz<br/>ID, position, hazards" --> L
    B2["Shelter B2"] -.-> L
    B3["Shelter B3"] -.-> L
    subgraph O["User receiver"]
        L["LoRa RX<br/>SX1278"] --> E["ESP32"]
        G["GPS<br/>NEO-8M"] --> E
        P["Barometer<br/>BMP280"] --> E
        S["SD card<br/>offline maps"] --> E
        I["Encoder +<br/>2 buttons"] --> E
        E --> D["E-paper 2.9&quot;"]
    end
```

1. Each shelter stores its ID, its position and up to 16 hazards in flash memory (set over the serial port).
2. Every ~5 s the shelter broadcasts a short LoRa frame. The receiver only listens, so any number of receivers can be used.
3. The receiver measures the RSSI of every packet and estimates its distance to the shelter from the median of recent readings.
4. Position comes from GPS. When GPS goes silent or "lies", the receiver computes it by trilateration from at least three shelters.

## Hardware

| Receiver | Shelter |
|---|---|
| ESP32 DevKit (ESP32-WROOM-32) | ESP32 DevKit (ESP32-WROOM-32) |
| LoRa SX1278 433 MHz + antenna | LoRa SX1278 433 MHz + antenna |
| 2.9" e-paper 296×128 (SSD1680) | 1.3" OLED SH1106 (I2C) |
| microSD reader (5 V) + FAT32 card | 5 V USB power |
| GPS u-blox NEO-6M/8M | |
| BMP280 barometer | |
| KY-040 encoder + 2 buttons | |
| 3.7 V Li-ion cell, TP4056 charger, 5 V step-up converter, hand-crank generator | |

The full parts list, schematics, enclosure drawings and manufacturing notes are in the technical documentation
(in Polish): [docs/ONYKS_dokumentacja.pdf](docs/ONYKS_dokumentacja.pdf).

## Getting started

### Requirements

- [VS Code](https://code.visualstudio.com/) with the [PlatformIO](https://platformio.org/) extension. The
  `espressif32@6.12.0` platform (ESP-IDF 5.5) and the RadioLib library are downloaded automatically on the first build.
- The USB-UART driver for your board (CP210x or CH340).
- Python 3.10+ (only for generating maps).

### 1. Maps for the SD card

```bash
cd generate_nav_and_terrain
pip install -r requirements.txt

# Warsaw, roads downloaded from the Overpass API, zoom 14
python maps.py generate --area warsaw --out sdcard

# or several zoom levels from an .osm.pbf file (e.g. a region from https://download.geofabrik.de/europe/poland.html)
python maps.py generate --area warsaw --pbf mazowieckie-latest.osm.pbf --zoom 12 13 14 15

# preview a single screen without the device
python maps.py preview --dir sdcard --lat 52.2297 --lon 21.0122
```

Copy the `terrain_zN.bin` and `roads_zN.bin` files from `sdcard/` to the **root directory** of a microSD card (FAT32).

### 2. Shelters (transmitters): 3 or more boards

```bash
cd esp_bunker_beacon
pio run -t upload        # build and flash
pio device monitor       # console, 115200 baud
```

In each board's console set a **different ID** and that board's position. The shelters must not stand in a single
line, or trilateration will not work:

```
id 2
pos 52.2165 21.0150
add OGIEN 120 -35        # fire 120 m east and 35 m south of the shelter
status
```

All commands are described in [esp_bunker_beacon/README.md](esp_bunker_beacon/README.md) (in Polish).
**Connect the antenna before powering on**, because transmitting without it can damage the SX1278.

### 3. Receiver

```bash
cd esp_remote_device
pio run -t upload
pio device monitor
```

Insert the card with the maps and power the device on. The log should show lines like
`LoRa: bunker N ... RSSI ... -> ~X m`, and squares `B1`, `B2`… should appear on the map. With at least 3 shelters
the map shows `LORA: POZYCJA Z 3` (position from 3 shelters). The main settings (GPS simulation, LoRa, barometer,
start position) are at the top of `esp_remote_device/src/main.cpp`.

**Distance calibration:** stand 1 m from a shelter and put the RSSI from the log into `LORA_RSSI_AT_1M`. Then, at a
known distance (e.g. 50 m), tune `LORA_PATH_LOSS_N` until the distance estimated in the log matches.

**Common problems:**
- PlatformIO cannot find the port: add `upload_port = COMx` to `platformio.ini`.
- Flashing hangs on *Connecting...*: hold the BOOT button.
- *Wrong boot mode*: disconnect the wire from GPIO2 to the GPS while flashing.
- More fixes are in the "Budowanie, narzędzia i diagnostyka" (build, tools and diagnostics) chapter of the documentation.

### Without a board: screen simulator

`tests/ui_sim` compiles the real user-interface code on a PC and saves each screen as an image
(the build command is in the header of [tests/ui_sim/ui_sim.cpp](tests/ui_sim/ui_sim.cpp)).

## Repository layout

| Path | Contents |
|---|---|
| [`esp_remote_device/`](esp_remote_device) | receiver firmware: menu, map, GPS, LoRa RX, barometer, Tetris |
| [`esp_bunker_beacon/`](esp_bunker_beacon) | shelter (LoRa transmitter) firmware with a configuration console and OLED screen |
| [`esp_libraries/`](esp_libraries) | our libraries: SSD1680 e-paper driver, map tiles, map markers, GPS NMEA parser, LoRa protocol and trilateration |
| [`generate_nav_and_terrain/`](generate_nav_and_terrain) | `maps.py`, generator of 1-bit maps for the SD card |
| [`modele_3d/`](modele_3d) | enclosure models (FreeCAD, STEP, 3MF) |
| [`docs/`](docs) | technical documentation (LaTeX + PDF, in Polish) |
| [`presentation/`](presentation) | presentation (LaTeX Beamer + PDF, in Polish) |
| [`tests/`](tests) | screen simulator and terrain map prototype |

The firmware is written in C++ on ESP-IDF 5.5 (PlatformIO, `esp32dev` board).

## Authors

Team at the **BEST Hacking League 2026** hackathon (25 h, December 5–6, 2026, Warsaw, Poland), winner of the **HARDWARE** category:

- **Jakub Jastrzębski**
- **Karol Ambroziński**
- **Bartosz Krzemiński**
- **Maciej Załęski**

## Map data

- Roads: © [OpenStreetMap](https://www.openstreetmap.org/copyright) contributors, ODbL license.
- Terrain: Copernicus DEM GLO-30 © DLR e.V. 2010–2014 and Airbus Defence and Space GmbH 2014–2018, provided under the Copernicus programme (EU, ESA).

---

# Receiver technical details

## Pins

Defined in code in `esp_remote_device/include/pins.h` (if you change a pin, update both places).

| GPIO | Device | Signal |
|---|---|---|
| GPIO13 | E-Ink & SD | MOSI (HSPI) |
| GPIO12 | E-Ink & SD | MISO (HSPI) |
| GPIO14 | E-Ink & SD | SCK (HSPI) |
| GPIO4  | E-Ink | CS (HSPI) |
| GPIO33 | E-Ink | DC (data/command) |
| GPIO32 | E-Ink | RST (reset) |
| GPIO34 | E-Ink | Busy |
| GPIO15 | SD | CS (HSPI) |
| GPIO23 | LoRa | MOSI (VSPI) |
| GPIO19 | LoRa | MISO (VSPI) |
| GPIO18 | LoRa | SCK (VSPI) |
| GPIO5  | LoRa | CS (VSPI) |
| GPIO36 | LoRa | DIO0 (VP, input only) |
| –      | LoRa | RST not connected (internal pull-up in the SX1278) |
| GPIO21 | BMP280 barometer | SDA (I2C, address 0x76 / 0x77) |
| GPIO22 | BMP280 barometer | SCL |
| GPIO35 | GPS | ESP RX ← GPS TX (UART2) |
| GPIO2  | GPS | ESP TX → GPS RX (UART2), used for power saving (Power Save mode, module sleep) |
| GPIO27 | Encoder | A (CLK) |
| GPIO26 | Encoder | B (DT) |
| GPIO25 | Encoder | SW (push button) |
| GPIO16 | Button 1 | GPIO (to GND), BACK / menu |
| GPIO17 | Button 2 | GPIO (to GND), ACTION |

### Notes

- **HSPI** (`SPI2_HOST`) is shared by the e-ink display and the SD card, each with its own CS. **VSPI** (`SPI3_HOST`) is used by LoRa only.
- **GPIO12** (SD card MISO) is a strapping pin: it must be low at power-on, otherwise the ESP32 sets the flash voltage
  to 1.8 V and may fail to boot. If the board does not boot with the card connected, run
  `espefuse.py --port COMx set_flash_voltage 3.3V` (once; this is irreversible).
- **GPS is on UART2 (RX = GPIO35)**, not on GPIO1/GPIO3: those are UART0, used for the USB console and flashing.
  On UART0 the GPS switched the console to 9600 baud (the log turned into garbage) and had to be unplugged for
  flashing. GPIO35 is input only, which is fine for RX.
- **GPIO2** (TX to the GPS) is a strapping pin: it must be low when flashing starts. If flashing ends with
  "Wrong boot mode", disconnect this wire while flashing. The GPS works without it, just without power saving
  (`PIN_GPS_TX -1` in `pins.h`).
- **GPS power saving** (`GPS_POWER_SAVE 1` in `main.cpp`): when turned on, the module is put into Power Save mode
  (u-blox, ~3–4× less current once it has a fix) and sends only RMC + GGA. When the GPS tile is switched off
  (or, with `SIM_GPS 2`, after the first fix) the module goes to sleep (backup mode, tens of µA) and remembers the
  satellites, so the next fix is fast.
- **GPIO34** is input only, which is fine for BUSY.
- GPIO5 and GPIO15 are strapping pins too, but as CS lines (high when idle) they cause no trouble.
- **Buttons** (GPIO16, GPIO17, encoder SW) pull the pin to GND; the pull-up to 3.3 V is internal.
  GPIO16/17 are free on the ESP32-WROOM module (on a WROVER they are used by PSRAM).

## Menu and controls

After start-up the menu shows these tiles: **NAWIGACJA** (navigation: roads + destination), **TEREN** (terrain:
contour lines) / **TETRIS**, **GPS ON/OFF** and **EKRAN** (screen orientation). Each click on EKRAN cycles
**POZIOMO → PIONOWO → POZIOMO 180 → PIONOWO 180** (landscape → portrait → landscape 180° → portrait 180°).
In portrait the screen is 128×296 and every view (menu, maps, options, Tetris) is laid out in a single column.
The setting is saved in flash and survives a restart.

Everything can be done with the encoder alone; the buttons are shortcuts.

| Control | Menu | Navigation / Terrain | Tetris |
|---|---|---|---|
| Turn encoder | select tile | pan the map | move piece left / right |
| Click encoder | open / toggle GPS, EKRAN | **OPTIONS tiles** | rotate piece |
| Hold encoder (0.7 s) | – | **OPTIONS tiles** | **PAUSE** (tiles) |
| Button 1 (GPIO16) | – | back to menu | back to menu (game waits) |
| Button 2 (GPIO17) | open / toggle GPS | **my position** (when GPS is on) | drop piece |

Options tiles (turn = select, click = OK, hold = close, button 1 = menu):
- map: `WROC DO MAPY` (back to map) · `MOJA POZYCJA` (my position, when GPS is on) · `ENKODER POZIOMO/PIONOWO/ZOOM`
  (encoder: horizontal/vertical/zoom) · `MENU WYJSCIE` (exit to menu)
- Tetris (paused, the game is frozen): `GRAJ DALEJ` (resume) · `NOWA GRA` (new game) · `MENU WYJSCIE` (exit to menu);
  after game over these appear automatically: `NOWA GRA` · `MENU`

- On the maps your position is a **dot**, shown as an **arrow** pointing in the direction of travel when GPS has a
  fix and you are moving (> 1.5 km/h). Without GPS the position is the last fix or the start point
  (`POS_LAT/POS_LON` in `src/main.cpp`).
- With GPS on, the map follows your position; after you pan it manually, the hint `B2: MOJA POZYCJA` (button 2: my position) appears.
- The menu, Tetris and map panning use fast partial refresh (~0.5 s). Every 25 refreshes and on every screen change
  a full refresh (~2–3 s) clears the "ghosting". If partial refresh looks bad on your display, set
  `USE_PARTIAL_REFRESH 0` in `src/main.cpp`.
- Screen preview on a PC (no board needed): `tests/ui_sim` (described in `ui_sim.cpp`).
- **Zoom**: the `ENKODER` tile switches what turning the encoder does on the map: pan horizontally → vertically → **ZOOM**
  (right = closer, left = farther). Zoom levels are the `terrain_zN.bin` / `roads_zN.bin` files on the card
  (detected at start-up, logged as `zoom N: ...`). ZOOM mode is available when the card holds at least 2 levels:
  `python maps.py generate --area warsaw --pbf mazowieckie-261204.osm.pbf --zoom 12 13 14 15`
  (z15 is ~4× larger than z14). The code uses levels 12–15 (`MIN_ZOOM` / `MAX_ZOOM`) and ignores other files on the
  card. The current level is shown on the map: `ENK: ... Z14`.
- **LoRa shelters** (`USE_LORA 1` in `src/main.cpp`, library `esp_libraries/lora/bunker_lora`): this device only
  **receives** (RX) shelter beacons. The transmitters are separate devices that use the same library
  (`bunker::buildFrame` + `bunker::Radio::transmit`, 433 MHz, SF9). On the map: shelters (square + `B1`, `B2`...),
  their hazards (cross + `TUNEL` / `WODA` / `OGIEN` / `GAZ`), and, with fewer than 3 shelters, circles of estimated
  distance. With ≥ 3 shelters, RSSI trilateration gives your position when GPS has no fix (`LORA: POZYCJA`).
  Distance model to calibrate: `LORA_RSSI_AT_1M`, `LORA_PATH_LOSS_N` (the RSSI and estimated distance of every packet
  are logged: `LoRa: bunker N ... RSSI ... -> ~X m`).
- **GPS simulation** (`SIM_GPS` in `src/main.cpp`: 0 = real GPS, 1 = simulation from `POS_LAT/POS_LON`,
  2 = start from the first real fix, then simulate): the GPS ON tile starts a fake position instead of the UART.
  It starts at `POS_LAT/POS_LON` and every `SIM_GPS_PERIOD_MS` (3 s) moves by `SIM_GPS_STEP_M` (30 m) towards
  `SIM_GPS_HEADING` (315° = towards the destination), optionally turning by `SIM_GPS_TURN_DEG`.
  The default is `SIM_GPS 0` (real GPS), and GPS is on from start-up (`GPS_ON_AT_START 1`).
- **BMP280 barometer** (`USE_BARO 1` in `src/main.cpp`): the map shows pressure and altitude (`1008 HPA 112 m`); after
  an hour it also shows the 3-hour trend (`SPADA 3.4/3H` falling, `ROSNIE ...` rising, `CISN. STALE` steady). A drop of
  ≥ 3 hPa in 3 h shows `UWAGA: BURZA` (storm warning). Altitude is based on the standard atmosphere; it is more
  accurate after you enter today's sea-level pressure in `SEA_LEVEL_HPA`. Logged every 10 s:
  `baro: ... hPa, ... C, altitude ... m, trend ...`. The device works normally without a barometer.
- **Receiver power**: Li-ion battery → charging module → 5 V step-up converter (the SD reader needs 5 V).
- **Position source** (in order): GPS → LoRa trilateration (≥ 3 shelters) → last trusted position.
  A GPS fix expires after `GPS_FIX_TIMEOUT_MS` (5 s) without a valid RMC sentence (module silent or jammed).
- **GPS jamming / spoofing**: a GPS fix is treated as untrusted (`GPS ZAKLOCONY`, "GPS jammed", on the map and the
  GPS tile; `GPS SUSPECTED` in the log) when:
  - it differs from the LoRa trilateration position by more than `GPS_LORA_MAX_DIFF_M` (300 m), or
  - the position "jumped" faster than `GPS_MAX_SPEED_MS` (70 m/s); the fix then stays untrusted for `GPS_SUSPECT_HOLD_MS` (30 s).

  An untrusted GPS provides neither position nor heading arrow, and the map uses LoRa instead. Jamming (no fix) is
  handled by the normal fallback to LoRa; `GPS UTRACONY` ("GPS lost") means there was a fix and it disappeared.
  Logged every 10 s: satellites, GGA fix quality, HDOP.

## System: transmitters (shelters) + receiver

| Folder | Device |
|---|---|
| `esp_remote_device` | user receiver: e-ink, map, GPS, LoRa RX |
| `esp_bunker_beacon` | shelter transmitter: LoRa TX with ID, position and hazards (described in `esp_bunker_beacon/README.md`) |

Shared protocol and radio code: `esp_libraries/lora/bunker_lora`.

Instructions for running the whole system are in [Getting started](#getting-started).
