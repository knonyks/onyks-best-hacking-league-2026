// A.M.D.G.

#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#include <RadioLib.h>
#define LORA_TX  // LORA_TX or LORA_RX
 

#define LED_PIN     GPIO_NUM_2
#define LED_RED     GPIO_NUM_13
#define LED_GREEN   GPIO_NUM_12
#define LED_BLUE    GPIO_NUM_14

// SX1278 connections
#define LORA_NSS    5
#define LORA_DIO0   26
#define LORA_RST    25
#define num_of_incidents 48 // wtedy ramka 248 Bajtow

char str[256];

struct protocol_t{
    uint8_t bunkier_id;
    uint16_t bunkier_cordinates[3];
    uint8_t incident_description[num_of_incidents]; 
    uint16_t incident_cordinates[2*num_of_incidents];
    uint8_t control_sum; 

    
};
// ESP32 SPI pins
static EspHal hal(
    18,         // SCK
    19,         // MISO
    23,         // MOSI
    SPI2_HOST,
    1000000
);

SX1278 radio = new Module(
    &hal,
    LORA_NSS,
    LORA_DIO0,
    LORA_RST,
    RADIOLIB_NC
);

static int initLoRa()
{
    printf("Initializing SX1278...\n");
 

    ConfigLoRa_t cfg;

    cfg.frequency       = RADIOLIB_UNIT_MEGA(433);
    cfg.bandwidth       = RADIOLIB_UNIT_KILO(125);
    cfg.spreadingFactor = 9;
    cfg.codingRate      = 7;
    cfg.syncWord        = RADIOLIB_LORA_SYNC_WORD_PRIVATE;
    cfg.power           = 17;
    cfg.preambleLength  = 8;

    int16_t state = radio.begin(cfg);

    if(state != RADIOLIB_ERR_NONE)
    {
        printf("LoRa init failed: %d\n", state);

        while(1)
        {
            gpio_set_level(LED_GREEN, 1);
            vTaskDelay(pdMS_TO_TICKS(100));

            gpio_set_level(LED_GREEN, 0);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }

    printf("LoRa initialized\n");
    return state;
}

extern "C" void app_main(void)
{
    gpio_reset_pin(LED_PIN);

    gpio_set_direction(LED_PIN, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_RED, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_GREEN, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_BLUE, GPIO_MODE_OUTPUT);

    initLoRa();

#ifdef LORA_TX

    printf("MODE: TRANSMITTER\n");
    uint16_t counter=0;
    char buf[16];
    while(1)
    {
        gpio_set_level(LED_RED, 1);
        gpio_set_level(LED_PIN, 1);
        itoa(counter++, buf, 10); 
        strcpy(str, "Cyfrowa Banda Swirow ONYKS ");
        strcat(str, buf);
        int16_t state =
            radio.transmit(str, strlen(str));

        if(state == RADIOLIB_ERR_NONE)
        {
            printf("Packet sent\n");
        }
        else
        {
            printf("Transmit failed: %d\n", state);
        }

        gpio_set_level(LED_RED, 0);
        gpio_set_level(LED_PIN, 0);

        vTaskDelay(pdMS_TO_TICKS(1000));
    }

#elif defined(LORA_RX)

    printf("MODE: RECEIVER\n");

   
    uint8_t bufor_rx[256];
    while(1)
    {
        int16_t state = radio.receive(bufor_rx, sizeof(bufor_rx), 1000);

        if(state == RADIOLIB_ERR_NONE)
        {
            printf("Received: %s\n", bufor_rx);

            gpio_set_level(LED_BLUE, 1);
            vTaskDelay(pdMS_TO_TICKS(100));
            gpio_set_level(LED_BLUE, 0);

            printf("RSSI: %.2f dBm\n", radio.getRSSI());
            printf("SNR : %.2f dB\n", radio.getSNR());
        }
        else if(state != RADIOLIB_ERR_RX_TIMEOUT)
        {
            printf("Receive failed: %d\n", state);
        }
    }

#else
#error "Define LORA_TX or LORA_RX in build_flags"
#endif
}