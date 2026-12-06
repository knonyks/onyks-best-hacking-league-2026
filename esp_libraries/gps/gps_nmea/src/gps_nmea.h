// gps_nmea - small NMEA parser (RMC + GGA) for GPS modules such as u-blox NEO-8M,
// plus a UART reader for ESP-IDF.
//
//   gps::Uart gpsUart;
//   gpsUart.begin(UART_NUM_1, rxPin, txPin, 9600);
//   gps::Fix fix;
//   gpsUart.poll(fix);              // call often; updates fix when sentences arrive
//   if (fix.valid) use(fix.lat, fix.lon);
//
// Energy saving (u-blox, needs the ESP TX -> GPS RX wire):
//   gpsUart.reduceSentences();      // only RMC + GGA (less data)
//   gpsUart.setPowerSave(true);     // Power Save Mode: ~3-4x less current once it has a fix
//   gpsUart.sleep();                // backup mode (keeps satellite data -> fast fix later); wake() wakes it
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "driver/uart.h"
#include "esp_err.h"
#endif

namespace gps {

// Builds a u-blox UBX message (sync chars, class, id, length, payload, checksum) into out
// (len + 8 bytes). Returns its size. No ESP-IDF dependency (testable on a PC).
size_t ubxFrame(uint8_t cls, uint8_t id, const uint8_t* payload, uint16_t len, uint8_t* out);

struct Fix {
  bool valid = false;          // RMC status 'A' (position is valid)
  double lat = 0, lon = 0;     // degrees, + north / + east
  float speedKmh = 0;
  float courseDeg = -1;        // direction of travel, -1 = unknown
  int satellites = 0;          // from GGA
  int quality = 0;             // GGA fix quality: 0 = none, 1 = GPS, 2 = DGPS, 6 = estimated (dead reckoning)
  float hdop = 0;              // GGA horizontal dilution of precision (0 = unknown; < 2 good, > 5 poor)
  uint32_t updates = 0;        // number of valid RMC sentences so far
  // diagnostics
  uint32_t bytes = 0;          // characters received from the module
  uint32_t sentences = 0;      // NMEA sentences with a correct checksum
  uint32_t checksumErrors = 0; // damaged sentences (wrong baud rate, noise ...)
};

// Feed characters one by one; returns true when a sentence updated the fix.
class Parser {
 public:
  bool feed(char c, Fix& fix);

 private:
  bool parse(Fix& fix);
  char buf_[100];
  size_t len_ = 0;
  bool inSentence_ = false;
};

#ifdef ESP_PLATFORM
class Uart {
 public:
  esp_err_t begin(uart_port_t port, int rxPin, int txPin, int baud = 9600);
  // Stops reading and frees the UART driver (begin() can be called again later).
  void end();
  bool running() const { return running_; }
  // Reads everything that arrived (non-blocking); returns true if the fix changed.
  bool poll(Fix& fix);

  // Finds the baud rate the module talks at: tries each rate for msPerRate ms and returns the first
  // one with correct NMEA sentences (the UART stays at it), or 0 (then back at the first rate).
  int autoBaud(Fix& fix, const int* rates, int count, int msPerRate = 1500);
  esp_err_t setBaud(int baud);
  int baud() const { return baud_; }
  // The first bytes received since begin()/setBaud() - shows what the module sends (hex dump).
  size_t firstBytes(uint8_t* out, size_t max) const;

  // ---- u-blox commands (need txPin >= 0) ----
  bool canSend() const { return running_ && txPin_ >= 0; }
  esp_err_t sendUbx(uint8_t cls, uint8_t id, const uint8_t* payload, uint16_t len);
  // Turns off GLL, GSA, GSV and VTG sentences (the parser only needs RMC and GGA).
  esp_err_t reduceSentences();
  // UBX-CFG-RXM: Power Save Mode (true) or Max Performance (false). The first fix is still
  // searched at full power; afterwards the module mostly sleeps between position updates.
  esp_err_t setPowerSave(bool on);
  // UBX-RXM-PMREQ: backup mode until woken (a few tens of uA; keeps time and satellite data).
  esp_err_t sleep();
  // Wakes the module from sleep(): activity on its RX line.
  esp_err_t wake();

 private:
  int txPin_ = -1;
  int baud_ = 9600;
  uint8_t dump_[32] = {};
  size_t dumpLen_ = 0;
  uart_port_t port_ = UART_NUM_1;
  Parser parser_;
  bool running_ = false;
};
#endif

}  // namespace gps
