// esp_remote_device - start menu (tiles) on the 2.9" E-Paper, controlled by the encoder and 2 buttons:
//   NAWIGACJA (roads + target) | TEREN (contour lines) | TETRIS | GPS ON/OFF
// Screens and controls: src/app.h. Encoder/buttons: src/input.cpp. Tetris: src/tetris.cpp.
// The screens can be previewed on a PC: tests/ui_sim.
//
// Libraries from ../esp_libraries (platformio.ini -> lib_extra_dirs):
//   map_tiles   - loads the map image for a latitude/longitude from the SD card
//   map_cursor  - draws the cursor / markers / text on that image
//   epd_ssd1680 - E-Paper driver (full + partial refresh)
//   gps_nmea    - GPS (switched on/off from the menu)
//
// SD card (FAT32), in the root: terrain_z14.bin and roads_z14.bin
// (from generate_nav_and_terrain/sdcard, made by maps.py).
//
// Every start-up step is logged as "[n/5] ... OK / FAILED" with its time, so the serial
// monitor shows exactly where it stops. After start-up every key and a heartbeat (every 10 s) are logged.

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

#include "app.h"
#include "baro_bmp280.h"
#include "boot_logo.h"   // generated: tools/gen_boot_logo.py
#include "bunker_proto.h"
#include "bunker_radio.h"
#include "epd_ssd1680.h"
#include "gps_nmea.h"
#include "map_cursor.h"
#include "map_tiles.h"

#include "input.h"
#include "pins.h"   // all pins: include/pins.h
#include "sd_probe.h"

// ---------------------------------------------------------------- settings
// GPS: UART2, RX = GPIO35 (see include/pins.h). Switched on/off from the menu (GPS tile).
#define GPS_BAUD 9600            // usual for u-blox / ATGM; with GPS_AUTOBAUD other rates are tried too
#define GPS_AUTOBAUD 1           // at GPS ON: find the rate the module talks at (takes up to ~8 s)
#define GPS_POWER_SAVE 1         // u-blox Power Save Mode after the first fix (needs PIN_GPS_TX, see pins.h)
#define GPS_SLEEP_WHEN_OFF 0     // 1 = module to backup mode when the GPS is switched off. Some modules wake up
                                 //     only after a power cycle - turn on once waking is confirmed to work.
#define GPS_ON_AT_START 1        // GPS tile ON right after start-up (0 = switched on by hand in the menu)
#define GPS_FIX_TIMEOUT_MS 5000  // no valid position for this long = fix lost (module silent / jammed)
// Jamming / spoofing detection (see ui::Config): the GPS fix is distrusted and the position comes from
// the LoRa bunkers when the two differ by more than this, or the GPS jumps faster than GPS_MAX_SPEED_MS.
#define GPS_LORA_MAX_DIFF_M 300.0
#define GPS_MAX_SPEED_MS 70.0    // ~250 km/h
#define GPS_SUSPECT_HOLD_MS 30000
#define POS_LAT 52.217107        // our position until the first GPS fix (Warsaw, Plac Politechniki)
#define POS_LON 21.015304
#define TARGET_LAT 52.2195       // navigation target (flag + compass + distance)
#define TARGET_LON 21.0110
#define NAV_LAYERS bhlmap::ROADS        // NAWIGACJA screen (can be bhlmap::ROADS | bhlmap::TERRAIN)
#define TERRAIN_LAYERS bhlmap::TERRAIN  // TEREN screen
#define SD_MOUNT "/sdcard"
// Map files on the card: terrain_z<zoom>.bin and roads_z<zoom>.bin. Every zoom level found on the card
// can be chosen on the map screens (maps.py --zoom 12 13 14 15 makes several levels at once).
// Only MIN_ZOOM..MAX_ZOOM are used; other files on the card (e.g. *_z16.bin) are ignored.
#define START_ZOOM 14            // zoom at start-up (if its files exist, else the nearest one)
#define MIN_ZOOM 12           // furthest zoom level used
#define MAX_ZOOM 15           // closest zoom level used
#define SD_FREQ_KHZ 10000        // lower to 4000 if the card is not detected
#define SD_REMOUNT_TRIES 3       // after an SD read error
// TEST: 1 = never refresh the E-Ink (screens only in the log). If the map then loads from the SD card
// without errors, the E-Ink refresh (power dip / noise on the shared bus) is what breaks the card.
#define DIAG_NO_DISPLAY_REFRESH 0

// GPS mode:
//   SIM_GPS 0 - real GPS (UART2)
//   SIM_GPS 1 - fully simulated: starts at POS_LAT/POS_LON, no GPS module needed
//   SIM_GPS 2 - TEST: the FIRST position comes from the real GPS, then the module is switched off and
//               every SIM_GPS_PERIOD_MS the position moves SIM_GPS_STEP_M metres from there
// Movement: direction SIM_GPS_HEADING (0 = north, 90 = east), turning by SIM_GPS_TURN_DEG each step.
// Switching the GPS tile off and on again in mode 2 takes a new real position.
#define SIM_GPS 0
#define SIM_GPS_PERIOD_MS 5000
#define SIM_GPS_STEP_M 30.0
#define SIM_GPS_HEADING 315.0    // north-west
#define SIM_GPS_TURN_DEG 0.0     // e.g. 10 = walks in a big circle

// LoRa bunkers (RX only; the beacons are other devices using the same library): shown on the map,
// position from them when GPS has none
#define USE_LORA 1
#define USE_BARO 1               // barometer BMP280 on I2C (pins.h): pressure, altitude, storm warning on the map
#define BARO_READ_MS 2000
#define SEA_LEVEL_HPA 1013.25f   // for the altitude; set today's sea-level pressure for metre accuracy
#define LORA_RSSI_AT_1M (-40.0)  // propagation model - CALIBRATE (RSSI at 1 m [dBm])
#define LORA_PATH_LOSS_N (2.7)   // path loss exponent (2 = open space, 3-4 = buildings / underground)
#define MAX_PARTIALS 15          // full refresh (2.9 s, flashing) after this many fast ones (removes ghosting)
#define USE_PARTIAL_REFRESH 1    // 0 = every change with a full refresh (if partial looks wrong on the panel)
#define ENC_STEPS_PER_DETENT 4   // 2 if one click of the encoder moves two positions
#define ENC_REVERSE 1            // 0/1: swap if the encoder turns the wrong way
#define LOOP_MS 20               // main loop period
#define KEY_BATCH_MS 40          // after a key, wait this long for more (fast encoder turn = one redraw)
#define PANEL_SLEEP_MS 20000     // panel to deep sleep after this long without a change (waking it costs time)
#define APP_STACK 10240
#define BOOT_LOGO 1              // ONYKS logo on the e-paper while the rest starts (0 = straight to the menu)
#define BOOT_LOGO_MIN_MS 1500    // logo stays at least this long after it appeared

static const char* TAG = "main";

static bhlmap::MapImage mapImage(epd::WIDTH, epd::HEIGHT);
static bunker::Radio lora;
static bunker::Tracker loraTracker;
static bool loraOk = false;
static bhlmap::MapCursor cursor(mapImage);
static epd::Ssd1680 display;

static bool sdOk = false, mapOk = false, displayOk = false;

static int msSince(int64_t t0) { return (int)((esp_timer_get_time() - t0) / 1000); }

static const char* resetReasonText(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_EXT: return "external reset pin";
    case ESP_RST_SW: return "software restart (esp_restart)";
    case ESP_RST_PANIC: return "PANIC / exception - the previous run crashed!";
    case ESP_RST_INT_WDT: return "INTERRUPT WATCHDOG - the previous run hung!";
    case ESP_RST_TASK_WDT: return "TASK WATCHDOG - the previous run hung!";
    case ESP_RST_WDT: return "other WATCHDOG";
    case ESP_RST_DEEPSLEEP: return "wake from deep sleep";
    case ESP_RST_BROWNOUT: return "BROWNOUT - supply voltage dropped (weak USB / power for display+SD?)";
    case ESP_RST_SDIO: return "SDIO";
    default: return "unknown";
  }
}

static void logMemory(const char* when) {
  ESP_LOGI(TAG, "memory %s: free heap %u B, min ever %u B, largest DMA block %u B", when,
           (unsigned)esp_get_free_heap_size(), (unsigned)esp_get_minimum_free_heap_size(),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
}

// ---------------------------------------------------------------- [1/5] SPI bus
// The SD card and the E-Ink share HSPI (SPI2_HOST); LoRa has its own VSPI bus.
static bool initSpiBus() {
  ESP_LOGI(TAG, "[1/5] SPI bus HSPI (SPI2_HOST) for SD + E-Ink: MOSI %d, MISO %d, SCK %d ...", PIN_HSPI_MOSI,
           PIN_HSPI_MISO, PIN_HSPI_SCK);
  int64_t t0 = esp_timer_get_time();

  // Keep the other chip selects HIGH so only the SD card listens while it is being set up.
  gpio_config_t cs = {};
  cs.pin_bit_mask = (1ULL << PIN_EPD_CS) | (1ULL << PIN_LORA_CS);
  cs.mode = GPIO_MODE_OUTPUT;
  gpio_config(&cs);
  gpio_set_level((gpio_num_t)PIN_EPD_CS, 1);
  gpio_set_level((gpio_num_t)PIN_LORA_CS, 1);
  ESP_LOGI(TAG, "      E-Ink CS (GPIO%d) and LoRa CS (GPIO%d) held HIGH (deselected)", PIN_EPD_CS, PIN_LORA_CS);

  spi_bus_config_t bus = {};
  bus.mosi_io_num = PIN_HSPI_MOSI;
  bus.miso_io_num = PIN_HSPI_MISO;
  bus.sclk_io_num = PIN_HSPI_SCK;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = 4096;
  esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "[1/5] SPI bus FAILED: %s", esp_err_to_name(err));
    return false;
  }
  ESP_LOGI(TAG, "[1/5] SPI bus OK (%d ms)", msSince(t0));
  return true;
}

// ---------------------------------------------------------------- [2/5] SD card
static void listSdCard() {
  DIR* dir = opendir(SD_MOUNT);
  if (!dir) {
    ESP_LOGE(TAG, "cannot list %s", SD_MOUNT);
    return;
  }
  ESP_LOGI(TAG, "files on the SD card:");
  int n = 0;
  struct dirent* e;
  while ((e = readdir(dir)) != nullptr) {
    char path[300];
    snprintf(path, sizeof(path), "%s/%s", SD_MOUNT, e->d_name);
    struct stat st;
    if (stat(path, &st) == 0)
      ESP_LOGI(TAG, "  %-24s %10ld B%s", e->d_name, (long)st.st_size, S_ISDIR(st.st_mode) ? "  <dir>" : "");
    else
      ESP_LOGI(TAG, "  %s", e->d_name);
    n++;
  }
  closedir(dir);
  if (n == 0) ESP_LOGW(TAG, "  (the card is empty)");
}

static sdmmc_card_t* sdCard = nullptr;

// Mounts the card at SD_MOUNT (used at start-up and by remountSd()).
static esp_err_t sdMount() {
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = SPI2_HOST;
  host.max_freq_khz = SD_FREQ_KHZ;

  sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
  slot.gpio_cs = (gpio_num_t)PIN_SD_CS;
  slot.host_id = SPI2_HOST;

  esp_vfs_fat_sdmmc_mount_config_t mount = {};
  mount.format_if_mount_failed = false;   // never erase the card
  mount.max_files = 4;
  mount.allocation_unit_size = 16 * 1024;

  return esp_vfs_fat_sdspi_mount(SD_MOUNT, &host, &slot, &mount, &sdCard);
}

static bool mountSdCard() {
  ESP_LOGI(TAG, "[2/5] SD card (HSPI): CS %d, %d kHz, mounting at %s ...", PIN_SD_CS, SD_FREQ_KHZ, SD_MOUNT);
  ESP_LOGI(TAG, "      (if nothing follows for a long time: check SD wiring, CS pin and 3.3 V power)");
  int64_t t0 = esp_timer_get_time();

  // SD cards need pull-ups on the data lines; enable the ESP32 internal ones (~45 kOhm) in case
  // the module has none. External 10 kOhm pull-ups to 3.3 V are better if this is not enough.
  gpio_set_pull_mode((gpio_num_t)PIN_HSPI_MISO, GPIO_PULLUP_ONLY);
  gpio_set_pull_mode((gpio_num_t)PIN_HSPI_MOSI, GPIO_PULLUP_ONLY);
  gpio_set_pull_mode((gpio_num_t)PIN_SD_CS, GPIO_PULLUP_ONLY);
  ESP_LOGI(TAG, "      internal pull-ups on MISO %d, MOSI %d, CS %d", PIN_HSPI_MISO, PIN_HSPI_MOSI, PIN_SD_CS);

  // low-level check first: logs raw card answers and a VERDICT line
  sdProbe(SPI2_HOST, PIN_HSPI_MISO, PIN_HSPI_MOSI, PIN_HSPI_SCK, PIN_SD_CS);

  esp_err_t err = sdMount();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "[2/5] SD card FAILED after %d ms: %s", msSince(t0), esp_err_to_name(err));
    if (err == ESP_ERR_TIMEOUT)
      ESP_LOGE(TAG, "      card does not answer at all: CS %d / SCK %d wiring, card inserted, module power",
               PIN_SD_CS, PIN_HSPI_SCK);
    else if (err == ESP_ERR_INVALID_RESPONSE || err == ESP_ERR_INVALID_CRC)
      ESP_LOGE(TAG, "      card answers with garbage: module VCC (5 V for modules with a regulator!), "
                    "MISO %d <-> MOSI %d swapped?, E-Ink disturbing the shared bus?",
               PIN_HSPI_MISO, PIN_HSPI_MOSI);
    else if (err == ESP_FAIL)
      ESP_LOGE(TAG, "      card answers but has no FAT filesystem: format it as FAT32");
    return false;
  }
  ESP_LOGI(TAG, "[2/5] SD card OK (%d ms)", msSince(t0));
  sdmmc_card_print_info(stdout, sdCard);
  listSdCard();
  return true;
}

// ---------------------------------------------------------------- [3/5] map files
static uint8_t zooms[MAX_ZOOM - MIN_ZOOM + 1];   // zoom levels found on the card, ascending
static int zoomCount = 0;
static uint8_t currentZoom = 0;

static void mapPath(char* out, size_t size, const char* layer, int zoom) {
  snprintf(out, size, SD_MOUNT "/%s_z%d.bin", layer, zoom);
}

static bool fileExists(const char* path) {
  struct stat st;
  return stat(path, &st) == 0 && st.st_size > 0;
}

static void scanZooms() {
  zoomCount = 0;
  char t[48], r[48];
  for (int z = MIN_ZOOM; z <= MAX_ZOOM; z++) {
    mapPath(t, sizeof(t), "terrain", z);
    mapPath(r, sizeof(r), "roads", z);
    bool hasT = fileExists(t), hasR = fileExists(r);
    if (!hasT && !hasR) continue;
    zooms[zoomCount++] = (uint8_t)z;
    ESP_LOGI(TAG, "      zoom %d: terrain %s, roads %s", z, hasT ? "yes" : "NO", hasR ? "yes" : "NO");
  }
}

// Opens the map files of one zoom level (used at start-up, when zooming and after an SD remount).
static bhlmap::Status openZoom(uint8_t zoom) {
  char t[48], r[48];
  mapPath(t, sizeof(t), "terrain", zoom);
  mapPath(r, sizeof(r), "roads", zoom);
  int64_t t0 = esp_timer_get_time();
  bhlmap::Status st = mapImage.begin(fileExists(t) ? t : nullptr, fileExists(r) ? r : nullptr);
  if (st == bhlmap::Status::Ok) currentZoom = zoom;
  ESP_LOGI(TAG, "map zoom %u: %s (%d ms) - terrain %s, roads %s", zoom, bhlmap::statusText(st), msSince(t0),
           bhlmap::statusText(mapImage.layerStatus(bhlmap::TERRAIN)),
           bhlmap::statusText(mapImage.layerStatus(bhlmap::ROADS)));
  return st;
}

static bool openMapFiles() {
  ESP_LOGI(TAG, "[3/5] map files: %s/terrain_z*.bin, roads_z*.bin ...", SD_MOUNT);
  int64_t t0 = esp_timer_get_time();
  scanZooms();
  if (zoomCount == 0) {
    ESP_LOGE(TAG, "[3/5] map files FAILED: no terrain_z*.bin / roads_z*.bin on the card");
    ESP_LOGE(TAG, "      copy the .bin files from generate_nav_and_terrain/sdcard to the ROOT of the card");
    return false;
  }
  uint8_t start = zooms[0];   // START_ZOOM or the nearest level on the card
  for (int i = 0; i < zoomCount; i++)
    if (abs(zooms[i] - START_ZOOM) < abs(start - START_ZOOM)) start = zooms[i];
  bhlmap::Status st = openZoom(start);
  if (st != bhlmap::Status::Ok) {
    ESP_LOGE(TAG, "[3/5] map files FAILED: %s", bhlmap::statusText(st));
    return false;
  }
  ESP_LOGI(TAG, "[3/5] map files OK (%d ms), %d zoom level(s), start zoom %u", msSince(t0), zoomCount, currentZoom);
  return true;
}

// ---------------------------------------------------------------- SD recovery
// A map read failed (seen as "sdmmc_read_blocks failed (0x107)" after an E-Ink refresh: the card
// stops answering, e.g. after a supply dip). Mount the card again and reopen the map files;
// the app then loads the map once more. Called from the app (ui::Config::recoverStorage).
static bool remountSd(void*) {
  int64_t t0 = esp_timer_get_time();
  mapImage.begin((const char*)nullptr, (const char*)nullptr);   // close the map files first
  for (int attempt = 1; attempt <= SD_REMOUNT_TRIES; attempt++) {
    ESP_LOGW(TAG, "SD read error - remounting the card (attempt %d/%d) ...", attempt, SD_REMOUNT_TRIES);
    if (sdCard) {
      esp_vfs_fat_sdcard_unmount(SD_MOUNT, sdCard);
      sdCard = nullptr;
    }
    vTaskDelay(pdMS_TO_TICKS(100 * attempt));   // give the card time to settle
    esp_err_t err = sdMount();
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "SD remount FAILED: %s", esp_err_to_name(err));
      sdCard = nullptr;
      continue;
    }
    bhlmap::Status st = openZoom(currentZoom);
    ESP_LOGW(TAG, "SD remounted in %d ms, map files: %s", msSince(t0), bhlmap::statusText(st));
    if (st == bhlmap::Status::Ok) return true;
  }
  ESP_LOGE(TAG, "SD card does not come back (%d ms) - will try again on the next map redraw", msSince(t0));
  return false;
}

// ---------------------------------------------------------------- [4/5] display
static bool initDisplay() {
  ESP_LOGI(TAG, "[4/5] display ...");
  int64_t t0 = esp_timer_get_time();
  epd::Pins pins = {PIN_HSPI_SCK, PIN_HSPI_MOSI, PIN_EPD_CS, PIN_EPD_DC, PIN_EPD_RST, PIN_EPD_BUSY, SPI2_HOST};
  esp_err_t err = display.begin(pins);   // HSPI already set up for the SD card -> only adds the display
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "[4/5] display FAILED: %s", esp_err_to_name(err));
    return false;
  }
  ESP_LOGI(TAG, "[4/5] display OK (%d ms)", msSince(t0));
  return true;
}

// ---------------------------------------------------------------- [5/5] screens
static void refresh(ui::Refresh r) {
  if (!displayOk) {
    ESP_LOGW(TAG, "display not available - image not shown");
    return;
  }
  if (DIAG_NO_DISPLAY_REFRESH) {
    ESP_LOGW(TAG, "DIAG_NO_DISPLAY_REFRESH: %s refresh skipped", r == ui::Refresh::Full ? "full" : "partial");
    return;
  }
  int64_t t0 = esp_timer_get_time();
  bool partial = r == ui::Refresh::Partial && USE_PARTIAL_REFRESH;
  esp_err_t err = partial ? display.showPartial(mapImage.buffer()) : display.show(mapImage.buffer());
  if (err == ESP_OK)
    ESP_LOGI(TAG, "display updated: %s (%d ms)", partial ? "partial" : "FULL", msSince(t0));
  else
    ESP_LOGE(TAG, "display update FAILED: %s", esp_err_to_name(err));
}

static uint32_t nowMs() { return (uint32_t)(esp_timer_get_time() / 1000); }

static const char* screenName(ui::Screen s) {
  switch (s) {
    case ui::Screen::Menu: return "MENU";
    case ui::Screen::Navigation: return "NAWIGACJA";
    case ui::Screen::Terrain: return "TEREN";
    case ui::Screen::Tetris: return "TETRIS";
  }
  return "?";
}

// ---------------------------------------------------------------- settings in flash (NVS)
// Display orientation from the EKRAN tile (ui::ORIENT_*) survives a restart.
static uint8_t loadOrientation() {
  nvs_handle_t h;
  uint8_t v = 0;
  if (nvs_open("ui", NVS_READONLY, &h) == ESP_OK) {
    nvs_get_u8(h, "orient", &v);
    nvs_close(h);
  }
  return v & 3;
}

static void saveOrientation(uint8_t o) {
  nvs_handle_t h;
  esp_err_t err = nvs_open("ui", NVS_READWRITE, &h);
  if (err == ESP_OK) {
    err = nvs_set_u8(h, "orient", o);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
  }
  if (err != ESP_OK) ESP_LOGW(TAG, "cannot save the orientation: %s", esp_err_to_name(err));
}

static const char* orientName(uint8_t o) {
  static const char* const N[4] = {"landscape", "portrait", "landscape 180", "portrait 180"};
  return N[o & 3];
}

static void setPanelOrientation(uint8_t o) {
  display.setPortrait(ui::isPortrait(o));
  display.setRotate180(ui::isRotated180(o));
}

// ---------------------------------------------------------------- boot screen
// Shows the ONYKS logo (boot_logo.h) with a full refresh. Returns the time it appeared, 0 if not shown.
static int64_t showBootLogo(uint8_t orient) {
  if (!BOOT_LOGO || !displayOk || DIAG_NO_DISPLAY_REFRESH) return 0;
  int64_t t0 = esp_timer_get_time();
  const uint8_t* img = ui::isPortrait(orient) ? BOOT_LOGO_PORTRAIT : BOOT_LOGO_LANDSCAPE;
  esp_err_t err = display.show(img);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "boot logo: display update FAILED: %s", esp_err_to_name(err));
    return 0;
  }
  ESP_LOGI(TAG, "boot logo shown (%d ms)", msSince(t0));
  return esp_timer_get_time();
}

// ---------------------------------------------------------------- GPS wiring test
// Before the UART takes the pin: counts level changes on the GPS RX pin for 1 s. The module sends
// NMEA text every second, so a connected GPS gives hundreds of changes; 0 = no signal on this pin.
static void probeGpsPin() {
  gpio_config_t io = {};   // plain input, no pull resistors (GPIO34-39 have none)
  io.pin_bit_mask = 1ULL << PIN_GPS_RX;
  io.mode = GPIO_MODE_INPUT;
  gpio_config(&io);
  int last = gpio_get_level((gpio_num_t)PIN_GPS_RX), changes = 0, high = 0, samples = 0;
  int64_t t0 = esp_timer_get_time();
  while (esp_timer_get_time() - t0 < 1100000) {   // > 1 s: at least one NMEA burst
    int v = gpio_get_level((gpio_num_t)PIN_GPS_RX);
    if (v != last) changes++;
    last = v;
    high += v;
    samples++;
    if ((samples & 0x3FFF) == 0) vTaskDelay(1);   // let the idle task run (watchdog)
  }
  int highPct = samples ? high * 100 / samples : 0;
  if (changes > 20)
    ESP_LOGI(TAG, "GPS pin test: GPIO%d OK - %d level changes in 1.1 s (signal from the GPS arrives)", PIN_GPS_RX,
             changes);
  else if (highPct > 95)   // steady HIGH: a line is connected (UART idle = HIGH) but nothing is sent
    ESP_LOGE(TAG, "GPS pin test: GPIO%d is HIGH all the time, no data. Either the wire goes to the GPS *RX* "
                  "(swap the two wires: GPS TX -> D%d, GPS RX -> D%d), or the module is silent (asleep: "
                  "unplug its power for a moment)",
             PIN_GPS_RX, PIN_GPS_RX, PIN_GPS_TX);
  else
    ESP_LOGE(TAG, "GPS pin test: GPIO%d has NO signal (%d changes, HIGH %d%% of the time). Check: GPS TX -> "
                  "pin D%d, common GND of GPS and ESP, GPS power (VCC 3.3-5 V, its LED on). If the module was put "
                  "to sleep before, unplug its power for a moment",
             PIN_GPS_RX, changes, highPct, PIN_GPS_RX);
}

// ---------------------------------------------------------------- simulated GPS
struct SimGps {
  bool running = false;
  bool seeded = SIM_GPS == 1;            // has a start position (mode 2: waits for the real GPS)
  double lat = POS_LAT, lon = POS_LON;   // kept when switched off and on again
  double heading = SIM_GPS_HEADING;
  uint32_t lastStep = 0;
  bool first = true;

  // Start point = a real GPS fix (mode 2).
  void seed(const gps::Fix& real, uint32_t now) {
    lat = real.lat;
    lon = real.lon;
    seeded = true;
    first = true;
    ESP_LOGW(TAG, "SIM GPS: start from the real GPS position %.6f %.6f (%d sats), now moving %.0f m every %d ms",
             lat, lon, real.satellites, SIM_GPS_STEP_M, SIM_GPS_PERIOD_MS);
    (void)now;
  }

  // Fills a fake fix; true when the position changed (first call and then every SIM_GPS_PERIOD_MS).
  bool update(uint32_t now, gps::Fix& fix) {
    if (!first && now - lastStep < SIM_GPS_PERIOD_MS) return false;
    if (!first) {
      const double R = 6371000.0, DEG = 3.14159265358979 / 180.0;
      lat += SIM_GPS_STEP_M * cos(heading * DEG) / R / DEG;
      lon += SIM_GPS_STEP_M * sin(heading * DEG) / (R * cos(lat * DEG)) / DEG;
      heading = fmod(heading + SIM_GPS_TURN_DEG + 360.0, 360.0);
    }
    first = false;
    lastStep = now;
    fix.valid = true;
    fix.lat = lat;
    fix.lon = lon;
    fix.speedKmh = (float)(SIM_GPS_STEP_M / (SIM_GPS_PERIOD_MS / 1000.0) * 3.6);
    fix.courseDeg = (float)heading;
    fix.satellites = 8;
    fix.updates++;
    ESP_LOGI(TAG, "SIM GPS: %.6f %.6f, heading %.0f deg, %.1f km/h", lat, lon, heading, fix.speedKmh);
    return true;
  }
};

// ---------------------------------------------------------------- main task
static void appTask(void*) {
  int64_t tStart = esp_timer_get_time();

  // Display first (right after the bus), so the boot logo is on the screen while the rest starts.
  // The full refresh of the logo blocks until it is done, so it never overlaps the SD card start.
  bool busOk = initSpiBus();
  displayOk = initDisplay();
  uint8_t orient = loadOrientation();
  setPanelOrientation(orient);
  ESP_LOGI(TAG, "display orientation: %s", orientName(orient));
  int64_t logoShownAt = showBootLogo(orient);

  sdOk = busOk && mountSdCard();
  mapOk = sdOk && openMapFiles();
  if (!mapOk) mapImage.begin((const char*)nullptr, (const char*)nullptr);   // only allocates the image buffer

  input::Config in;
  in.encA = PIN_ENC_A;
  in.encB = PIN_ENC_B;
  in.encSw = PIN_ENC_SW;
  in.button1 = PIN_BUTTON_1;
  in.button2 = PIN_BUTTON_2;
  in.stepsPerDetent = ENC_STEPS_PER_DETENT;
  in.reverse = ENC_REVERSE;
  esp_err_t err = input::begin(in);
  if (err != ESP_OK) ESP_LOGE(TAG, "input (encoder/buttons) FAILED: %s", esp_err_to_name(err));
#if USE_LORA
  {
    bunker::RadioPins lp = {PIN_VSPI_SCK, PIN_VSPI_MISO, PIN_VSPI_MOSI, PIN_LORA_CS,
                            PIN_LORA_DIO0, PIN_LORA_RST, LORA_SPI_HOST};
    loraOk = lora.begin(lp) == 0;
    if (loraOk) loraOk = lora.startReceive() == 0;
    loraTracker.model.rssiAt1m = LORA_RSSI_AT_1M;
    loraTracker.model.pathLossN = LORA_PATH_LOSS_N;
    ESP_LOGI(TAG, "LoRa receiver: %s", loraOk ? "listening" : "FAILED - bunkers not shown");
  }
#endif
#if USE_BARO
  static Bmp280 baro;
  bool baroOk = baro.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  ESP_LOGI(TAG, "barometer: %s", baroOk ? "OK" : "NOT FOUND - no pressure / altitude on the map");
  static PressureTrend baroTrend;
  ui::BaroState baroState;
  uint32_t lastBaroMs = 0;
#endif
  logMemory("after init");

  ui::Config cfg;
  cfg.homeLat = POS_LAT;
  cfg.homeLon = POS_LON;
  cfg.hasTarget = true;
  cfg.targetLat = TARGET_LAT;
  cfg.targetLon = TARGET_LON;
  cfg.navLayers = NAV_LAYERS;
  cfg.terrainLayers = TERRAIN_LAYERS;
  cfg.sdOk = sdOk;
  cfg.maxPartials = MAX_PARTIALS;
  cfg.lora = loraOk ? &loraTracker : nullptr;
  cfg.gpsOnAtStart = GPS_ON_AT_START;
  cfg.gpsLoraMaxDiffM = GPS_LORA_MAX_DIFF_M;
  cfg.gpsMaxSpeedMs = GPS_MAX_SPEED_MS;
  cfg.gpsSuspectHoldMs = GPS_SUSPECT_HOLD_MS;
#if SIM_GPS
  cfg.gpsOnAtStart = true;   // simulated position runs from the start
  cfg.gpsRedrawPx = 1;       // redraw on every simulated step (every SIM_GPS_PERIOD_MS)
  if (SIM_GPS == 2) ESP_LOGW(TAG, "SIM_GPS 2: waiting for the first real GPS fix, then simulated movement");
#endif
  cfg.mapOk = mapOk;
  cfg.orientation = orient;
  cfg.recoverStorage = remountSd;   // SD read error on a map screen -> remount and try again
  for (int i = 0; i < zoomCount; i++) cfg.zooms[i] = zooms[i];
  cfg.zoomCount = zoomCount;
  cfg.setZoom = [](void*, uint8_t z) { return openZoom(z) == bhlmap::Status::Ok; };
  static ui::App app(mapImage, cursor, cfg);
  app.begin(nowMs(), esp_random());
  if (logoShownAt) {   // keep the logo visible for at least BOOT_LOGO_MIN_MS
    int left = BOOT_LOGO_MIN_MS - msSince(logoShownAt);
    if (left > 0) vTaskDelay(pdMS_TO_TICKS(left));
  }
  refresh(app.render());   // menu

  ESP_LOGI(TAG, "=== start-up done in %d ms: SD %s, map %s, display %s ===", msSince(tStart),
           sdOk ? "OK" : "FAILED", mapOk ? "OK" : "FAILED", displayOk ? "OK" : "FAILED");
  logMemory("after first screen");

  gps::Uart gpsUart;
  gps::Fix fix;
#if SIM_GPS
  SimGps simGps;
#endif
  uint32_t lastRefresh = nowMs();
  int64_t lastBeat = esp_timer_get_time();
  uint32_t lastFixUpdates = 0, lastFixMs = 0;   // for GPS_FIX_TIMEOUT_MS
  bool loggedSuspect = false;
  ui::PosSource loggedSource = app.positionSource();

  while (true) {
    // 1) keys (all that are waiting, so a fast turn of the encoder gives one redraw)
    ui::Key key;
    if (input::get(key, pdMS_TO_TICKS(LOOP_MS))) {
      do {
        ESP_LOGI(TAG, "key %s on %s", ui::keyName(key), screenName(app.screen()));
        app.onKey(key, nowMs());
      } while (input::get(key, pdMS_TO_TICKS(KEY_BATCH_MS)));
    }

    // 2) GPS switched on/off from the menu tile
    bool fixChanged = false;
#if SIM_GPS
    if (app.gpsEnabled() != simGps.running) {
      simGps.running = app.gpsEnabled();
      simGps.first = true;
      if (SIM_GPS == 2) simGps.seeded = false;   // take a fresh real position after GPS ON
      fix = gps::Fix();
      ESP_LOGW(TAG, "SIMULATED GPS %s (SIM_GPS %d: %.0f m every %d ms%s)", simGps.running ? "ON" : "OFF", SIM_GPS,
               SIM_GPS_STEP_M, SIM_GPS_PERIOD_MS, SIM_GPS == 2 ? ", start = first real fix" : "");
    }
    bool needUart = SIM_GPS == 2 && simGps.running && !simGps.seeded;   // mode 2: waiting for the real fix
#else
    bool needUart = app.gpsEnabled();
#endif
    if (needUart && !gpsUart.running()) {
      ESP_LOGW(TAG, "GPS ON: UART%d RX %d / TX %d (GPS TX -> ESP RX %d)",
               (int)GPS_UART, PIN_GPS_RX, PIN_GPS_TX, PIN_GPS_RX);
      fix = gps::Fix();
      probeGpsPin();
      bool uartOk = gpsUart.begin(GPS_UART, PIN_GPS_RX, PIN_GPS_TX, GPS_BAUD) == ESP_OK;
      if (uartOk && GPS_AUTOBAUD) {
        static const int RATES[] = {GPS_BAUD, 9600, 38400, 115200, 57600, 4800, 19200};
        int found = gpsUart.autoBaud(fix, RATES, sizeof(RATES) / sizeof(RATES[0]));
        if (found) ESP_LOGW(TAG, "GPS talks at %d baud", found);
        else ESP_LOGE(TAG, "GPS: no NMEA at any baud rate - see the hex dump in the next status line");
      }
      if (!uartOk) {
        ESP_LOGE(TAG, "GPS UART FAILED");
      } else if (gpsUart.canSend()) {   // energy saving: wake the module, less data, power save mode
        gpsUart.wake();
        gpsUart.reduceSentences();
        gpsUart.setPowerSave(GPS_POWER_SAVE);
      } else {
        ESP_LOGW(TAG, "GPS TX wire not configured (PIN_GPS_TX -1): no power saving, module stays on");
      }
    } else if (!needUart && gpsUart.running()) {
      if (GPS_SLEEP_WHEN_OFF && gpsUart.canSend()) gpsUart.sleep();   // module to backup mode (fast fix later)
      gpsUart.end();
      ESP_LOGI(TAG, "GPS UART off");
    }
    if (gpsUart.running()) fixChanged = gpsUart.poll(fix);   // real data (mode 0, or mode 2 until the 1st fix)
#if SIM_GPS
    if (simGps.running) {
      if (!simGps.seeded && fix.valid) simGps.seed(fix, nowMs());   // mode 2: first real fix = start point
      if (simGps.seeded) fixChanged = simGps.update(nowMs(), fix) || fixChanged;
    }
#endif
    // The parser keeps the last position while no data comes: when the module goes silent (unplugged,
    // or a jammer stops it from sending valid RMC) the fix would never end. Drop it after a timeout.
#if SIM_GPS
    bool simulating = simGps.running && simGps.seeded;   // the simulation makes its own steps
#else
    bool simulating = false;
#endif
    if (fix.updates != lastFixUpdates) {
      lastFixUpdates = fix.updates;
      lastFixMs = nowMs();
    } else if (fix.valid && !simulating && nowMs() - lastFixMs > GPS_FIX_TIMEOUT_MS) {
      fix.valid = false;
      fixChanged = true;
      ESP_LOGW(TAG, "GPS: no valid position for %d ms - fix lost", GPS_FIX_TIMEOUT_MS);
    }
    if (fixChanged && app.gpsEnabled()) {
      ui::GpsState g;
      g.enabled = true;
      g.fix = fix.valid;
      g.lat = fix.lat;
      g.lon = fix.lon;
      g.headingDeg = fix.valid && fix.speedKmh > 1.5f ? fix.courseDeg : -1.0f;   // arrow only when moving
      g.satellites = fix.satellites;
      g.hdop = fix.hdop;
      app.setGps(g, nowMs());
    }

    // orientation changed on the EKRAN tile: turn the panel image and remember it
    if (app.orientation() != orient) {
      orient = app.orientation();
      setPanelOrientation(orient);
      saveOrientation(orient);
      ESP_LOGI(TAG, "display orientation: %s (saved)", orientName(orient));
    }

#if USE_LORA
    // LoRa: packets from the bunkers -> tracker -> trilateration -> app (map)
    if (loraOk) {
      static bunker::Packet pkt;
      static int64_t lastLoraUpdate = 0;
      bool got = false;
      int16_t rxErr = 0;
      while (lora.poll(pkt, &rxErr)) {
        int64_t nowUs = esp_timer_get_time();
        bunker::ParseResult res;
        const bunker::Beacon* b = loraTracker.addPacket(pkt.data, pkt.len, pkt.rssi, nowUs, &res);
        if (b)
          ESP_LOGI(TAG, "LoRa: bunker %u (%.6f %.6f) RSSI %.1f dBm SNR %.1f -> ~%.0f m, %u incident(s), %u lost",
                   b->id, b->lat(), b->lon(), pkt.rssi, pkt.snr, loraTracker.distance(*b), b->nInc,
                   (unsigned)b->lost);
        else
          ESP_LOGW(TAG, "LoRa: packet rejected (%s), %u B, RSSI %.1f", bunker::parseResultText(res),
                   (unsigned)pkt.len, pkt.rssi);
        got = true;
      }
      if (rxErr) ESP_LOGW(TAG, "LoRa: damaged packet (%d)", rxErr);
      int64_t nowUs = esp_timer_get_time();
      if (got || nowUs - lastLoraUpdate > 5000000LL) {   // also every 5 s: bunkers time out
        bunker::Position p;
        loraTracker.position(nowUs, p);
        if (got && p.valid) ESP_LOGI(TAG, "LoRa position: %.7f %.7f (%d bunkers)", p.lat, p.lon, p.beacons);
        app.setLora(p, nowUs);
        lastLoraUpdate = nowUs;
      }
    }
#endif

#if USE_BARO
    // barometer: pressure, altitude, 3 h trend -> map labels
    if (baroOk && nowMs() - lastBaroMs >= BARO_READ_MS) {
      lastBaroMs = nowMs();
      float hPa, tempC;
      if (baro.read(hPa, tempC)) {
        baroTrend.add(hPa, nowMs());
        baroState.valid = true;
        baroState.hPa = hPa;
        baroState.tempC = tempC;
        baroState.altM = Bmp280::altitudeM(hPa, SEA_LEVEL_HPA);
        baroState.hasTrend = baroTrend.change3h(baroState.change3h);
      } else {
        baroState.valid = false;
      }
      app.setBaro(baroState);
    }
#endif

    // 3) timers (Tetris gravity, map redraw after the encoder stops) and the screen
    app.tick(nowMs());

    // GPS trust and position source: log every change (jamming / spoofing shows up here)
    if (app.gpsSuspect() != loggedSuspect) {
      loggedSuspect = app.gpsSuspect();
      double d = app.gpsLoraDiffM();
      if (loggedSuspect)
        ESP_LOGW(TAG, "GPS SUSPECTED (jamming / spoofing?): %s - position from LoRa bunkers if available",
                 d > GPS_LORA_MAX_DIFF_M ? "differs from LoRa trilateration" : "impossible jump");
      else
        ESP_LOGI(TAG, "GPS trusted again");
      if (d >= 0) ESP_LOGW(TAG, "  GPS <-> LoRa: %.0f m (limit %.0f m), HDOP %.1f, %d sats", d, GPS_LORA_MAX_DIFF_M,
                           fix.hdop, fix.satellites);
    }
    if (app.positionSource() != loggedSource) {
      loggedSource = app.positionSource();
      static const char* const SRC[] = {"GPS", "LoRa trilateration", "last known (no source)"};
      ESP_LOGW(TAG, "position source: %s", SRC[(int)loggedSource]);
    }
    ui::Refresh r = app.render();
    if (r != ui::Refresh::None) {
      refresh(r);
      lastRefresh = nowMs();
    } else if (displayOk && nowMs() - lastRefresh > PANEL_SLEEP_MS) {
      display.sleep();   // nothing changes for a while: panel to deep sleep (no-op if already asleep)
    }

    // 4) heartbeat every 10 s
    if (esp_timer_get_time() - lastBeat > 10000000LL) {
      lastBeat = esp_timer_get_time();
      ESP_LOGI(TAG, "alive %d s | screen %s | SD %s, map %s, display %s | free heap %u B", msSince(tStart) / 1000,
               screenName(app.screen()), sdOk ? "OK" : "FAILED", mapOk ? "OK" : "FAILED",
               displayOk ? "OK" : "FAILED", (unsigned)esp_get_free_heap_size());
#if USE_BARO
      if (baroState.valid)
        ESP_LOGI(TAG, "baro: %.2f hPa, %.1f C, altitude ~%.0f m, trend %s%.1f hPa/3h%s", baroState.hPa,
                 baroState.tempC, baroState.altM, baroState.hasTrend ? "" : "(not yet) ", baroState.change3h,
                 baroState.hasTrend && baroState.change3h <= -ui::STORM_DROP_HPA ? " - STORM WARNING" : "");
      else if (baroOk)
        ESP_LOGW(TAG, "baro: no reading");
#endif
      if (gpsUart.running()) {
        ESP_LOGI(TAG, "GPS: %u B, %u sentences, %u bad, fix %s %.6f %.6f, %d sats, quality %d, HDOP %.1f%s",
                 (unsigned)fix.bytes, (unsigned)fix.sentences, (unsigned)fix.checksumErrors,
                 fix.valid ? "YES" : "no", fix.lat, fix.lon, fix.satellites, fix.quality, fix.hdop,
                 app.gpsSuspect() ? " - SUSPECTED" : "");
        if (fix.bytes == 0) ESP_LOGW(TAG, "no data from the GPS - check GPS TX -> ESP RX %d and power", PIN_GPS_RX);
        if (fix.bytes > 0 && fix.sentences == 0) {   // data, but not NMEA: show what arrives
          uint8_t d[32];
          size_t n = gpsUart.firstBytes(d, sizeof(d));
          char hex[3 * 32 + 1], txt[32 + 1];
          for (size_t i = 0; i < n; i++) {
            static const char H[] = "0123456789ABCDEF";
            hex[3 * i] = H[d[i] >> 4];
            hex[3 * i + 1] = H[d[i] & 15];
            hex[3 * i + 2] = ' ';
            txt[i] = d[i] >= 32 && d[i] < 127 ? (char)d[i] : '.';
          }
          hex[3 * n] = 0;
          txt[n] = 0;
          ESP_LOGW(TAG, "GPS sends non-NMEA data at %d baud. First bytes: %s| %s", gpsUart.baud(), hex, txt);
          ESP_LOGW(TAG, "  (B5 62 = u-blox binary UBX; random bytes = wrong baud rate or noise)");
        }
      }
      ESP_LOGI(TAG, "app task stack: %u B unused (of %d)", (unsigned)uxTaskGetStackHighWaterMark(nullptr),
               APP_STACK);
    }
  }
}

extern "C" void app_main(void) {
  esp_chip_info_t chip;
  esp_chip_info(&chip);
  ESP_LOGI(TAG, "======================================================");
  ESP_LOGI(TAG, "esp_remote_device - menu: navigation / terrain / tetris / GPS");
  ESP_LOGI(TAG, "ESP-IDF %s, chip rev %d, %d core(s)", esp_get_idf_version(), chip.revision, chip.cores);
  ESP_LOGI(TAG, "last reset: %s", resetReasonText(esp_reset_reason()));
  ESP_LOGI(TAG, "start position %.6f, %.6f (until the first GPS fix)", POS_LAT, POS_LON);
  ESP_LOGI(TAG, "======================================================");
  logMemory("at start");

  esp_err_t nvsErr = nvs_flash_init();   // settings (display orientation)
  if (nvsErr == ESP_ERR_NVS_NO_FREE_PAGES || nvsErr == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    nvs_flash_erase();
    nvsErr = nvs_flash_init();
  }
  if (nvsErr != ESP_OK) ESP_LOGW(TAG, "NVS init failed: %s - settings are not saved", esp_err_to_name(nvsErr));

  // own task with a bigger stack (map decoding needs more than the default main task stack)
  BaseType_t ok = xTaskCreate(appTask, "app", APP_STACK, nullptr, 5, nullptr);
  if (ok != pdPASS) ESP_LOGE(TAG, "cannot create the app task (out of memory?)");
  else ESP_LOGI(TAG, "app task started");
}
