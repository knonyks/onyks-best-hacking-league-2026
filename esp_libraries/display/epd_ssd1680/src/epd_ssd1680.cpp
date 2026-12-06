#include "epd_ssd1680.h"

#include <string.h>

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace epd {

static const char* TAG = "epd";
static const int CHUNK = 4000;   // max bytes per SPI transaction

esp_err_t Ssd1680::begin(const Pins& pins, bool rotate180) {
  pins_ = pins;
  rotate180_ = rotate180;
  ESP_LOGI(TAG, "init: SPI host %d, SCK %d, MOSI %d, CS %d, DC %d, RST %d, BUSY %d", (int)pins.host, pins.sck,
           pins.mosi, pins.cs, pins.dc, pins.rst, pins.busy);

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
  if (err == ESP_ERR_INVALID_STATE) {               // bus already set up (shared, e.g. with the SD card)
    ESP_LOGI(TAG, "SPI bus already initialized - sharing it");
    err = ESP_OK;
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "spi_bus_initialize failed: %s", esp_err_to_name(err));
    return err;
  }

  spi_device_interface_config_t dev = {};
  dev.clock_speed_hz = 4 * 1000 * 1000;
  dev.mode = 0;
  dev.spics_io_num = pins.cs;
  dev.queue_size = 1;
  dev.flags = SPI_DEVICE_HALFDUPLEX;
  err = spi_bus_add_device(pins.host, &dev, &spi_);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "spi_bus_add_device failed: %s", esp_err_to_name(err));
    return err;
  }

  panel_ = (uint8_t*)heap_caps_malloc(PANEL_BYTES, MALLOC_CAP_DMA);
  prev_ = (uint8_t*)heap_caps_malloc(PANEL_BYTES, MALLOC_CAP_DMA);
  if (!panel_ || !prev_) {
    ESP_LOGE(TAG, "out of DMA memory for the panel buffers (2 x %d B)", PANEL_BYTES);
    return ESP_ERR_NO_MEM;
  }
  ESP_LOGI(TAG, "init OK, BUSY pin is now %d (0 = idle)", gpio_get_level((gpio_num_t)pins.busy));
  return ESP_OK;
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
      ESP_LOGE(TAG, "BUSY stuck high for %d ms - check BUSY/RST wiring and 3.3 V power of the display",
               timeoutMs);
      return ESP_ERR_TIMEOUT;
    }
  }
  ESP_LOGD(TAG, "BUSY released after %d ms", waited);
  return ESP_OK;
}

void Ssd1680::ramStart() {
  command(0x4E); data1(0x00);                      // RAM X counter
  command(0x4F); data1(0x00); data1(0x00);         // RAM Y counter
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
  if (waitBusy(1000) != ESP_OK) {
    ESP_LOGE(TAG, "panel not responding after hardware reset");
    return ESP_ERR_TIMEOUT;
  }
  command(0x12);                                   // software reset
  if (waitBusy(1000) != ESP_OK) {
    ESP_LOGE(TAG, "panel not responding after software reset (0x12)");
    return ESP_ERR_TIMEOUT;
  }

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
  if (!spi_ || !panel_) {
    ESP_LOGE(TAG, "show() before a successful begin()");
    return ESP_ERR_INVALID_STATE;
  }
  int64_t t0 = esp_timer_get_time();
  convert(image);

  esp_err_t err = initPanel();                     // the panel sleeps between refreshes
  if (err != ESP_OK) return err;
  ESP_LOGI(TAG, "panel initialized, sending image (%d B x 2)", PANEL_BYTES);

  command(0x24);                                   // black/white RAM
  data(panel_, PANEL_BYTES);
  ramStart();
  command(0x26);                                   // "previous" RAM (same image)
  data(panel_, PANEL_BYTES);

  command(0x22);                                   // full update with the built-in waveform
  data1(0xF7);
  command(0x20);
  int64_t t1 = esp_timer_get_time();
  err = waitBusy(10000);
  int64_t t2 = esp_timer_get_time();
  if (err == ESP_OK)
    ESP_LOGI(TAG, "refresh done: transfer %d ms, refresh %d ms", (int)((t1 - t0) / 1000), (int)((t2 - t1) / 1000));
  else
    ESP_LOGE(TAG, "refresh did not finish (BUSY timeout)");
  if (err == ESP_OK && (t2 - t1) < 200000)
    ESP_LOGW(TAG, "refresh took only %d ms - a real refresh takes ~2-3 s; is BUSY connected?",
             (int)((t2 - t1) / 1000));

  command(0x10);                                   // deep sleep (woken by reset next time)
  data1(0x01);
  asleep_ = true;
  if (err == ESP_OK) {
    memcpy(prev_, panel_, PANEL_BYTES);
    hasPrev_ = true;
  }
  return err;
}

esp_err_t Ssd1680::showPartial(const uint8_t* image) {
  if (!spi_ || !panel_) {
    ESP_LOGE(TAG, "showPartial() before a successful begin()");
    return ESP_ERR_INVALID_STATE;
  }
  if (!hasPrev_) return show(image);               // nothing to compare with yet
  int64_t t0 = esp_timer_get_time();
  convert(image);

  esp_err_t err;
  if (asleep_) {
    err = initPanel();
    if (err != ESP_OK) return err;
    asleep_ = false;
  }
  command(0x3C);                                   // border: keep as it is (no flashing)
  data1(0x80);
  ramStart();
  command(0x26);                                   // "previous" RAM = what is on the screen now
  data(prev_, PANEL_BYTES);
  ramStart();
  command(0x24);                                   // new image
  data(panel_, PANEL_BYTES);

  command(0x22);                                   // partial update (display mode 2)
  data1(EPD_PARTIAL_UPDATE_CTRL);
  command(0x20);
  int64_t t1 = esp_timer_get_time();
  err = waitBusy(5000);
  int64_t t2 = esp_timer_get_time();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "partial refresh did not finish (BUSY timeout)");
    asleep_ = true;                                // force a full re-init next time
    return err;
  }
  memcpy(prev_, panel_, PANEL_BYTES);
  ESP_LOGI(TAG, "partial refresh done: transfer %d ms, refresh %d ms", (int)((t1 - t0) / 1000),
           (int)((t2 - t1) / 1000));
  return ESP_OK;
}

void Ssd1680::sleep() {
  if (!spi_ || asleep_) return;
  command(0x10);                                   // deep sleep
  data1(0x01);
  asleep_ = true;
  ESP_LOGD(TAG, "panel asleep");
}

}  // namespace epd
