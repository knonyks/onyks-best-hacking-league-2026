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

}  // namespace epd
