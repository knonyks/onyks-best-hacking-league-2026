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
    if (n >= 13 && f[12][0] == 'N') ok = false;   // NMEA 2.3+ mode indicator: N = data not valid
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
    // $GNGGA,time,lat,N,lon,E,quality,satellites,hdop,...
    fix.quality = atoi(f[6]);
    fix.satellites = atoi(f[7]);
    fix.hdop = n >= 9 && f[8][0] ? (float)atof(f[8]) : 0;
    return true;
  }
  return false;
}

}  // namespace gps

namespace gps {

size_t ubxFrame(uint8_t cls, uint8_t id, const uint8_t* payload, uint16_t len, uint8_t* out) {
  out[0] = 0xB5;
  out[1] = 0x62;
  out[2] = cls;
  out[3] = id;
  out[4] = (uint8_t)(len & 0xFF);
  out[5] = (uint8_t)(len >> 8);
  if (len) memcpy(out + 6, payload, len);
  uint8_t a = 0, b = 0;   // 8-bit Fletcher checksum over class .. payload
  for (size_t i = 2; i < 6u + len; i++) {
    a = (uint8_t)(a + out[i]);
    b = (uint8_t)(b + a);
  }
  out[6 + len] = a;
  out[7 + len] = b;
  return 8u + len;
}

}  // namespace gps

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace gps {

static const char* TAG = "gps";

esp_err_t Uart::begin(uart_port_t port, int rxPin, int txPin, int baud) {
  port_ = port;
  txPin_ = txPin;
  baud_ = baud;
  dumpLen_ = 0;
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
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "UART config failed: %s", esp_err_to_name(err));
    uart_driver_delete(port);
    return err;
  }
  running_ = true;
  return ESP_OK;
}

esp_err_t Uart::sendUbx(uint8_t cls, uint8_t id, const uint8_t* payload, uint16_t len) {
  if (!canSend()) return ESP_ERR_INVALID_STATE;
  uint8_t frame[64];
  if (len > sizeof(frame) - 8) return ESP_ERR_INVALID_SIZE;
  size_t n = ubxFrame(cls, id, payload, len, frame);
  int written = uart_write_bytes(port_, (const char*)frame, n);
  uart_wait_tx_done(port_, pdMS_TO_TICKS(100));
  return written == (int)n ? ESP_OK : ESP_FAIL;
}

esp_err_t Uart::reduceSentences() {
  static const uint8_t OFF[] = {0x01, 0x02, 0x03, 0x05};   // NMEA GLL, GSA, GSV, VTG
  esp_err_t err = ESP_OK;
  for (uint8_t msg : OFF) {
    const uint8_t p[3] = {0xF0, msg, 0x00};   // UBX-CFG-MSG: class F0 (NMEA), id, rate 0 on this port
    esp_err_t e = sendUbx(0x06, 0x01, p, sizeof(p));
    if (e != ESP_OK) err = e;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  ESP_LOGI(TAG, "NMEA output reduced to RMC + GGA: %s", esp_err_to_name(err));
  return err;
}

esp_err_t Uart::setPowerSave(bool on) {
  const uint8_t p[2] = {0x08, (uint8_t)(on ? 0x01 : 0x00)};   // UBX-CFG-RXM: reserved = 8, lpMode
  esp_err_t err = sendUbx(0x06, 0x11, p, sizeof(p));
  ESP_LOGI(TAG, "power mode: %s (%s)", on ? "POWER SAVE" : "max performance", esp_err_to_name(err));
  return err;
}

esp_err_t Uart::sleep() {
  const uint8_t p[8] = {0, 0, 0, 0, 0x02, 0, 0, 0};   // UBX-RXM-PMREQ: duration 0 = until woken, flags = backup
  esp_err_t err = sendUbx(0x02, 0x41, p, sizeof(p));
  ESP_LOGI(TAG, "module to backup mode (sleep): %s", esp_err_to_name(err));
  return err;
}

esp_err_t Uart::wake() {
  if (!canSend()) return ESP_ERR_INVALID_STATE;
  static const uint8_t ff[16] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uart_write_bytes(port_, (const char*)ff, sizeof(ff));   // RX activity wakes the module
  uart_wait_tx_done(port_, pdMS_TO_TICKS(100));
  vTaskDelay(pdMS_TO_TICKS(150));                         // let it start before the next command
  uart_flush_input(port_);
  return ESP_OK;
}

void Uart::end() {
  if (!running_) return;
  uart_driver_delete(port_);
  running_ = false;
  parser_ = Parser();
  ESP_LOGI(TAG, "UART%d stopped", (int)port_);
}

bool Uart::poll(Fix& fix) {
  if (!running_) return false;
  uint8_t buf[128];
  bool changed = false;
  int n;
  while ((n = uart_read_bytes(port_, buf, sizeof(buf), 0)) > 0)
    for (int i = 0; i < n; i++) {
      if (dumpLen_ < sizeof(dump_)) dump_[dumpLen_++] = buf[i];
      changed |= parser_.feed((char)buf[i], fix);
    }
  return changed;
}

esp_err_t Uart::setBaud(int baud) {
  if (!running_) return ESP_ERR_INVALID_STATE;
  esp_err_t err = uart_set_baudrate(port_, (uint32_t)baud);
  if (err == ESP_OK) baud_ = baud;
  uart_flush_input(port_);
  parser_ = Parser();
  dumpLen_ = 0;
  return err;
}

size_t Uart::firstBytes(uint8_t* out, size_t max) const {
  size_t n = dumpLen_ < max ? dumpLen_ : max;
  memcpy(out, dump_, n);
  return n;
}

int Uart::autoBaud(Fix& fix, const int* rates, int count, int msPerRate) {
  for (int i = 0; i < count; i++) {
    setBaud(rates[i]);
    uint32_t before = fix.sentences, bytesBefore = fix.bytes;
    for (int t = 0; t < msPerRate; t += 50) {
      vTaskDelay(pdMS_TO_TICKS(50));
      poll(fix);
      if (fix.sentences - before >= 2) break;   // two good sentences are enough
    }
    uint32_t good = fix.sentences - before, bytes = fix.bytes - bytesBefore;
    ESP_LOGI(TAG, "baud %6d: %4u B, %u NMEA sentences%s", rates[i], (unsigned)bytes, (unsigned)good,
             good ? "  <- the module talks at this rate" : "");
    if (good) return rates[i];
  }
  setBaud(rates[0]);
  return 0;
}

}  // namespace gps
#endif
