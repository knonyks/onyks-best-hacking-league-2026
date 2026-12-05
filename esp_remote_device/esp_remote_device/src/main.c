// Test Waveshare 2.9" e-Paper V2 (sterownik SSD1680) na ESP32, ESP-IDF, czyste C
// Magistrala: VSPI (w ESP-IDF nazywa się SPI3_HOST)
// Minimalny sterownik: inicjalizacja, bufor obrazu, pełne odświeżenie, uśpienie

#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_rom_sys.h"
#include "esp_log.h"

// ---------------- Piny ----------------
#define EPD_HOST   SPI3_HOST   // VSPI (SPI2_HOST to HSPI)
#define PIN_MOSI   23          // DIN na module
#define PIN_SCK    18          // CLK na module
#define PIN_CS     5
#define PIN_DC     33          // <- wpisz swój pin
#define PIN_RST    32          // <- wpisz swój pin
#define PIN_BUSY   34          // <- wpisz swój pin (wejście, może być GPIO34/35)

// ---------------- Wyświetlacz ----------------
#define EPD_WIDTH    128                               // piksele w poziomie (orientacja pionowa)
#define EPD_HEIGHT   296                               // piksele w pionie
#define EPD_BUF_SIZE (EPD_WIDTH / 8 * EPD_HEIGHT)      // 1 bit na piksel = 4736 B

static const char *TAG = "epd";
static spi_device_handle_t epd_spi;

// Bufor obrazu w RAM (static -> wewnętrzny DRAM, nadaje się do DMA)
// bit = 1 -> biały, bit = 0 -> czarny
static uint8_t framebuffer[EPD_BUF_SIZE];

// ================= Warstwa SPI =================

// Jeden bajt: komenda (DC = 0) albo dane (DC = 1)
static void epd_write_byte(uint8_t b, int dc)
{
    spi_transaction_t t = {0};
    t.flags = SPI_TRANS_USE_TXDATA;   // krótkie dane trzymane w samej transakcji
    t.length = 8;                     // długość w BITACH
    t.tx_data[0] = b;
    gpio_set_level(PIN_DC, dc);
    ESP_ERROR_CHECK(spi_device_polling_transmit(epd_spi, &t));
}

static void epd_cmd(uint8_t c)  { epd_write_byte(c, 0); }
static void epd_data(uint8_t d) { epd_write_byte(d, 1); }

// Dłuższy blok danych (cały bufor obrazu) w jednej transakcji DMA
static void epd_data_block(const uint8_t *buf, size_t len)
{
    spi_transaction_t t = {0};
    t.length = len * 8;
    t.tx_buffer = buf;
    gpio_set_level(PIN_DC, 1);
    ESP_ERROR_CHECK(spi_device_polling_transmit(epd_spi, &t));
}

// ================= Sterowanie SSD1680 =================

// BUSY = 1 -> sterownik pracuje, czekamy
static void epd_wait_busy(void)
{
    int timeout_ms = 10000;
    while (gpio_get_level(PIN_BUSY) == 1) {
        vTaskDelay(pdMS_TO_TICKS(10));
        timeout_ms -= 10;
        if (timeout_ms <= 0) {
            ESP_LOGE(TAG, "BUSY timeout - sprawdz polaczenie BUSY/RST i wersje modulu");
            return;
        }
    }
}

// Sprzętowy reset - krótki impuls (2 ms) zalecany dla modułów Waveshare
static void epd_reset(void)
{
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_RST, 0);
    esp_rom_delay_us(2000);
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
}

// Obszar pamięci RAM sterownika, do którego będziemy pisać
// X liczony w BAJTACH (8 pikseli), Y w liniach
static void epd_set_window(int x0, int y0, int x1, int y1)
{
    epd_cmd(0x44);                    // zakres X
    epd_data(x0 >> 3);
    epd_data(x1 >> 3);
    epd_cmd(0x45);                    // zakres Y
    epd_data(y0 & 0xFF);
    epd_data((y0 >> 8) & 0xFF);
    epd_data(y1 & 0xFF);
    epd_data((y1 >> 8) & 0xFF);
}

// Licznik adresu RAM - od którego miejsca zaczyna się zapis
static void epd_set_cursor(int x, int y)
{
    epd_cmd(0x4E);
    epd_data(x >> 3);
    epd_cmd(0x4F);
    epd_data(y & 0xFF);
    epd_data((y >> 8) & 0xFF);
}

static void epd_init(void)
{
    epd_reset();
    epd_wait_busy();

    epd_cmd(0x12);                    // programowy reset sterownika
    epd_wait_busy();

    epd_cmd(0x01);                    // Driver Output Control: liczba linii - 1 = 295 = 0x127
    epd_data(0x27);
    epd_data(0x01);
    epd_data(0x00);

    epd_cmd(0x11);                    // Data Entry Mode: X++, Y++
    epd_data(0x03);

    epd_set_window(0, 0, EPD_WIDTH - 1, EPD_HEIGHT - 1);

    epd_cmd(0x3C);                    // Border Waveform (kolor ramki wokół obszaru aktywnego)
    epd_data(0x05);

    epd_cmd(0x21);                    // Display Update Control 1
    epd_data(0x00);
    epd_data(0x80);

    epd_cmd(0x18);                    // wewnętrzny czujnik temperatury
    epd_data(0x80);

    epd_set_cursor(0, 0);
    epd_wait_busy();
}

// Wysyła bufor do RAM sterownika i robi pełne odświeżenie
static void epd_display(void)
{
    epd_set_cursor(0, 0);
    epd_cmd(0x24);                    // zapis do RAM czarno-białego
    epd_data_block(framebuffer, EPD_BUF_SIZE);

    epd_cmd(0x22);                    // Display Update Control 2
    epd_data(0xF7);                   // pełne odświeżenie, przebiegi (LUT) z pamięci OTP
    epd_cmd(0x20);                    // start odświeżania
    epd_wait_busy();                  // trwa ok. 2-3 s
}

static void epd_sleep(void)
{
    epd_cmd(0x10);                    // Deep Sleep - obraz zostaje bez zasilania
    epd_data(0x01);
}

// ================= Rysowanie w buforze =================

static void fb_clear(void)
{
    memset(framebuffer, 0xFF, sizeof(framebuffer));   // wszystko białe
}

static void fb_pixel(int x, int y, bool black)
{
    if (x < 0 || x >= EPD_WIDTH || y < 0 || y >= EPD_HEIGHT) return;
    int idx = y * (EPD_WIDTH / 8) + x / 8;
    uint8_t mask = 0x80 >> (x % 8);   // MSB = piksel najbardziej z lewej
    if (black) framebuffer[idx] &= ~mask;
    else       framebuffer[idx] |= mask;
}

static void fb_rect(int x, int y, int w, int h, bool fill)
{
    for (int j = y; j < y + h; j++) {
        for (int i = x; i < x + w; i++) {
            bool edge = (i == x || i == x + w - 1 || j == y || j == y + h - 1);
            if (fill || edge) fb_pixel(i, j, true);
        }
    }
}

// ================= Inicjalizacja sprzętu =================

static void hw_init(void)
{
    gpio_config_t out = {
        .pin_bit_mask = (1ULL << PIN_DC) | (1ULL << PIN_RST),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&out));

    gpio_config_t in = {
        .pin_bit_mask = (1ULL << PIN_BUSY),
        .mode = GPIO_MODE_INPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&in));

    spi_bus_config_t bus = {
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = -1,            // e-paper nie ma MISO
        .sclk_io_num = PIN_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = EPD_BUF_SIZE,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(EPD_HOST, &bus, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t dev = {
        .clock_speed_hz = 4 * 1000 * 1000,   // 4 MHz - bezpiecznie na kablach
        .mode = 0,                           // CPOL = 0, CPHA = 0
        .spics_io_num = PIN_CS,              // CS sterowany automatycznie przez driver
        .queue_size = 1,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(EPD_HOST, &dev, &epd_spi));
}

// ================= Program =================

void app_main(void)
{
    ESP_LOGI(TAG, "Start testu e-paper");
    hw_init();
    epd_init();

    fb_clear();
    fb_rect(0, 0, EPD_WIDTH, EPD_HEIGHT, false);   // ramka na krawędzi
    fb_rect(14, 14, 100, 60, true);                // pełny prostokąt
    fb_rect(14, 90, 100, 60, false);               // pusty prostokąt

    // szachownica 8x8 px
    for (int y = 170; y < 280; y++)
        for (int x = 14; x < 114; x++)
            if (((x / 8) + (y / 8)) % 2) fb_pixel(x, y, true);

    ESP_LOGI(TAG, "Odswiezanie...");
    epd_display();
    epd_sleep();
    ESP_LOGI(TAG, "Gotowe");
}