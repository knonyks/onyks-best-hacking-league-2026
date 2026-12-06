// bunker_radio - SX1278 LoRa radio (RadioLib, ESP-IDF) for the "Bunkier LoRa" beacons.
//
//   bunker::Radio radio;
//   bunker::RadioPins pins = {18, 19, 23, 5, 26, 25, SPI2_HOST};   // sck miso mosi nss dio0 rst host
//   radio.begin(pins);
//   // beacon:   radio.transmit(frame, len);
//   // receiver: radio.startReceive();  then often:  if (radio.poll(pkt)) tracker.addPacket(...);
//
// Radio settings (must be the same on all devices): 433 MHz, BW 125 kHz, SF 9, CR 4/7,
// private sync word, preamble 8. Power 10 dBm (~10 mW, the EU limit for 433 MHz - check ERC 70-03).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "bunker_proto.h"

#ifdef ESP_PLATFORM
#include "driver/spi_master.h"

class SX1278;
class EspHal;

namespace bunker {

struct RadioPins {
  int sck, miso, mosi;
  int nss;                    // chip select
  int dio0;                   // "packet done" (RxDone / TxDone) - can be an input-only pin (GPIO34-39)
  int rst;                    // -1 = not connected (the module has a pull-up on RESET)
  spi_host_device_t host;     // SPI2_HOST or SPI3_HOST; may be shared with other devices
};

struct RadioConfig {
  uint32_t frequencyHz = 433000000;
  uint32_t bandwidthHz = 125000;
  uint8_t spreadingFactor = 9;
  uint8_t codingRate = 7;     // 4/7
  int8_t powerDbm = 10;
  uint16_t preamble = 8;
  uint32_t spiClockHz = 1000000;
};

struct Packet {
  uint8_t data[MAX_PAYLOAD + 1];
  size_t len = 0;
  float rssi = 0, snr = 0;
};

class Radio {
 public:
  // Returns a RadioLib status code (0 = RADIOLIB_ERR_NONE). Does not hang on errors.
  int16_t begin(const RadioPins& pins, const RadioConfig& cfg = RadioConfig());
  bool ok() const { return ok_; }

  int16_t transmit(const uint8_t* data, size_t len);   // blocks until sent (~0.2-0.5 s at SF9)
  int16_t startReceive();                              // continuous receive
  // Non-blocking: true when a packet arrived (and receiving is restarted). On a damaged packet
  // returns false and sets *error (e.g. RADIOLIB_ERR_CRC_MISMATCH).
  bool poll(Packet& pkt, int16_t* error = nullptr);

 private:
  EspHal* hal_ = nullptr;
  SX1278* radio_ = nullptr;
  int dio0_ = -1;
  bool ok_ = false;
};

}  // namespace bunker
#endif
