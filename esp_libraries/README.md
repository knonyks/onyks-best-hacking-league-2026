# esp_libraries – ESP-IDF libraries (PlatformIO)

| Folder | Library | Does |
|---|---|---|
| `map/tiles` | `onyks-map-tiles` | loads the map image (terrain and/or roads from `maps.py`) for a latitude/longitude |
| `map/cursor` | `onyks-map-cursor` | draws the position cursor, markers, compass arrow and text on that image |
| `display/epd_ssd1680` | `onyks-epd-ssd1680` | driver for the 2.9" 296×128 E-Paper (SSD1680) |
| `gps/gps_nmea` | `onyks-gps-nmea` | GPS (NEO-8M) NMEA parser + UART reader, u-blox power saving |
| `lora/bunker_lora` | `onyks-bunker-lora` | Bunkier LoRa: beacon frame protocol, RSSI trilateration (`bunker_proto`, PC-testable) and SX1278 radio via RadioLib 8 (`bunker_radio`) |

Each library has `library.json` (PlatformIO) and `CMakeLists.txt` (plain ESP-IDF component).
The libraries take pins as parameters – the pins live in your project, not here.

## Importing in a PlatformIO project (framework = espidf)

Project next to this folder:

```
onyks-B-L-2026/
├── esp_libraries/        <- this folder
└── my_project/
    ├── platformio.ini
    ├── CMakeLists.txt
    ├── sdkconfig.defaults
    └── src/
        ├── CMakeLists.txt
        └── main.cpp
```

**platformio.ini**

```ini
[env:esp32s3]
platform = espressif32
board = esp32-s3-devkitc-1
framework = espidf
monitor_speed = 115200
board_upload.flash_size = 8MB

lib_extra_dirs =
    ../esp_libraries/map
    ../esp_libraries/display
    ../esp_libraries/gps
    ../esp_libraries/lora
lib_deps =
    jgromes/RadioLib@^8.0.0      ; only for lora/bunker_lora
```

**CMakeLists.txt** (project root – standard for PlatformIO + ESP-IDF)

```cmake
cmake_minimum_required(VERSION 3.16.0)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(my_project)
```

**src/CMakeLists.txt**

```cmake
FILE(GLOB_RECURSE app_sources ${CMAKE_SOURCE_DIR}/src/*.*)
idf_component_register(SRCS ${app_sources})
```

**sdkconfig.defaults** – required: long file names on the SD card (`terrain_z14.bin` is not an 8.3 name)

```
CONFIG_FATFS_LFN_HEAP=y
CONFIG_FATFS_MAX_LFN=255
CONFIG_ESP_MAIN_TASK_STACK_SIZE=8192
# ESP32-S3 N8R8 (8 MB octal PSRAM):
CONFIG_SPIRAM=y
CONFIG_SPIRAM_MODE_OCT=y
```

If `sdkconfig.esp32s3` already exists from an earlier build, delete it so the defaults are applied.

## Example src/main.cpp

```cpp
#include <stdlib.h>
#include "driver/sdspi_host.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

#include "map_tiles.h"
#include "map_cursor.h"
#include "epd_ssd1680.h"
#include "gps_nmea.h"

// ---- pins (your board) ----
#define PIN_SD_SCK   12
#define PIN_SD_MISO  13
#define PIN_SD_MOSI  11
#define PIN_SD_CS    10
#define PIN_EPD_SCK  15
#define PIN_EPD_MOSI 16
#define PIN_EPD_CS   4
#define PIN_EPD_DC   5
#define PIN_EPD_RST  6
#define PIN_EPD_BUSY 7
#define PIN_GPS_RX   17   // ESP RX <- GPS TX
#define PIN_GPS_TX   18   // ESP TX -> GPS RX

static const char* TAG = "nav";
static bhlmap::MapImage mapImage(epd::WIDTH, epd::HEIGHT);
static bhlmap::MapCursor cursor(mapImage);
static epd::Ssd1680 display;
static gps::Uart gpsUart;

static bool mountSd() {
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = SPI2_HOST;
  spi_bus_config_t bus = {};
  bus.mosi_io_num = PIN_SD_MOSI;
  bus.miso_io_num = PIN_SD_MISO;
  bus.sclk_io_num = PIN_SD_SCK;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = 4096;
  if (spi_bus_initialize(SPI2_HOST, &bus, SDSPI_DEFAULT_DMA) != ESP_OK) return false;
  sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
  slot.gpio_cs = (gpio_num_t)PIN_SD_CS;
  slot.host_id = SPI2_HOST;
  esp_vfs_fat_sdmmc_mount_config_t mount = {};
  mount.max_files = 4;
  mount.allocation_unit_size = 16 * 1024;
  sdmmc_card_t* card;
  return esp_vfs_fat_sdspi_mount("/sdcard", &host, &slot, &mount, &card) == ESP_OK;
}

extern "C" void app_main(void) {
  if (!mountSd()) ESP_LOGE(TAG, "SD card not mounted");
  bhlmap::Status st = mapImage.begin("/sdcard/terrain_z14.bin", "/sdcard/roads_z14.bin");
  ESP_LOGI(TAG, "map: %s", bhlmap::statusText(st));
  mapImage.setLayers(bhlmap::TERRAIN | bhlmap::ROADS);

  epd::Pins pins = {PIN_EPD_SCK, PIN_EPD_MOSI, PIN_EPD_CS, PIN_EPD_DC, PIN_EPD_RST, PIN_EPD_BUSY, SPI3_HOST};
  ESP_ERROR_CHECK(display.begin(pins));
  ESP_ERROR_CHECK(gpsUart.begin(UART_NUM_1, PIN_GPS_RX, PIN_GPS_TX, 9600));

  double lat = 52.2297, lon = 21.0122;          // until the GPS has a fix
  double targetLat = 52.2319, targetLon = 21.0067;
  gps::Fix fix;
  int64_t lastDraw = -60000000;

  while (true) {
    gpsUart.poll(fix);
    if (fix.valid) { lat = fix.lat; lon = fix.lon; }

    if (esp_timer_get_time() - lastDraw > 30000000) {        // every 30 s
      mapImage.load(lat, lon);                                                 // 1) map
      cursor.drawDirectionArrow(mapImage.width() - 18, 18, 12,
                                bhlmap::geo::bearing(lat, lon, targetLat, targetLon));   // 2) compass
      cursor.drawMarker(targetLat, targetLon, bhlmap::MarkerStyle::Flag);      // 3) target
      cursor.draw(lat, lon, fix.valid && fix.speedKmh > 1.5f ? fix.courseDeg : -1);  // 4) you
      char txt[24];
      snprintf(txt, sizeof(txt), "%d m", (int)bhlmap::geo::distance(lat, lon, targetLat, targetLon));
      cursor.text(3, mapImage.height() - 10, txt);                             // 5) distance
      display.show(mapImage.buffer());                                         // 6) to the screen
      lastDraw = esp_timer_get_time();
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}
```

## SD card

FAT32, in the root: `terrain_z14.bin` and `roads_z14.bin` (from the `sdcard` folder made by `maps.py`).

## API summary

**map_tiles** – `bhlmap::MapImage img(296, 128)`

| | |
|---|---|
| `begin(terrainPath, roadsPath)` | opens the files (`nullptr` = no layer); `Ok` if at least one opened |
| `setLayers(bhlmap::TERRAIN \| bhlmap::ROADS)` | which layers to draw |
| `load(lat, lon)` / `loadAt(lat, lon, sx, sy)` | loads the image around the point |
| `buffer()`, `width()`, `height()` | 1 bit/pixel, rows, MSB = left, bit 1 = black |
| `toScreen()`, `toLatLon()`, `layerStatus()` | conversions / diagnostics |
| `bhlmap::geo::distance()`, `bearing()`, `metersPerPixel()` | geo helpers |

**map_cursor** – `bhlmap::MapCursor cursor(img)`

| | |
|---|---|
| `draw(lat, lon [, headingDeg])` | position: dot, or arrow when the heading is given |
| `drawMarker(lat, lon, MarkerStyle::Square / Cross / Flag)` | extra points |
| `drawDirectionArrow(x, y, r, bearingDeg)` | compass arrow |
| `text(x, y, "text" [, scale])` | built-in 5×7 font |
| `setStyle()`, `setSize()`, `setEdgeIndicator()` | appearance |

**epd_ssd1680** – `epd::Ssd1680 display`: `begin(pins [, rotate180])`, `show(image)` (full refresh ~2–3 s, then the panel sleeps).

**gps_nmea** – `gps::Uart gpsUart`: `begin(UART_NUM_1, rx, tx, 9600)`, `poll(fix)`;
`gps::Fix`: `valid`, `lat`, `lon`, `speedKmh`, `courseDeg`, `satellites`.

## Using with plain ESP-IDF (idf.py, without PlatformIO)

In the project's top `CMakeLists.txt`, before `project()`:

```cmake
set(EXTRA_COMPONENT_DIRS ../esp_libraries/map ../esp_libraries/display ../esp_libraries/gps)
```

Component names are the folder names: `tiles`, `cursor`, `epd_ssd1680`, `gps_nmea`
(e.g. `REQUIRES tiles cursor epd_ssd1680 gps_nmea` in your `idf_component_register`).
