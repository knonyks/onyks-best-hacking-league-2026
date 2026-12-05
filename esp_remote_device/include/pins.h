// Pin map of the device - the only place where pins are defined.
// Keep in sync with the "Piny" table in the repo README.
#pragma once

// ---------------------------------------------------------------- VSPI (SPI3_HOST): E-Ink
#define PIN_VSPI_MOSI 23
#define PIN_VSPI_MISO 19 // not used by the E-Ink (it only receives)
#define PIN_VSPI_SCK 18
#define PIN_EPD_CS 5
#define PIN_EPD_DC 33    // Data / Command
#define PIN_EPD_RST 32   // Reset
#define PIN_EPD_BUSY 34  // input-only pin - OK for BUSY

// ---------------------------------------------------------------- HSPI (SPI2_HOST): LoRa + SD card
// ("SIM" in the README = the SD card reader)
#define PIN_HSPI_MOSI 13
#define PIN_HSPI_MISO 12 // strapping pin! must be LOW at boot (see the note at the end)
#define PIN_HSPI_SCK 14
#define PIN_LORA_CS 4    // must be held HIGH while the SD card is used (shared bus)
#define PIN_SD_CS 15     // SD card ("SIM" in the README); strapping pin (boot log on/off) - fine as CS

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

// Note on GPIO12: if it is HIGH at power-up, the ESP32 sets the flash voltage to 1.8 V and
// may not boot (garbage / reboot loop). SD card modules often have a pull-up on MISO.
// If the board does not start with the SD module connected, burn the flash voltage fuse once:
//   espefuse.py --port COMx set_flash_voltage 3.3V
