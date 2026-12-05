#include "sd_probe.h"

#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char* TAG = "sd_probe";

static spi_device_handle_t s_dev = nullptr;
static int s_cs = -1;

// One byte in, one byte out (SPI mode 0, 400 kHz).
static uint8_t xfer(uint8_t out) {
  spi_transaction_t t = {};
  t.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA;
  t.length = 8;
  t.tx_data[0] = out;
  if (spi_device_polling_transmit(s_dev, &t) != ESP_OK) return 0xEE;
  return t.rx_data[0];
}

static void csLevel(int level) { gpio_set_level((gpio_num_t)s_cs, level); }

static void hex(char* out, size_t cap, const uint8_t* b, int n) {
  out[0] = 0;
  for (int i = 0; i < n; i++) {
    size_t len = strlen(out);
    snprintf(out + len, cap - len, "%02X ", b[i]);
  }
}

// Sends a command; returns R1 (0xFF = no answer). rx gets every byte read after the command.
static uint8_t command(uint8_t cmd, uint32_t arg, uint8_t crc, uint8_t* extra, int extraLen, uint8_t* rx,
                       int* rxLen) {
  csLevel(0);
  xfer(0xFF);
  uint8_t frame[6] = {(uint8_t)(0x40 | cmd), (uint8_t)(arg >> 24), (uint8_t)(arg >> 16), (uint8_t)(arg >> 8),
                      (uint8_t)arg, crc};
  for (uint8_t b : frame) xfer(b);
  uint8_t r1 = 0xFF;
  int n = 0;
  for (int i = 0; i < 10; i++) {   // the answer comes within 8 bytes
    uint8_t b = xfer(0xFF);
    rx[n++] = b;
    if (b != 0xFF) {
      r1 = b;
      break;
    }
  }
  for (int i = 0; i < extraLen; i++) {
    extra[i] = xfer(0xFF);
    rx[n++] = extra[i];
  }
  csLevel(1);
  xfer(0xFF);
  *rxLen = n;
  return r1;
}

// MISO level with pull-up and pull-down, card deselected.
static void misoLineTest(int pinMiso) {
  gpio_set_pull_mode((gpio_num_t)pinMiso, GPIO_PULLUP_ONLY);
  vTaskDelay(pdMS_TO_TICKS(2));
  int up = gpio_get_level((gpio_num_t)pinMiso);
  gpio_set_pull_mode((gpio_num_t)pinMiso, GPIO_PULLDOWN_ONLY);
  vTaskDelay(pdMS_TO_TICKS(2));
  int down = gpio_get_level((gpio_num_t)pinMiso);
  gpio_set_pull_mode((gpio_num_t)pinMiso, GPIO_PULLUP_ONLY);

  ESP_LOGI(TAG, "MISO line test (card deselected): with pull-up = %d, with pull-down = %d", up, down);
  if (up == 1 && down == 0)
    ESP_LOGI(TAG, "  -> MISO is free (nothing drives it) - normal");
  else if (up == 1 && down == 1)
    ESP_LOGI(TAG, "  -> MISO is held HIGH (pull-up resistor on the module) - normal for most SD modules");
  else if (up == 0 && down == 0)
    ESP_LOGE(TAG, "  -> MISO is held LOW: short to GND, or ANOTHER device (E-Ink?) drives MISO all the time!");
  else
    ESP_LOGW(TAG, "  -> MISO follows the opposite pull - unusual, check the wire");
}

bool sdProbe(spi_host_device_t host, int pinMiso, int pinMosi, int pinSck, int pinCs) {
  ESP_LOGI(TAG, "================ SD card diagnostics ================");
  ESP_LOGI(TAG, "bus %d: MISO %d (card DO), MOSI %d (card DI), SCK %d (card CLK), CS %d", (int)host, pinMiso,
           pinMosi, pinSck, pinCs);
  ESP_LOGI(TAG, "levels now: MISO=%d MOSI=%d SCK=%d CS=%d", gpio_get_level((gpio_num_t)pinMiso),
           gpio_get_level((gpio_num_t)pinMosi), gpio_get_level((gpio_num_t)pinSck),
           gpio_get_level((gpio_num_t)pinCs));

  // manual CS so the card can be clocked with CS high (required before CMD0)
  s_cs = pinCs;
  gpio_config_t cs = {};
  cs.pin_bit_mask = 1ULL << pinCs;
  cs.mode = GPIO_MODE_OUTPUT;
  gpio_config(&cs);
  csLevel(1);

  misoLineTest(pinMiso);

  spi_device_interface_config_t dev = {};
  dev.clock_speed_hz = 400 * 1000;
  dev.mode = 0;
  dev.spics_io_num = -1;
  dev.queue_size = 1;
  esp_err_t err = spi_bus_add_device(host, &dev, &s_dev);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "cannot add a test device to the SPI bus: %s", esp_err_to_name(err));
    ESP_LOGE(TAG, "VERDICT: SPI bus not initialized for the SD card");
    return false;
  }

  // 1) at least 74 clocks with CS high -> card switches to SPI mode
  for (int i = 0; i < 10; i++) xfer(0xFF);
  ESP_LOGI(TAG, "sent 80 wake-up clocks with CS high");

  // 2) CMD0 = reset, expected R1 = 0x01 (idle)
  uint8_t rx[32], extra[8];
  char buf[120];
  int n = 0;
  uint8_t r1 = 0xFF;
  for (int attempt = 1; attempt <= 5; attempt++) {
    r1 = command(0, 0, 0x95, extra, 0, rx, &n);
    hex(buf, sizeof(buf), rx, n);
    ESP_LOGI(TAG, "CMD0 attempt %d: received [ %s] -> R1 = 0x%02X", attempt, buf, r1);
    if (r1 == 0x01) break;
    vTaskDelay(pdMS_TO_TICKS(20));
  }

  const char* verdict = nullptr;
  bool ok = false;
  if (r1 == 0x01) {
    ESP_LOGI(TAG, "  -> CMD0 OK: the card answers, SCK/MOSI/MISO/CS and power work");
    ok = true;
  } else if (r1 == 0xFF) {
    ESP_LOGE(TAG, "  -> NO ANSWER (only 0xFF): the card is silent");
    verdict = "card does not answer: card not inserted, no power on the module, wrong CS pin, "
              "or MISO (card DO) not connected to the ESP";
  } else if (r1 == 0x00) {
    ESP_LOGE(TAG, "  -> only 0x00: MISO is stuck LOW");
    verdict = "MISO stuck LOW: short to GND or another device (E-Ink) driving MISO";
  } else if (r1 == 0xEE) {
    verdict = "SPI transfer error on the ESP side";
  } else {
    ESP_LOGE(TAG, "  -> GARBAGE 0x%02X instead of 0x01", r1);
    verdict = "card answers with garbage: unstable power (module with a regulator needs 5 V on VCC!), "
              "MISO/MOSI swapped, long/loose wires, or another device disturbing MISO";
  }

  // 3) CMD8 = interface condition (voltage check), expected 01 00 00 01 AA
  if (ok) {
    r1 = command(8, 0x1AA, 0x87, extra, 4, rx, &n);
    hex(buf, sizeof(buf), rx, n);
    ESP_LOGI(TAG, "CMD8: received [ %s] -> R1 = 0x%02X", buf, r1);
    if (r1 == 0x01 && extra[2] == 0x01 && extra[3] == 0xAA) {
      ESP_LOGI(TAG, "  -> CMD8 OK: SD v2 card (SDHC/SDXC), voltage accepted, echo 0xAA correct");
    } else if (r1 == 0x05) {
      ESP_LOGW(TAG, "  -> old SD v1 / MMC card (does not know CMD8) - should still work");
    } else {
      ESP_LOGE(TAG, "  -> CMD8 answer is wrong (expected 01 00 00 01 AA)");
      verdict = "card wakes up but CMD8 fails: data corrupted on the way - power (5 V for modules with a "
                "regulator), wire quality, or another device on MISO";
      ok = false;
    }
  }

  // 4) CMD58 = read OCR (supported voltages)
  if (ok) {
    r1 = command(58, 0, 0xFD, extra, 4, rx, &n);
    hex(buf, sizeof(buf), rx, n);
    uint32_t ocr = ((uint32_t)extra[0] << 24) | ((uint32_t)extra[1] << 16) | ((uint32_t)extra[2] << 8) | extra[3];
    ESP_LOGI(TAG, "CMD58: received [ %s] -> R1 = 0x%02X, OCR = 0x%08X", buf, r1, (unsigned)ocr);
    if ((r1 & 0xFE) == 0 && (ocr & 0x00300000))
      ESP_LOGI(TAG, "  -> card supports 3.2-3.4 V - OK");
    else
      ESP_LOGW(TAG, "  -> unexpected OCR - the card may be damaged or the data corrupted");
  }

  spi_bus_remove_device(s_dev);
  s_dev = nullptr;
  csLevel(1);

  if (ok)
    ESP_LOGI(TAG, "VERDICT: hardware OK - the card talks correctly. If mounting still fails, it is the "
                  "filesystem: format the card as FAT32 (not exFAT).");
  else
    ESP_LOGE(TAG, "VERDICT: %s", verdict);
  ESP_LOGI(TAG, "=====================================================");
  return ok;
}
