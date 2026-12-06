#ifdef ESP_PLATFORM
#include "bunker_radio.h"

#include <RadioLib.h>

#include "driver/gpio.h"
#include "esp_log.h"

namespace bunker {

static const char* TAG = "lora";

int16_t Radio::begin(const RadioPins& p, const RadioConfig& cfg) {
  ESP_LOGI(TAG, "SX1278: SPI host %d (SCK %d, MISO %d, MOSI %d), NSS %d, DIO0 %d, RST %d", (int)p.host, p.sck, p.miso,
           p.mosi, p.nss, p.dio0, p.rst);
  dio0_ = p.dio0;
  if (!hal_) hal_ = new EspHal((int8_t)p.sck, (int8_t)p.miso, (int8_t)p.mosi, p.host, cfg.spiClockHz);
  if (!radio_)
    radio_ = new SX1278(new Module(hal_, (uint32_t)p.nss, (uint32_t)p.dio0,
                                   p.rst < 0 ? RADIOLIB_NC : (uint32_t)p.rst, RADIOLIB_NC));

  ConfigLoRa_t c;
  c.frequency = cfg.frequencyHz;
  c.bandwidth = cfg.bandwidthHz;
  c.spreadingFactor = cfg.spreadingFactor;
  c.codingRate = cfg.codingRate;
  c.syncWord = RADIOLIB_LORA_SYNC_WORD_PRIVATE;
  c.power = cfg.powerDbm;
  c.preambleLength = cfg.preamble;
  int16_t state = radio_->begin(c);
  ok_ = state == RADIOLIB_ERR_NONE;
  if (ok_)
    ESP_LOGI(TAG, "SX1278 OK: %.1f MHz, BW %.0f kHz, SF%u, CR 4/%u, %d dBm", cfg.frequencyHz / 1e6,
             cfg.bandwidthHz / 1e3, cfg.spreadingFactor, cfg.codingRate, cfg.powerDbm);
  else
    ESP_LOGE(TAG, "SX1278 init FAILED: %d (-2 = chip not found: check NSS/SCK/MISO/MOSI wiring and 3.3 V)", state);
  return state;
}

int16_t Radio::transmit(const uint8_t* data, size_t len) {
  if (!ok_) return RADIOLIB_ERR_CHIP_NOT_FOUND;
  return radio_->transmit(data, len);
}

int16_t Radio::startReceive() {
  if (!ok_) return RADIOLIB_ERR_CHIP_NOT_FOUND;
  return radio_->startReceive();
}

bool Radio::poll(Packet& pkt, int16_t* error) {
  if (error) *error = RADIOLIB_ERR_NONE;
  if (!ok_ || gpio_get_level((gpio_num_t)dio0_) == 0) return false;   // DIO0 = 1: packet received
  size_t len = radio_->getPacketLength();
  if (len > MAX_PAYLOAD) len = MAX_PAYLOAD;
  int16_t state = radio_->readData(pkt.data, len);
  bool good = state == RADIOLIB_ERR_NONE;
  if (good) {
    pkt.len = len;
    pkt.rssi = radio_->getRSSI();
    pkt.snr = radio_->getSNR();
  } else if (error) {
    *error = state;
  }
  radio_->startReceive();   // ready for the next packet
  return good;
}

}  // namespace bunker
#endif
