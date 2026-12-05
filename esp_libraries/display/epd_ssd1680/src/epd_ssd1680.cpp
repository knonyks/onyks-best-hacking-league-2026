#include "epd_ssd1680.h"

#include <string.h>

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace epd {

static const char* TAG = "epd";
static const int CHUNK = 4000;   // max bytes per SPI transaction

esp_err_t Ssd1680::begin(const Pins& pins, bool rotate180) {
  pins_ = pins;
  rotate180_ = rotate180;

  gpio_config_t out = {};
  out.pin_bit_mask = (1ULL << pins.dc) | (1ULL << pins.rst);
  out.mode = GPIO_MODE_OUTPUT;
  ESP_ERROR_CHECK(gpio_config(&out));
  gpio_config_t in = {};
  in.pin_bit_mask = 1ULL << pins.busy;
  in.mode = GPIO_MODE_INPUT;
  ESP_ERROR_CHECK(gpio_config(&in));
  gpio_set_level((gpio_num_t)pins.rst, 1);

  spi_bus_config_t bus = {};
  bus.mosi_io_num = pins.mosi;
  bus.miso_io_num = -1;
  bus.sclk_io_num = pins.sck;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = CHUNK;
  esp_err_t err = spi_bus_initialize(pins.host, &bus, SPI_DMA_CH_AUTO);
  if (err == ESP_ERR_INVALID_STATE) err = ESP_OK;   // bus already set up (shared, e.g. with the SD card)
  if (err != ESP_OK) return err;

  spi_device_interface_config_t dev = {};
  dev.clock_speed_hz = 4 * 1000 * 1000;
  dev.mode = 0;
  dev.spics_io_num = pins.cs;
  dev.queue_size = 1;
  dev.flags = SPI_DEVICE_HALFDUPLEX;
  err = spi_bus_add_device(pins.host, &dev, &spi_);
  if (err != ESP_OK) return err;

  panel_ = (uint8_t*)heap_caps_malloc(PANEL_BYTES, MALLOC_CAP_DMA);
  return panel_ ? ESP_OK : ESP_ERR_NO_MEM;
}

void Ssd1680::reset() {
  gpio_set_level((gpio_num_t)pins_.rst, 1);
  vTaskDelay(pdMS_TO_TICKS(10));
  gpio_set_level((gpio_num_t)pins_.rst, 0);
  vTaskDelay(pdMS_TO_TICKS(10));
  gpio_set_level((gpio_num_t)pins_.rst, 1);
  vTaskDelay(pdMS_TO_TICKS(10));
}

esp_err_t Ssd1680::waitBusy(int timeoutMs) {
  int waited = 0;
  while (gpio_get_level((gpio_num_t)pins_.busy) == 1) {   // BUSY high = working
    vTaskDelay(pdMS_TO_TICKS(10));
    waited += 10;
    if (waited > timeoutMs) {
      ESP_LOGE(TAG, "BUSY timeout - check the BUSY/RST wiring");
      return ESP_ERR_TIMEOUT;
    }
  }
  return ESP_OK;
}

void Ssd1680::command(uint8_t cmd) {
  gpio_set_level((gpio_num_t)pins_.dc, 0);
  spi_transaction_t t = {};
  t.length = 8;
  t.tx_buffer = &cmd;
  spi_device_polling_transmit(spi_, &t);
}

void Ssd1680::data(const uint8_t* buf, int len) {
  gpio_set_level((gpio_num_t)pins_.dc, 1);
  while (len > 0) {
    int n = len > CHUNK ? CHUNK : len;
    spi_transaction_t t = {};
    t.length = n * 8;
    t.tx_buffer = buf;
    spi_device_polling_transmit(spi_, &t);
    buf += n;
    len -= n;
  }
}

esp_err_t Ssd1680::initPanel() {
  reset();
  if (waitBusy(1000) != ESP_OK) return ESP_ERR_TIMEOUT;
  command(0x12);                                   // software reset
  if (waitBusy(1000) != ESP_OK) return ESP_ERR_TIMEOUT;

  command(0x01);                                   // driver output control: 296 gate lines
  data1(0x27); data1(0x01); data1(0x00);
  command(0x11);                                   // data entry: X+, Y+
  data1(0x03);
  command(0x44);                                   // RAM X range: bytes 0..15 (128 px)
  data1(0x00); data1(0x0F);
  command(0x45);                                   // RAM Y range: 0..295
  data1(0x00); data1(0x00); data1(0x27); data1(0x01);
  command(0x3C);                                   // border waveform
  data1(0x05);
  command(0x21);                                   // display update control
  data1(0x00); data1(0x80);
  command(0x18);                                   // internal temperature sensor
  data1(0x80);
  command(0x4E);                                   // RAM X counter
  data1(0x00);
  command(0x4F);                                   // RAM Y counter
  data1(0x00); data1(0x00);
  return waitBusy(1000);
}

esp_err_t Ssd1680::show(const uint8_t* image) {
  if (!spi_ || !panel_) return ESP_ERR_INVALID_STATE;
  landscapeToPanel(image, panel_, rotate180_);

  esp_err_t err = initPanel();                     // the panel sleeps between refreshes
  if (err != ESP_OK) return err;

  command(0x24);                                   // black/white RAM
  data(panel_, PANEL_BYTES);
  command(0x4E); data1(0x00);
  command(0x4F); data1(0x00); data1(0x00);
  command(0x26);                                   // "previous" RAM (same image)
  data(panel_, PANEL_BYTES);

  command(0x22);                                   // full update with the built-in waveform
  data1(0xF7);
  command(0x20);
  err = waitBusy(10000);

  command(0x10);                                   // deep sleep (woken by reset next time)
  data1(0x01);
  return err;
}

}  // namespace epd
