// epd_ssd1680 - minimal ESP-IDF driver for a 2.9" 296x128 black/white E-Paper
// with the SSD1680 controller (Waveshare 2.9" V2 and similar modules).
//
// The image is landscape 296x128, 1 bit per pixel, row by row, MSB = leftmost pixel,
// bit 1 = black - exactly the format of bhlmap::MapImage::buffer().
//
//   epd::Ssd1680 display;
//   display.begin(pins);
//   display.show(mapImage.buffer());   // full refresh (~2-3 s), then the panel sleeps
#pragma once
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "driver/spi_master.h"
#include "esp_err.h"
#endif

namespace epd {

static const int WIDTH = 296;    // landscape
static const int HEIGHT = 128;
static const int PANEL_BYTES = 128 / 8 * 296;   // 4736

// Converts a landscape image (296x128, bit 1 = black) to the panel RAM layout
// (128x296 portrait, bit 1 = white). rotate180 flips the picture upside down.
void landscapeToPanel(const uint8_t* image, uint8_t* panel, bool rotate180);

#ifdef ESP_PLATFORM
struct Pins {
  int sck;
  int mosi;
  int cs;
  int dc;
  int rst;
  int busy;
  spi_host_device_t host;   // SPI2_HOST or SPI3_HOST; may be shared with the SD card
                            // (if the bus is already initialized, begin() just adds the display)
};

class Ssd1680 {
 public:
  esp_err_t begin(const Pins& pins, bool rotate180 = false);
  // Full refresh with the given image; the panel goes to deep sleep afterwards.
  esp_err_t show(const uint8_t* image);
  void setRotate180(bool on) { rotate180_ = on; }

 private:
  void reset();
  esp_err_t waitBusy(int timeoutMs);
  void command(uint8_t cmd);
  void data(const uint8_t* buf, int len);
  void data1(uint8_t b) { data(&b, 1); }
  esp_err_t initPanel();

  Pins pins_{};
  spi_device_handle_t spi_ = nullptr;
  uint8_t* panel_ = nullptr;   // DMA-capable buffer
  bool rotate180_ = false;
};
#endif

}  // namespace epd
