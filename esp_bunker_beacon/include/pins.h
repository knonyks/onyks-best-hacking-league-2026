// Pin map of the bunker beacon (transmitter) - the only place where its pins are defined.
// Same LoRa wiring as the receiver (esp_remote_device/include/pins.h), so both use identical boards.
#pragma once

// ---------------------------------------------------------------- VSPI (SPI3_HOST): LoRa SX1278
#define PIN_VSPI_MOSI 23
#define PIN_VSPI_MISO 19
#define PIN_VSPI_SCK 18
#define PIN_LORA_CS 5
#define PIN_LORA_DIO0 36 // input-only - fine for DIO0 (TxDone: transmit() waits for it)
#define PIN_LORA_RST -1  // not connected (the SX1278 has a pull-up on RESET)
#define LORA_SPI_HOST SPI3_HOST

// ---------------------------------------------------------------- I2C: OLED 1.3" SH1106 128x64 (address 0x3C)
// Status of the bunker: id, position, incidents, frames sent. Not connected = the beacon works without it.
#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22

// ---------------------------------------------------------------- status LED
// Lit while a frame is being sent. GPIO2 = the blue LED of most ESP32 DevKit boards; -1 = none.
#define PIN_LED 2
