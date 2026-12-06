// epd_ssd1680 - minimal ESP-IDF driver for a 2.9" 296x128 black/white E-Paper
// with the SSD1680 controller (Waveshare 2.9" V2 and similar modules).
//
// The image is landscape 296x128, 1 bit per pixel, row by row, MSB = leftmost pixel,
// bit 1 = black - exactly the format of bhlmap::MapImage::buffer().
//
//   epd::Ssd1680 display;
//   display.begin(pins);
//   display.show(mapImage.buffer());   // full refresh (~2-3 s), then the panel sleeps
//   display.showPartial(buffer);       // fast refresh (~0.5 s) for menus / games
#pragma once
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "driver/spi_master.h"
#include "esp_err.h"
#endif

// 0x22 "display update control 2" value for the partial refresh: built-in waveform of
// display mode 2 (0xFF = clock+analog on, load temperature+LUT, mode 2, then power off).
// If partial refreshes look wrong on your panel, try 0xFC or 0xCF, or turn them off in the app.
#ifndef EPD_PARTIAL_UPDATE_CTRL
#define EPD_PARTIAL_UPDATE_CTRL 0xFF
#endif

namespace epd {

static const int WIDTH = 296;    // landscape
static const int HEIGHT = 128;
static const int PANEL_BYTES = 128 / 8 * 296;   // 4736

// Converts a landscape image (296x128, bit 1 = black) to the panel RAM layout
// (128x296 portrait, bit 1 = white). rotate180 flips the picture upside down.
void landscapeToPanel(const uint8_t* image, uint8_t* panel, bool rotate180);
// The same for a portrait image (128x296, 16 bytes per row, bit 1 = black). Without rotate180 the top
// of the picture is the left edge of the landscape picture (device turned 90 degrees clockwise).
void portraitToPanel(const uint8_t* image, uint8_t* panel, bool rotate180);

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
  // Fast partial refresh (~0.3-0.7 s, no black/white flashing): only the pixels that differ
  // from the previous image change. Needs one show() before (otherwise it does a full refresh).
  // Leaves some ghosting - do a full show() now and then. The panel stays awake: call sleep()
  // when nothing changes for a while.
  esp_err_t showPartial(const uint8_t* image);
  // Deep sleep (lowest power, the image stays on the screen).
  void sleep();
  void setRotate180(bool on) { rotate180_ = on; }
  // Images given to show() are portrait 128x296 instead of landscape 296x128.
  void setPortrait(bool on) { portrait_ = on; }

 private:
  void reset();
  void ramStart();
  esp_err_t waitBusy(int timeoutMs);
  void command(uint8_t cmd);
  void data(const uint8_t* buf, int len);
  void data1(uint8_t b) { data(&b, 1); }
  esp_err_t initPanel();

  Pins pins_{};
  spi_device_handle_t spi_ = nullptr;
  uint8_t* panel_ = nullptr;   // DMA-capable buffer
  uint8_t* prev_ = nullptr;    // image now on the screen (reference for partial refresh)
  bool hasPrev_ = false;
  bool asleep_ = true;
  bool rotate180_ = false;
  bool portrait_ = false;
  void convert(const uint8_t* image) {
    if (portrait_) portraitToPanel(image, panel_, rotate180_);
    else landscapeToPanel(image, panel_, rotate180_);
  }
};
#endif

}  // namespace epd
