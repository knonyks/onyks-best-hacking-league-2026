// Image format conversion (no ESP-IDF dependencies, testable on a PC).
#include <string.h>

#include "epd_ssd1680.h"

namespace epd {

// Panel RAM: 296 rows (y) of 16 bytes (x = 0..127), MSB = lowest x, bit 1 = white.
// Mounting: landscape pixel (lx, ly) -> panel (px = 127 - ly, py = lx)
// (the same as GxEPD2 setRotation(1)).
void landscapeToPanel(const uint8_t* image, uint8_t* panel, bool rotate180) {
  const int stride = (WIDTH + 7) / 8;   // 37 bytes per landscape row
  for (int py = 0; py < 296; py++) {
    for (int pb = 0; pb < 16; pb++) {
      uint8_t out = 0xFF;   // white
      for (int bit = 0; bit < 8; bit++) {
        int px = pb * 8 + bit;
        int lx = py, ly = 127 - px;
        if (rotate180) {
          lx = WIDTH - 1 - lx;
          ly = HEIGHT - 1 - ly;
        }
        if (image[ly * stride + (lx >> 3)] & (0x80 >> (lx & 7))) out &= ~(0x80 >> bit);   // black
      }
      panel[py * 16 + pb] = out;
    }
  }
}

// Portrait pixel (x, y) is panel pixel (px = x, py = y); rotate180: (127 - x, 295 - y).
void portraitToPanel(const uint8_t* image, uint8_t* panel, bool rotate180) {
  const int stride = 16;   // 128 px per portrait row
  for (int py = 0; py < 296; py++) {
    if (!rotate180) {
      for (int pb = 0; pb < 16; pb++) panel[py * 16 + pb] = (uint8_t)~image[py * stride + pb];   // 1 = white
      continue;
    }
    const uint8_t* row = image + (295 - py) * stride;
    for (int pb = 0; pb < 16; pb++) {
      uint8_t in = row[15 - pb], out = 0;
      for (int bit = 0; bit < 8; bit++)   // mirror the bits of the byte
        if (in & (1 << bit)) out |= (uint8_t)(0x80 >> bit);
      panel[py * 16 + pb] = (uint8_t)~out;
    }
  }
}

}  // namespace epd
