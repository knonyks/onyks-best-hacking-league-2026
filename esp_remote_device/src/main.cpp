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

#include <stdio.h>

#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

#include "epd_ssd1680.h"
#include "gps_nmea.h"
#include "map_cursor.h"
#include "map_tiles.h"

// ---------------------------------------------------------------- pins (see README in the repo)
// E-Ink and the SD card share the VSPI bus (SPI3_HOST on ESP32).
#define PIN_VSPI_MOSI 23
#define PIN_VSPI_MISO 19   // used by the SD card
#define PIN_VSPI_SCK 18
#define PIN_EPD_CS 5
#define PIN_EPD_DC 33
#define PIN_EPD_RST 32
#define PIN_EPD_BUSY 34
#define PIN_SD_CS 4        // ASSUMPTION - SD card CS is not in the README; change if wired elsewhere

// GPS is on GPIO1/GPIO3 = UART0 = the USB console / flashing port.
// It can't share it with the logs, so it is off by default: the map uses POS_LAT/POS_LON.
// Better: move the GPS to UART2 (e.g. GPIO16 = RX, GPIO17 = TX) and set USE_GPS 1.
#define USE_GPS 0
#define GPS_UART UART_NUM_2
#define PIN_GPS_RX 16      // ESP RX <- GPS TX
#define PIN_GPS_TX 17      // ESP TX -> GPS RX

// ---------------------------------------------------------------- map settings
#define POS_LAT 52.217107        // position shown on the map (Warsaw, Plac Politechniki)
#define POS_LON 21.015304
#define TARGET_LAT 52.2195       // example target point (flag + compass + distance)
#define TARGET_LON 21.0110
#define MAP_TERRAIN "/sdcard/terrain_z14.bin"
#define MAP_ROADS "/sdcard/roads_z14.bin"
#define REDRAW_SECONDS 60        // with GPS: also after moving ~120 m

static const char* TAG = "map";

static bhlmap::MapImage mapImage(epd::WIDTH, epd::HEIGHT);
static bhlmap::MapCursor cursor(mapImage);
static epd::Ssd1680 display;

// ---------------------------------------------------------------- SD card
static bool initSpiBus() {
  spi_bus_config_t bus = {};
  bus.mosi_io_num = PIN_VSPI_MOSI;
  bus.miso_io_num = PIN_VSPI_MISO;
  bus.sclk_io_num = PIN_VSPI_SCK;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = 4096;
  esp_err_t err = spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO);
  if (err != ESP_OK) ESP_LOGE(TAG, "SPI bus init failed: %s", esp_err_to_name(err));
  return err == ESP_OK;
}

static bool mountSdCard() {
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = SPI3_HOST;
  host.max_freq_khz = 10000;   // 10 MHz - safe on a shared bus / longer wires

  sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
  slot.gpio_cs = (gpio_num_t)PIN_SD_CS;
  slot.host_id = SPI3_HOST;

  esp_vfs_fat_sdmmc_mount_config_t mount = {};
  mount.format_if_mount_failed = false;   // never erase the card
  mount.max_files = 4;
  mount.allocation_unit_size = 16 * 1024;

  sdmmc_card_t* card = nullptr;
  esp_err_t err = esp_vfs_fat_sdspi_mount("/sdcard", &host, &slot, &mount, &card);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "SD card mount failed: %s (wiring? CS pin? FAT32?)", esp_err_to_name(err));
    return false;
  }
  sdmmc_card_print_info(stdout, card);
  return true;
}

// ---------------------------------------------------------------- one screen
static void drawScreen(double lat, double lon, bool hasFix, float heading) {
  int64_t t0 = esp_timer_get_time();

  // 1) map image around the position
  bhlmap::Status st = mapImage.load(lat, lon);
  if (bhlmap::isError(st)) ESP_LOGE(TAG, "map load: %s", bhlmap::statusText(st));

  // 2) compass arrow towards the target (top-right corner)
  float brg = (float)bhlmap::geo::bearing(lat, lon, TARGET_LAT, TARGET_LON);
  cursor.drawDirectionArrow(mapImage.width() - 18, 18, 12, brg);

  // 3) target flag (or an arrow at the edge if it is outside the screen)
  cursor.drawMarker(TARGET_LAT, TARGET_LON, bhlmap::MarkerStyle::Flag);

  // 4) position cursor: arrow when moving with GPS, otherwise a dot
  cursor.draw(lat, lon, hasFix ? heading : -1.0f);

  // 5) distance to the target
  char line[24];
  double dist = bhlmap::geo::distance(lat, lon, TARGET_LAT, TARGET_LON);
  if (dist < 1000) snprintf(line, sizeof(line), "%d m", (int)dist);
  else snprintf(line, sizeof(line), "%.1f km", dist / 1000.0);
  cursor.text(3, mapImage.height() - 10, line);
  if (USE_GPS && !hasFix) cursor.text(3, 3, "NO GPS");

  int64_t t1 = esp_timer_get_time();
  esp_err_t err = display.show(mapImage.buffer());   // full refresh ~2-3 s
  int64_t t2 = esp_timer_get_time();
  ESP_LOGI(TAG, "screen %.6f %.6f: map %d ms, display %d ms (%s)", lat, lon, (int)((t1 - t0) / 1000),
           (int)((t2 - t1) / 1000), esp_err_to_name(err));
}

// ---------------------------------------------------------------- main task
static void mapTask(void*) {
  bool sdOk = initSpiBus() && mountSdCard();

  if (sdOk) {
    bhlmap::Status st = mapImage.begin(MAP_TERRAIN, MAP_ROADS);
    ESP_LOGI(TAG, "map files: %s (terrain: %s, roads: %s)", bhlmap::statusText(st),
             bhlmap::statusText(mapImage.layerStatus(bhlmap::TERRAIN)),
             bhlmap::statusText(mapImage.layerStatus(bhlmap::ROADS)));
  }
  mapImage.setLayers(bhlmap::TERRAIN | bhlmap::ROADS);   // or only bhlmap::ROADS / bhlmap::TERRAIN

  epd::Pins pins = {PIN_VSPI_SCK, PIN_VSPI_MOSI, PIN_EPD_CS, PIN_EPD_DC, PIN_EPD_RST, PIN_EPD_BUSY, SPI3_HOST};
  esp_err_t err = display.begin(pins);   // bus is already initialized -> only adds the display
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "display init failed: %s", esp_err_to_name(err));
    vTaskDelete(nullptr);
  }

  double lat = POS_LAT, lon = POS_LON;

#if USE_GPS
  gps::Uart gpsUart;
  ESP_ERROR_CHECK(gpsUart.begin(GPS_UART, PIN_GPS_RX, PIN_GPS_TX, 9600));
  gps::Fix fix;
  double shownLat = lat, shownLon = lon;
  int64_t lastDraw = esp_timer_get_time();
  drawScreen(lat, lon, false, -1);
  while (true) {
    gpsUart.poll(fix);
    if (fix.valid) {
      lat = fix.lat;
      lon = fix.lon;
    }
    double movedPx = bhlmap::geo::distance(lat, lon, shownLat, shownLon) / bhlmap::geo::metersPerPixel(lat, 14);
    if (movedPx > 20 || esp_timer_get_time() - lastDraw > REDRAW_SECONDS * 1000000LL) {
      drawScreen(lat, lon, fix.valid, fix.speedKmh > 1.5f ? fix.courseDeg : -1.0f);
      shownLat = lat;
      shownLon = lon;
      lastDraw = esp_timer_get_time();
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
#else
  drawScreen(lat, lon, false, -1);   // fixed position: draw once, the E-Paper keeps the picture
  ESP_LOGI(TAG, "done - the picture stays on the display without power");
  vTaskDelete(nullptr);
#endif
}

extern "C" void app_main(void) {
  // own task with a bigger stack (map decoding needs more than the default main task stack)
  xTaskCreate(mapTask, "map", 8192, nullptr, 5, nullptr);
}
