// esp_remote_device - example: map of Warsaw on the 2.9" E-Paper.
//
// Shows the map (terrain + roads) around a fixed point, with the position cursor.
// Libraries from ../esp_libraries (platformio.ini -> lib_extra_dirs):
//   map_tiles   - loads the map image for a latitude/longitude from the SD card
//   map_cursor  - draws the cursor / markers / text on that image
//   epd_ssd1680 - E-Paper driver
//   gps_nmea    - GPS (off by default, see USE_GPS)
//
// SD card (FAT32), in the root: terrain_z14.bin and roads_z14.bin
// (from generate_nav_and_terrain/sdcard, made by maps.py).
//
// Every start-up step is logged as "[n/5] ... OK / FAILED" with its time, so the serial
// monitor shows exactly where it stops. After start-up a heartbeat is logged every 10 s.

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

#include "epd_ssd1680.h"
#include "gps_nmea.h"
#include "map_cursor.h"
#include "map_tiles.h"

#include "pins.h"   // all pins: include/pins.h
#include "sd_probe.h"

// GPS is on UART0 (GPIO1/3) = the USB console, so it is off by default: the map uses POS_LAT/POS_LON.
// To use it, turn the console off in menuconfig (see include/pins.h) and set USE_GPS 1.
#define USE_GPS 0

// ---------------------------------------------------------------- map settings
#define POS_LAT 52.217107        // position shown on the map (Warsaw, Plac Politechniki)
#define POS_LON 21.015304
#define TARGET_LAT 52.2195       // example target point (flag + compass + distance)
#define TARGET_LON 21.0110
#define SD_MOUNT "/sdcard"
#define MAP_TERRAIN SD_MOUNT "/terrain_z14.bin"
#define MAP_ROADS SD_MOUNT "/roads_z14.bin"
#define REDRAW_SECONDS 60        // with GPS: also after moving ~120 m
#define SD_FREQ_KHZ 10000        // lower to 4000 if the card is not detected

static const char* TAG = "main";

static bhlmap::MapImage mapImage(epd::WIDTH, epd::HEIGHT);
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

static bool mountSdCard() {
  ESP_LOGI(TAG, "[2/5] SD card (HSPI): CS %d, %d kHz, mounting at %s ...", PIN_SD_CS, SD_FREQ_KHZ, SD_MOUNT);
  ESP_LOGI(TAG, "      (if nothing follows for a long time: check SD wiring, CS pin and 3.3 V power)");
  int64_t t0 = esp_timer_get_time();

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

  // SD cards need pull-ups on the data lines; enable the ESP32 internal ones (~45 kOhm) in case
  // the module has none. External 10 kOhm pull-ups to 3.3 V are better if this is not enough.
  gpio_set_pull_mode((gpio_num_t)PIN_HSPI_MISO, GPIO_PULLUP_ONLY);
  gpio_set_pull_mode((gpio_num_t)PIN_HSPI_MOSI, GPIO_PULLUP_ONLY);
  gpio_set_pull_mode((gpio_num_t)PIN_SD_CS, GPIO_PULLUP_ONLY);
  ESP_LOGI(TAG, "      internal pull-ups on MISO %d, MOSI %d, CS %d", PIN_HSPI_MISO, PIN_HSPI_MOSI, PIN_SD_CS);

  // low-level check first: logs raw card answers and a VERDICT line
  sdProbe(SPI2_HOST, PIN_HSPI_MISO, PIN_HSPI_MOSI, PIN_HSPI_SCK, PIN_SD_CS);

  sdmmc_card_t* card = nullptr;
  esp_err_t err = esp_vfs_fat_sdspi_mount(SD_MOUNT, &host, &slot, &mount, &card);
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
  sdmmc_card_print_info(stdout, card);
  listSdCard();
  return true;
}

// ---------------------------------------------------------------- [3/5] map files
static bool openMapFiles() {
  ESP_LOGI(TAG, "[3/5] map files: %s, %s ...", MAP_TERRAIN, MAP_ROADS);
  int64_t t0 = esp_timer_get_time();
  bhlmap::Status st = mapImage.begin(MAP_TERRAIN, MAP_ROADS);
  ESP_LOGI(TAG, "      terrain: %s", bhlmap::statusText(mapImage.layerStatus(bhlmap::TERRAIN)));
  ESP_LOGI(TAG, "      roads:   %s", bhlmap::statusText(mapImage.layerStatus(bhlmap::ROADS)));
  if (st != bhlmap::Status::Ok) {
    ESP_LOGE(TAG, "[3/5] map files FAILED: %s", bhlmap::statusText(st));
    ESP_LOGE(TAG, "      copy terrain_z14.bin and roads_z14.bin to the ROOT of the card");
    return false;
  }
  ESP_LOGI(TAG, "[3/5] map files OK (%d ms), zoom %u", msSince(t0), mapImage.zoom());
  return true;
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

// ---------------------------------------------------------------- [5/5] screen
static void showOnDisplay() {
  if (!displayOk) {
    ESP_LOGW(TAG, "display not available - image not shown");
    return;
  }
  int64_t t0 = esp_timer_get_time();
  esp_err_t err = display.show(mapImage.buffer());   // full refresh ~2-3 s
  if (err == ESP_OK)
    ESP_LOGI(TAG, "display updated (%d ms)", msSince(t0));
  else
    ESP_LOGE(TAG, "display update FAILED: %s", esp_err_to_name(err));
}

// Error screen when there is no map (so the display shows what is wrong).
static void showMessage(const char* line1, const char* line2) {
  mapImage.clear();
  cursor.text(10, 30, line1, 2);
  cursor.text(10, 70, line2, 1);
  showOnDisplay();
}

static void drawMapScreen(double lat, double lon, bool hasFix, float heading) {
  ESP_LOGI(TAG, "[5/5] drawing map at %.6f, %.6f ...", lat, lon);
  int64_t t0 = esp_timer_get_time();

  // 1) map image around the position
  bhlmap::Status st = mapImage.load(lat, lon);
  if (bhlmap::isError(st)) ESP_LOGE(TAG, "map load error: %s", bhlmap::statusText(st));

  // 2) compass arrow towards the target (top-right corner)
  float brg = (float)bhlmap::geo::bearing(lat, lon, TARGET_LAT, TARGET_LON);
  cursor.drawDirectionArrow(mapImage.width() - 18, 18, 12, brg);

  // 3) target flag (or an arrow at the edge if it is outside the screen)
  bool targetVisible = cursor.drawMarker(TARGET_LAT, TARGET_LON, bhlmap::MarkerStyle::Flag);

  // 4) position cursor: arrow when moving with GPS, otherwise a dot
  cursor.draw(lat, lon, hasFix ? heading : -1.0f);

  // 5) distance to the target
  char line[24];
  double dist = bhlmap::geo::distance(lat, lon, TARGET_LAT, TARGET_LON);
  if (dist < 1000) snprintf(line, sizeof(line), "%d m", (int)dist);
  else snprintf(line, sizeof(line), "%.1f km", dist / 1000.0);
  cursor.text(3, mapImage.height() - 10, line);
  if (USE_GPS && !hasFix) cursor.text(3, 3, "NO GPS");

  ESP_LOGI(TAG, "[5/5] image ready (%d ms): target %s, distance %s, bearing %.0f deg", msSince(t0),
           targetVisible ? "on screen" : "off screen (edge arrow)", line, brg);
  showOnDisplay();
}

// ---------------------------------------------------------------- main task
static void mapTask(void*) {
  int64_t tStart = esp_timer_get_time();

  sdOk = initSpiBus();
  if (sdOk) sdOk = mountSdCard();
  mapOk = sdOk && openMapFiles();
  if (!mapOk) mapImage.begin((const char*)nullptr, (const char*)nullptr);   // only allocates the image buffer
  mapImage.setLayers(bhlmap::TERRAIN | bhlmap::ROADS);   // or only bhlmap::ROADS / bhlmap::TERRAIN
  displayOk = initDisplay();
  logMemory("after init");

  double lat = POS_LAT, lon = POS_LON;
  if (mapOk)
    drawMapScreen(lat, lon, false, -1);
  else if (!sdOk)
    showMessage("NO SD CARD", "CHECK WIRING / FAT32");
  else
    showMessage("NO MAP FILES", "COPY THE .BIN FILES TO THE SD CARD");

  ESP_LOGI(TAG, "=== start-up done in %d ms: SD %s, map %s, display %s ===", msSince(tStart),
           sdOk ? "OK" : "FAILED", mapOk ? "OK" : "FAILED", displayOk ? "OK" : "FAILED");
  logMemory("after first screen");
  ESP_LOGI(TAG, "map task stack: %u B unused (of 8192)", (unsigned)uxTaskGetStackHighWaterMark(nullptr));

#if USE_GPS
  gps::Uart gpsUart;
  if (gpsUart.begin(GPS_UART, PIN_GPS_RX, PIN_GPS_TX, 9600) != ESP_OK) ESP_LOGE(TAG, "GPS UART FAILED");
  gps::Fix fix;
  double shownLat = lat, shownLon = lon;
  int64_t lastDraw = esp_timer_get_time();
#endif
  int64_t lastBeat = esp_timer_get_time();

  while (true) {
#if USE_GPS
    gpsUart.poll(fix);
    if (fix.valid) {
      lat = fix.lat;
      lon = fix.lon;
    }
    double movedPx = bhlmap::geo::distance(lat, lon, shownLat, shownLon) / bhlmap::geo::metersPerPixel(lat, 14);
    if (mapOk && (movedPx > 20 || esp_timer_get_time() - lastDraw > REDRAW_SECONDS * 1000000LL)) {
      drawMapScreen(lat, lon, fix.valid, fix.speedKmh > 1.5f ? fix.courseDeg : -1.0f);
      shownLat = lat;
      shownLon = lon;
      lastDraw = esp_timer_get_time();
    }
#endif
    if (esp_timer_get_time() - lastBeat > 10000000LL) {   // heartbeat every 10 s
      lastBeat = esp_timer_get_time();
#if USE_GPS
      ESP_LOGI(TAG, "alive %d s | GPS: %u B, %u sentences, %u bad, fix %s %.6f %.6f, %d sats", msSince(tStart) / 1000,
               (unsigned)fix.bytes, (unsigned)fix.sentences, (unsigned)fix.checksumErrors, fix.valid ? "YES" : "no",
               fix.lat, fix.lon, fix.satellites);
      if (fix.bytes == 0) ESP_LOGW(TAG, "no data from the GPS - check GPS TX -> ESP RX %d and power", PIN_GPS_RX);
#else
      ESP_LOGI(TAG, "alive %d s | SD %s, map %s, display %s | free heap %u B", msSince(tStart) / 1000,
               sdOk ? "OK" : "FAILED", mapOk ? "OK" : "FAILED", displayOk ? "OK" : "FAILED",
               (unsigned)esp_get_free_heap_size());
#endif
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

extern "C" void app_main(void) {
  esp_chip_info_t chip;
  esp_chip_info(&chip);
  ESP_LOGI(TAG, "======================================================");
  ESP_LOGI(TAG, "esp_remote_device - map demo");
  ESP_LOGI(TAG, "ESP-IDF %s, chip rev %d, %d core(s)", esp_get_idf_version(), chip.revision, chip.cores);
  ESP_LOGI(TAG, "last reset: %s", resetReasonText(esp_reset_reason()));
  ESP_LOGI(TAG, "position %.6f, %.6f, USE_GPS %d", POS_LAT, POS_LON, USE_GPS);
  ESP_LOGI(TAG, "======================================================");
  logMemory("at start");

  // own task with a bigger stack (map decoding needs more than the default main task stack)
  BaseType_t ok = xTaskCreate(mapTask, "map", 8192, nullptr, 5, nullptr);
  if (ok != pdPASS) ESP_LOGE(TAG, "cannot create the map task (out of memory?)");
  else ESP_LOGI(TAG, "map task started");
}
