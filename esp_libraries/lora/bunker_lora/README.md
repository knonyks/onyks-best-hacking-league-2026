# onyks-bunker-lora – Bunkier LoRa

Library shared by the bunker beacons (TX, separate devices) and the receivers (RX, e.g. `esp_remote_device`).

- `bunker_proto.h` – frame format, incident types, RSSI -> distance model, trilateration (`Tracker`).
  No ESP-IDF dependency – testable on a PC.
- `bunker_radio.h` – SX1278 via RadioLib 8 (`EspHal`): `begin`, `transmit`, `startReceive`, `poll`.

Radio settings must be the same everywhere: 433 MHz, BW 125 kHz, SF 9, CR 4/7, private sync word, preamble 8.

## Beacon (TX)

Full transmitter firmware: `esp_bunker_beacon/` (console for id / position / incidents, duty cycle limit).

```cpp
#include "bunker_proto.h"
#include "bunker_radio.h"

bunker::Radio radio;
radio.begin({18, 19, 23, 5, 26, 25, SPI2_HOST});          // SCK MISO MOSI NSS DIO0 RST host
const bunker::Incident inc[] = {{bunker::INC_FLOOD, -40, 210}};   // dx east, dy north [m]
uint8_t frame[bunker::MAX_PAYLOAD];
size_t len = bunker::buildFrame(frame, /*id*/ 1, seq++, 522190000, 210110000, inc, 1);   // lat/lon x 1e7
radio.transmit(frame, len);                                // every ~5 s + random 0-1 s (no collisions)
```

## Receiver (RX)

```cpp
bunker::Radio radio;
bunker::Tracker tracker;                                   // tracker.model.rssiAt1m / pathLossN: calibrate
radio.begin(pins);
radio.startReceive();
bunker::Packet pkt;
while (radio.poll(pkt))                                    // non-blocking, call often
  tracker.addPacket(pkt.data, pkt.len, pkt.rssi, esp_timer_get_time());
bunker::Position pos;
if (tracker.position(esp_timer_get_time(), pos)) use(pos.lat, pos.lon);   // needs >= 3 bunkers
```

PlatformIO: `lib_extra_dirs = ../esp_libraries/lora` and `lib_deps = jgromes/RadioLib@^8.0.0`.
