#include "baro_bmp280.h"

#include <math.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char* TAG = "baro";
static const int I2C_TIMEOUT_MS = 50;

bool Bmp280::readRegs(uint8_t reg, uint8_t* out, size_t n) {
  return i2c_master_transmit_receive(dev_, &reg, 1, out, n, I2C_TIMEOUT_MS) == ESP_OK;
}

bool Bmp280::writeReg(uint8_t reg, uint8_t v) {
  uint8_t b[2] = {reg, v};
  return i2c_master_transmit(dev_, b, 2, I2C_TIMEOUT_MS) == ESP_OK;
}

bool Bmp280::begin(int sda, int scl) {
  if (!bus_) {
    i2c_master_bus_config_t bc = {};
    bc.i2c_port = I2C_NUM_0;
    bc.sda_io_num = (gpio_num_t)sda;
    bc.scl_io_num = (gpio_num_t)scl;
    bc.clk_source = I2C_CLK_SRC_DEFAULT;
    bc.glitch_ignore_cnt = 7;
    bc.flags.enable_internal_pullup = true;   // BMP280 modules usually have their own pull-ups too
    esp_err_t err = i2c_new_master_bus(&bc, &bus_);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "I2C bus: %s", esp_err_to_name(err));
      bus_ = nullptr;
      return false;
    }
  }
  uint8_t addr = 0;
  static const uint8_t ADDRS[] = {0x76, 0x77};
  for (uint8_t a : ADDRS)
    if (i2c_master_probe(bus_, a, I2C_TIMEOUT_MS) == ESP_OK) {
      addr = a;
      break;
    }
  if (!addr) {
    ESP_LOGW(TAG, "no BMP280 at 0x76 / 0x77 (SDA %d, SCL %d)", sda, scl);
    return false;
  }
  i2c_device_config_t dc = {};
  dc.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  dc.device_address = addr;
  dc.scl_speed_hz = 400000;
  if (i2c_master_bus_add_device(bus_, &dc, &dev_) != ESP_OK) {
    dev_ = nullptr;
    return false;
  }

  uint8_t id = 0;
  if (!readRegs(0xD0, &id, 1) || (id != 0x58 && id != 0x56 && id != 0x57 && id != 0x60)) {
    ESP_LOGW(TAG, "device at 0x%02X is not a BMP280/BME280 (chip id 0x%02X)", addr, id);
    i2c_master_bus_rm_device(dev_);
    dev_ = nullptr;
    return false;
  }
  writeReg(0xE0, 0xB6);   // soft reset
  vTaskDelay(pdMS_TO_TICKS(10));

  uint8_t c[24];
  if (!readRegs(0x88, c, sizeof(c))) {
    ESP_LOGW(TAG, "cannot read the calibration");
    i2c_master_bus_rm_device(dev_);
    dev_ = nullptr;
    return false;
  }
  auto u16 = [&](int i) { return (uint16_t)(c[i] | (c[i + 1] << 8)); };
  auto s16 = [&](int i) { return (int16_t)u16(i); };
  T1_ = u16(0), T2_ = s16(2), T3_ = s16(4);
  P1_ = u16(6), P2_ = s16(8), P3_ = s16(10), P4_ = s16(12), P5_ = s16(14);
  P6_ = s16(16), P7_ = s16(18), P8_ = s16(20), P9_ = s16(22);

  writeReg(0xF5, 0x90);   // standby 500 ms, IIR filter x16
  writeReg(0xF4, 0x57);   // temperature x2, pressure x16, normal mode
  vTaskDelay(pdMS_TO_TICKS(50));   // first measurement
  ESP_LOGI(TAG, "%s at 0x%02X", id == 0x60 ? "BME280" : "BMP280", addr);
  return true;
}

// Compensation formulas from the BMP280 datasheet (floating point version).
bool Bmp280::read(float& hPa, float& tempC) {
  if (!dev_) return false;
  uint8_t d[6];
  if (!readRegs(0xF7, d, sizeof(d))) return false;
  int32_t adcP = (int32_t)((d[0] << 12) | (d[1] << 4) | (d[2] >> 4));
  int32_t adcT = (int32_t)((d[3] << 12) | (d[4] << 4) | (d[5] >> 4));
  if (adcT == 0x80000 || adcP == 0x80000) return false;   // no measurement yet (reset value)

  double v1 = (adcT / 16384.0 - T1_ / 1024.0) * T2_;
  double v2 = (adcT / 131072.0 - T1_ / 8192.0) * (adcT / 131072.0 - T1_ / 8192.0) * T3_;
  double tFine = v1 + v2;
  tempC = (float)(tFine / 5120.0);

  v1 = tFine / 2.0 - 64000.0;
  v2 = v1 * v1 * P6_ / 32768.0;
  v2 = v2 + v1 * P5_ * 2.0;
  v2 = v2 / 4.0 + P4_ * 65536.0;
  v1 = (P3_ * v1 * v1 / 524288.0 + P2_ * v1) / 524288.0;
  v1 = (1.0 + v1 / 32768.0) * P1_;
  if (v1 == 0) return false;
  double p = 1048576.0 - adcP;
  p = (p - v2 / 4096.0) * 6250.0 / v1;
  v1 = P9_ * p * p / 2147483648.0;
  v2 = p * P8_ / 32768.0;
  p = p + (v1 + v2 + P7_) / 16.0;   // Pa
  hPa = (float)(p / 100.0);
  return hPa > 300 && hPa < 1100;   // sensor range
}

float Bmp280::altitudeM(float hPa, float seaLevelHPa) {
  return 44330.0f * (1.0f - powf(hPa / seaLevelHPa, 0.1903f));
}

// ---------------------------------------------------------------- trend
void PressureTrend::add(float hPa, uint32_t nowMs) {
  if (count_ > 0) {
    int last = (head_ + SLOTS - 1) % SLOTS;
    if (nowMs - t_[last] < SAMPLE_MS) return;   // one sample per SAMPLE_MS
  }
  p_[head_] = hPa;
  t_[head_] = nowMs;
  head_ = (head_ + 1) % SLOTS;
  if (count_ < SLOTS) count_++;
}

bool PressureTrend::change3h(float& out) const {
  if (count_ < 2) return false;
  int newest = (head_ + SLOTS - 1) % SLOTS;
  int oldest = count_ < SLOTS ? 0 : head_;
  uint32_t span = t_[newest] - t_[oldest];
  if (span < MIN_SPAN_MS) return false;
  out = (p_[newest] - p_[oldest]) * (3.0f * 3600000.0f / span);
  return true;
}
