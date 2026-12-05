// gps_nmea - small NMEA parser (RMC + GGA) for GPS modules such as u-blox NEO-8M,
// plus a UART reader for ESP-IDF.
//
//   gps::Uart gpsUart;
//   gpsUart.begin(UART_NUM_1, rxPin, txPin, 9600);
//   gps::Fix fix;
//   gpsUart.poll(fix);              // call often; updates fix when sentences arrive
//   if (fix.valid) use(fix.lat, fix.lon);
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "driver/uart.h"
#include "esp_err.h"
#endif

namespace gps {

struct Fix {
  bool valid = false;          // RMC status 'A' (position is valid)
  double lat = 0, lon = 0;     // degrees, + north / + east
  float speedKmh = 0;
  float courseDeg = -1;        // direction of travel, -1 = unknown
  int satellites = 0;          // from GGA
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
  // Reads everything that arrived (non-blocking); returns true if the fix changed.
  bool poll(Fix& fix);

 private:
  uart_port_t port_ = UART_NUM_1;
  Parser parser_;
};
#endif

}  // namespace gps
