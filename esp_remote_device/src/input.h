// input - rotary encoder + buttons -> queue of ui::Key events.
//
//   encoder turned right / left -> Key::Right / Key::Left   (GPIO interrupts, quadrature decoding)
//   encoder button              -> Key::Press (short click, sent on release)
//                                  Key::Hold  (held for holdMs, sent while still held)
//   button 1                    -> Key::Back
//   button 2                    -> Key::Action
// Buttons connect the pin to GND (internal pull-ups are enabled); debounced by polling every 5 ms.
#pragma once
#include "app.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

namespace input {

struct Config {
  int encA, encB, encSw;     // encoder CLK, DT, SW
  int button1, button2;
  int stepsPerDetent = 4;    // pin changes per "click": 4 (most, e.g. KY-040) or 2 (one step per half cycle)
  bool reverse = false;      // swap the turning direction
  int holdMs = 700;          // encoder button held this long = Key::Hold
};

esp_err_t begin(const Config& cfg);
// Waits up to `wait` ticks for the next key; true if one arrived.
bool get(ui::Key& key, TickType_t wait);

}  // namespace input
