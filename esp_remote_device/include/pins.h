// Pin map of the device - the only place where pins are defined.
// Keep in sync with the "Piny" table in the repo README.
#pragma once

// ---------------------------------------------------------------- HSPI (SPI2_HOST): E-Ink + SD card
#define PIN_HSPI_MOSI 13
#define PIN_HSPI_MISO 12 // used by the SD card; strapping pin! must be LOW at boot (see the note at the end)
#define PIN_HSPI_SCK 14
#define PIN_EPD_CS 4
#define PIN_SD_CS 15     // strapping pin (boot log on/off) - fine as CS
#define PIN_EPD_DC 33    // Data / Command
#define PIN_EPD_RST 32   // Reset
#define PIN_EPD_BUSY 34  // input-only pin - OK for BUSY

// ---------------------------------------------------------------- VSPI (SPI3_HOST): LoRa
#define PIN_VSPI_MOSI 23
#define PIN_VSPI_MISO 19
#define PIN_VSPI_SCK 18
#define PIN_LORA_CS 5    // strapping pin - fine as CS
#define PIN_LORA_DIO0 36 // VP, input-only - fine for DIO0 ("packet received")
#define PIN_LORA_RST -1  // not connected (no free output pin; the SX1278 has a pull-up on RESET)
#define LORA_SPI_HOST SPI3_HOST

// ---------------------------------------------------------------- I2C: barometer BMP280 (address 0x76 / 0x77)
#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22

// ---------------------------------------------------------------- GPS (UART2)
// UART2 on free pins, so the USB console (UART0, GPIO1/3) keeps working and flashing needs no unplugging.
// GPS TX -> ESP RX (GPIO35, input-only - fine for RX) is enough to read positions.
// ESP TX -> GPS RX (GPIO2) is used for energy saving: power save mode and sleep of the module.
// Set PIN_GPS_TX to -1 if that wire is not connected (the module then always runs at full power).
// GPIO2 is a strapping pin (must not be HIGH while flashing starts) - if flashing fails with
// "Wrong boot mode", unplug this wire for flashing.
#define GPS_UART UART_NUM_2
#define PIN_GPS_RX 35    // ESP RX <- GPS TX
#define PIN_GPS_TX 2     // ESP TX -> GPS RX

// ---------------------------------------------------------------- rotary encoder
#define PIN_ENC_A 27     // CLK
#define PIN_ENC_B 26     // DT
#define PIN_ENC_SW 25    // button

// ---------------------------------------------------------------- buttons (to GND, internal pull-ups)
// GPIO16/17 are free on ESP32-WROOM; on WROVER modules (with PSRAM) they are taken by the PSRAM.
#define PIN_BUTTON_1 16  // BACK   - return to the menu
#define PIN_BUTTON_2 17  // ACTION - menu: open, map: show my position (GPS on), tetris: drop

// Note on GPIO12: if it is HIGH at power-up, the ESP32 sets the flash voltage to 1.8 V and
// may not boot (garbage / reboot loop). SD card modules often have a pull-up on MISO.
// If the board does not start with the SD card connected, burn the flash voltage fuse once:
//   espefuse.py --port COMx set_flash_voltage 3.3V
