// Pin map of the device - the only place where pins are defined.
// Keep in sync with the "Piny" table in the repo README.
#pragma once

// ---------------------------------------------------------------- VSPI (SPI3_HOST): E-Ink + SD card
#define PIN_VSPI_MOSI 23
#define PIN_VSPI_MISO 19
#define PIN_VSPI_SCK 18
#define PIN_EPD_CS 5
#define PIN_EPD_DC 33    // Data / Command
#define PIN_EPD_RST 32   // Reset
#define PIN_EPD_BUSY 34  // input-only pin - OK for BUSY
#define PIN_SD_CS 16     // NOT IN THE README YET - SD card CS on the same VSPI bus (GPIO4 is now LoRa CS);
                         // GPIO16/17 are free on ESP32-WROOM; change if wired elsewhere and add it to the README

// ---------------------------------------------------------------- HSPI (SPI2_HOST): LoRa & SIM
#define PIN_HSPI_MOSI 13
#define PIN_HSPI_MISO 12 // strapping pin! must be LOW at boot, otherwise the ESP32 won't start
#define PIN_HSPI_SCK 14
#define PIN_LORA_CS 4
#define PIN_SIM_CS 15    // strapping pin (boot log on/off) - fine as CS

// ---------------------------------------------------------------- I2C: accelerometer & gyro
#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22

// ---------------------------------------------------------------- GPS (UART0)
// GPIO1 / GPIO3 are UART0 = the USB console and flashing port.
// The GPS can only use them when the console is off (menuconfig: Component config ->
// ESP System Settings -> Channel for console output -> None) and must be unplugged for flashing.
#define GPS_UART UART_NUM_0
#define PIN_GPS_TX 1     // ESP TX (U0TXD) -> GPS RX
#define PIN_GPS_RX 3     // ESP RX (U0RXD) <- GPS TX

// ---------------------------------------------------------------- rotary encoder
#define PIN_ENC_A 27     // CLK
#define PIN_ENC_B 26     // DT
#define PIN_ENC_SW 25    // button
