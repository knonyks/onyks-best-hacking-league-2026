// baro_bmp280 - barometer BMP280 (also BME280, without humidity) on I2C, address 0x76 or 0x77.
//   Bmp280 baro;
//   baro.begin(SDA, SCL);               // false = not found (the device works without it)
//   float hPa, tempC; baro.read(hPa, tempC);
// The sensor runs in normal mode (a measurement every 0.5 s, IIR filter x16), so read() never waits.
//
// PressureTrend: pressure change over 3 h (weather forecast without any network):
// a fall of >= 3 hPa / 3 h usually means a storm / strong wind is coming.
#pragma once
#include <stdint.h>

#include "driver/i2c_master.h"

class Bmp280 {
 public:
  bool begin(int sda, int scl);
  bool ok() const { return dev_ != nullptr; }
  bool read(float& hPa, float& tempC);
  // Altitude from the pressure with the standard atmosphere (sea level 1013.25 hPa): a weather
  // change of 1 hPa moves it by ~8 m - fine for "how high am I" on the terrain map.
  static float altitudeM(float hPa, float seaLevelHPa = 1013.25f);

 private:
  bool readRegs(uint8_t reg, uint8_t* out, size_t n);
  bool writeReg(uint8_t reg, uint8_t v);

  i2c_master_bus_handle_t bus_ = nullptr;
  i2c_master_dev_handle_t dev_ = nullptr;
  uint16_t T1_ = 0, P1_ = 0;
  int16_t T2_ = 0, T3_ = 0, P2_ = 0, P3_ = 0, P4_ = 0, P5_ = 0, P6_ = 0, P7_ = 0, P8_ = 0, P9_ = 0;
};

class PressureTrend {
 public:
  static const uint32_t SAMPLE_MS = 10 * 60 * 1000;   // one sample per 10 min
  static const int SLOTS = 19;                         // 3 h of samples (+ the current one)
  static const uint32_t MIN_SPAN_MS = 60 * 60 * 1000;  // trend known after 1 h (scaled to 3 h)

  void add(float hPa, uint32_t nowMs);
  // Change in hPa per 3 h (negative = falling); false = not enough history yet.
  bool change3h(float& out) const;

 private:
  float p_[SLOTS] = {};
  uint32_t t_[SLOTS] = {};
  int count_ = 0, head_ = 0;
};
