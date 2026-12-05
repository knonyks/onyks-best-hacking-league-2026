// A.M.D.G.

#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#include <RadioLib.h> 

#define LED_PIN     GPIO_NUM_2

#define LED_RED     GPIO_NUM_13
#define LED_GREEN   GPIO_NUM_12
#define LED_BLUE    GPIO_NUM_14

// SX1278 connections
#define LORA_NSS    5
#define LORA_DIO0   26
#define LORA_RST    25

// ESP32 SPI pins
static EspHal hal(
    18,          // SCK
    19,          // MISO
    23,          // MOSI
    SPI2_HOST,   // SPI peripheral
    1000000      // 1 MHz SPI clock
);

SX1278 radio = new Module(
    &hal,
    LORA_NSS,
    LORA_DIO0,
    LORA_RST,
    RADIOLIB_NC
);

extern "C" void app_main(void)
{
    gpio_reset_pin(LED_PIN);

    gpio_set_direction(LED_PIN, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_RED, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_GREEN, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_BLUE, GPIO_MODE_OUTPUT);

    printf("Initializing SX1278...\n");

    ConfigLoRa_t cfg;

    cfg.frequency = RADIOLIB_UNIT_MEGA(433);
    cfg.bandwidth = RADIOLIB_UNIT_KILO(125);
    cfg.spreadingFactor = 9;
    cfg.codingRate = 7;
    cfg.syncWord = RADIOLIB_LORA_SYNC_WORD_PRIVATE;
    cfg.power = 17;
    cfg.preambleLength = 8;

    int16_t state = radio.begin(cfg);

    if(state != RADIOLIB_ERR_NONE)
    {
        printf("LoRa init failed: %d\n", state);

        while(true)
        {
            gpio_set_level(LED_GREEN, 1);
            vTaskDelay(pdMS_TO_TICKS(100));

            gpio_set_level(LED_GREEN, 0);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }

    printf("LoRa initialized\n");

    while(true)
    {
        gpio_set_level(LED_PIN, 1);
        gpio_set_level(LED_RED, 1);

        state = radio.transmit("Wiadomosc");

        if(state == RADIOLIB_ERR_NONE)
        {
            printf("Sent: Wiadomosc\n");
        }
        else
        {
            printf("Transmit failed: %d\n", state);
        }

        vTaskDelay(pdMS_TO_TICKS(500));

        gpio_set_level(LED_PIN, 0);
        gpio_set_level(LED_RED, 0);

        vTaskDelay(pdMS_TO_TICKS(4500));
    }
}