// oled_sh1106 - 1.3" 128x64 OLED (SH1106, I2C) with a 5x7 text font: 21 characters x 8 lines.
//   Oled oled;
//   oled.begin(SDA, SCL);          // false = no display found (the beacon works without it)
//   oled.clear(); oled.print(0, 0, "BUNKIER 1"); oled.show();
// Also works with an SSD1306 0.96" (set column offset to 0 in begin()).
#pragma once
#include <stdint.h>

#include "driver/i2c_master.h"

class Oled {
 public:
  static const int WIDTH = 128, HEIGHT = 64;
  static const int COLS = 21, ROWS = 8;   // text grid (6x8 px cells)

  // addr 0 = try 0x3C, then 0x3D. colOffset: 2 for SH1106 (132 column RAM), 0 for SSD1306.
  // flip180 = image turned upside down (display mounted the other way round).
  bool begin(int sda, int scl, uint8_t addr = 0, uint8_t colOffset = 2, bool flip180 = false);
  bool ok() const { return dev_ != nullptr; }

  void clear();
  // Text at a text cell (col 0-20, row 0-7); cut at the right edge. invert = white background.
  void print(int col, int row, const char* text, bool invert = false);
  // Text twice as big (12x16 px per character), at pixel column x, text rows row and row+1.
  void printBig(int x, int row, const char* text);
  void show();   // send the buffer to the display (~25 ms at 400 kHz)

 private:
  bool command(const uint8_t* cmds, int n);
  void glyph(int x, int row, char ch, bool invert);

  i2c_master_bus_handle_t bus_ = nullptr;
  i2c_master_dev_handle_t dev_ = nullptr;
  uint8_t colOffset_ = 2;
  uint8_t buf_[WIDTH * HEIGHT / 8] = {};   // page-major: byte = 8 vertical pixels, LSB on top
};
