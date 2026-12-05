#include "gps_nmea.h"

#include <stdlib.h>
#include <string.h>

namespace gps {

namespace {
int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// "ddmm.mmmm" / "dddmm.mmmm" + hemisphere -> degrees
bool coord(const char* val, const char* hemi, double& out) {
  if (!val[0] || !hemi[0]) return false;
  double v = atof(val);
  int deg = (int)(v / 100);
  out = deg + (v - deg * 100) / 60.0;
  if (hemi[0] == 'S' || hemi[0] == 'W') out = -out;
  return true;
}
}  // namespace

bool Parser::feed(char c, Fix& fix) {
  fix.bytes++;
  if (c == '$') {
    inSentence_ = true;
    len_ = 0;
    return false;
  }
  if (!inSentence_) return false;
  if (c == '\r' || c == '\n') {
    inSentence_ = false;
    buf_[len_] = 0;
    return parse(fix);
  }
  if (len_ >= sizeof(buf_) - 1) {   // too long - drop it
    inSentence_ = false;
    return false;
  }
  buf_[len_++] = c;
  return false;
}

bool Parser::parse(Fix& fix) {
  // checksum: XOR of everything between '$' and '*'
  char* star = strchr(buf_, '*');
  if (!star || hexValue(star[1]) < 0 || hexValue(star[2]) < 0) {
    fix.checksumErrors++;
    return false;
  }
  uint8_t sum = 0;
  for (char* p = buf_; p < star; p++) sum ^= (uint8_t)*p;
  if (sum != (uint8_t)(hexValue(star[1]) * 16 + hexValue(star[2]))) {
    fix.checksumErrors++;
    return false;
  }
  fix.sentences++;
  *star = 0;

  // split into fields (empty fields kept)
  const char* f[20];
  int n = 0;
  f[n++] = buf_;
  for (char* p = buf_; *p && n < 20; p++)
    if (*p == ',') {
      *p = 0;
      f[n++] = p + 1;
    }
  if (strlen(f[0]) < 5) return false;
  const char* type = f[0] + 2;   // skip talker (GP, GN, GL, ...)

  if (strcmp(type, "RMC") == 0 && n >= 9) {
    // $GNRMC,time,status,lat,N,lon,E,speed(knots),course,date,...
    bool ok = f[2][0] == 'A';
    double lat, lon;
    if (ok && coord(f[3], f[4], lat) && coord(f[5], f[6], lon)) {
      fix.lat = lat;
      fix.lon = lon;
      fix.speedKmh = f[7][0] ? (float)(atof(f[7]) * 1.852) : 0;
      fix.courseDeg = f[8][0] ? (float)atof(f[8]) : -1;
      fix.valid = true;
      fix.updates++;
    } else {
      fix.valid = false;
    }
    return true;
  }
  if (strcmp(type, "GGA") == 0 && n >= 8) {
    // $GNGGA,time,lat,N,lon,E,quality,satellites,...
    fix.satellites = atoi(f[7]);
    return true;
  }
  return false;
}

}  // namespace gps

#ifdef ESP_PLATFORM
#include "esp_log.h"

namespace gps {

static const char* TAG = "gps";

esp_err_t Uart::begin(uart_port_t port, int rxPin, int txPin, int baud) {
  port_ = port;
  ESP_LOGI(TAG, "UART%d: RX %d (from GPS TX), TX %d (to GPS RX), %d baud", (int)port, rxPin, txPin, baud);
  uart_config_t cfg = {};
  cfg.baud_rate = baud;
  cfg.data_bits = UART_DATA_8_BITS;
  cfg.parity = UART_PARITY_DISABLE;
  cfg.stop_bits = UART_STOP_BITS_1;
  cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  cfg.source_clk = UART_SCLK_DEFAULT;
  esp_err_t err = uart_driver_install(port, 2048, 0, 0, nullptr, 0);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "uart_driver_install failed: %s", esp_err_to_name(err));
    return err;
  }
  err = uart_param_config(port, &cfg);
  if (err == ESP_OK) err = uart_set_pin(port, txPin, rxPin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  if (err != ESP_OK) ESP_LOGE(TAG, "UART config failed: %s", esp_err_to_name(err));
  return err;
}

bool Uart::poll(Fix& fix) {
  uint8_t buf[128];
  bool changed = false;
  int n;
  while ((n = uart_read_bytes(port_, buf, sizeof(buf), 0)) > 0)
    for (int i = 0; i < n; i++) changed |= parser_.feed((char)buf[i], fix);
  return changed;
}

}  // namespace gps
#endif
