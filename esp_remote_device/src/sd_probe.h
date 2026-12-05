// Low-level SD card diagnostics over SPI.
//
// Talks to the card directly (CMD0, CMD8, CMD58) before the normal mount, logs the raw
// bytes it gets back and explains them, ending with one "VERDICT" line.
#pragma once
#include "driver/spi_common.h"

// Call after spi_bus_initialize() of the card's bus and before esp_vfs_fat_sdspi_mount().
// Returns true if the card answered correctly (CMD0 -> 0x01).
bool sdProbe(spi_host_device_t host, int pinMiso, int pinMosi, int pinSck, int pinCs);
