// esp_bunker_beacon - LoRa beacon of a bunker (transmitter for esp_remote_device).
//
// Every BEACON period (+ random 0-1 s, so several bunkers do not keep colliding) it sends one frame of the
// "Bunkier LoRa" protocol (../esp_libraries/lora/bunker_lora): bunker id, its position and the incidents
// (threats) around it. The receivers draw the bunkers and incidents on the map and use the RSSI of
// >= 3 bunkers for their own position when the GPS is jammed.
//
// One firmware for every bunker: id, position, period and incidents are set in the serial monitor
// (pio device monitor, 115200) and kept in flash (NVS). Type "help" for the commands.
// The console stands in for the bunker's threat detection system: a real one would call
// setIncidents() (or addIncident()) instead.
//
// All bunkers must send with the same power: the receiver turns RSSI into distance with one model.
//
// OLED 1.3" SH1106 (I2C, pins.h): bunker id, position, frames sent, time to the next frame and the incidents.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "bunker_proto.h"
#include "bunker_radio.h"
#include "oled_sh1106.h"
#include "pins.h"

// ---------------------------------------------------------------- settings
// Used on the first start (nothing saved yet); afterwards the values saved from the console apply.
#define DEFAULT_ID 1
#define DEFAULT_LAT 52.2190      // Warsaw, near Plac Politechniki (same area as the receiver's demo)
#define DEFAULT_LON 21.0110
#define DEFAULT_PERIOD_MS 5000
#define DEFAULT_DEMO_INCIDENTS 1 // 1 = start with example incidents (until changed in the console)
#define JITTER_MS 1000           // random extra delay per frame (collision avoidance)
#define MIN_PERIOD_MS 1000
#define MAX_DUTY_PERCENT 10      // 433 MHz band in the EU: at most 10% of the time on air (ERC 70-03)
#define MAX_STORED_INCIDENTS 16  // more = longer frame = more airtime
#define RADIO_RETRY_MS 10000     // radio init failed: try again this often
#define CONSOLE_UART UART_NUM_0  // USB serial
#define TASK_STACK 6144
#define USE_OLED 1               // 0 = no display
#define OLED_COL_OFFSET 2        // 2 = SH1106 1.3", 0 = SSD1306 0.96"
#define OLED_FLIP_180 1          // 1 = image upside down (display soldered the other way round), 0 = normal
#define OLED_REFRESH_MS 1000     // countdown to the next frame

static const char* TAG = "beacon";

struct Settings {
  uint8_t id = DEFAULT_ID;
  int32_t latE7 = (int32_t)(DEFAULT_LAT * 1e7);
  int32_t lonE7 = (int32_t)(DEFAULT_LON * 1e7);
  uint32_t periodMs = DEFAULT_PERIOD_MS;
  uint8_t nInc = 0;
  bunker::Incident inc[MAX_STORED_INCIDENTS] = {};
};

static Settings cfg;
static bunker::Radio radio;
static bunker::RadioConfig radioCfg;   // 433 MHz, BW 125 kHz, SF9, CR 4/7, 10 dBm - same as the receivers
static uint8_t seq = 0;
static uint32_t sent = 0, failed = 0;
static bool sendNow = false;
static Oled oled;
static uint32_t nextTxMs = 0;   // time of the next frame (for the countdown on the OLED)

static uint32_t nowMs() { return (uint32_t)(esp_timer_get_time() / 1000); }

// ---------------------------------------------------------------- airtime / duty cycle
// LoRa time on air (Semtech AN1200.13), explicit header, CRC on.
static uint32_t airtimeMs(size_t len) {
  const int sf = radioCfg.spreadingFactor, cr = radioCfg.codingRate - 4;   // CR 4/7 -> 3
  const double tSym = (double)(1 << sf) / radioCfg.bandwidthHz * 1000.0;  // ms
  const int de = tSym > 16.0 ? 1 : 0;                                       // low data rate optimisation
  int num = 8 * (int)len - 4 * sf + 28 + 16;
  int den = 4 * (sf - 2 * de);
  int payloadSym = 8 + (num > 0 ? ((num + den - 1) / den) * (cr + 4) : 0);
  return (uint32_t)((radioCfg.preamble + 4.25 + payloadSym) * tSym + 0.5);
}

static size_t frameLen() { return bunker::HEADER_SIZE + cfg.nInc * bunker::INCIDENT_SIZE; }

// Period actually used: never more than MAX_DUTY_PERCENT on air.
static uint32_t effectivePeriodMs() {
  uint32_t minByDuty = airtimeMs(frameLen()) * 100 / MAX_DUTY_PERCENT;
  return cfg.periodMs > minByDuty ? cfg.periodMs : minByDuty;
}

// ---------------------------------------------------------------- settings in flash
static void saveSettings() {
  nvs_handle_t h;
  esp_err_t err = nvs_open("beacon", NVS_READWRITE, &h);
  if (err == ESP_OK) {
    nvs_set_u8(h, "id", cfg.id);
    nvs_set_i32(h, "lat", cfg.latE7);
    nvs_set_i32(h, "lon", cfg.lonE7);
    nvs_set_u32(h, "period", cfg.periodMs);
    nvs_set_blob(h, "inc", cfg.inc, cfg.nInc * sizeof(bunker::Incident));   // empty blob = no incidents
    err = nvs_commit(h);
    nvs_close(h);
  }
  if (err != ESP_OK) printf("  ! cannot save the settings: %s\n", esp_err_to_name(err));
}

static void setDemoIncidents() {
  static const bunker::Incident DEMO[] = {
      {bunker::INC_TUNNEL_COLLAPSE, 120, -35},   // 120 m east, 35 m south of the bunker
      {bunker::INC_FIRE, -40, 210},              // 40 m west, 210 m north
  };
  cfg.nInc = sizeof(DEMO) / sizeof(DEMO[0]);
  memcpy(cfg.inc, DEMO, sizeof(DEMO));
}

static void loadSettings() {
  nvs_handle_t h;
  if (nvs_open("beacon", NVS_READONLY, &h) != ESP_OK) {   // first start: defaults
    if (DEFAULT_DEMO_INCIDENTS) setDemoIncidents();
    ESP_LOGW(TAG, "no saved settings - defaults (set id / pos in the console, type help)");
    return;
  }
  nvs_get_u8(h, "id", &cfg.id);
  nvs_get_i32(h, "lat", &cfg.latE7);
  nvs_get_i32(h, "lon", &cfg.lonE7);
  nvs_get_u32(h, "period", &cfg.periodMs);
  size_t size = sizeof(cfg.inc);
  if (nvs_get_blob(h, "inc", cfg.inc, &size) == ESP_OK) cfg.nInc = (uint8_t)(size / sizeof(bunker::Incident));
  nvs_close(h);
}

// ---------------------------------------------------------------- incidents (threat detection hook)
// A real threat detection system calls these instead of the console commands.
bool addIncident(uint8_t type, int16_t dxEastM, int16_t dyNorthM) {
  if (cfg.nInc >= MAX_STORED_INCIDENTS) return false;
  cfg.inc[cfg.nInc++] = {type, dxEastM, dyNorthM};
  saveSettings();
  return true;
}

void setIncidents(const bunker::Incident* inc, uint8_t count) {
  if (count > MAX_STORED_INCIDENTS) count = MAX_STORED_INCIDENTS;
  memcpy(cfg.inc, inc, count * sizeof(bunker::Incident));
  cfg.nInc = count;
  saveSettings();
}

// ---------------------------------------------------------------- OLED
// 21 characters x 8 lines:
//   BUNKIER 2     [radio]      <- inverted while sending
//   52.2165000 21.0150000
//   TX 123  bledy 0  za 4s
//   ZAGROZENIA: 2
//   1 OGIEN  +120E  -35N  ...
static void drawOled(bool transmitting) {
  if (!oled.ok()) return;
  char line[32];
  oled.clear();
  snprintf(line, sizeof(line), "BUNKIER %u", cfg.id);
  oled.print(0, 0, line);
  const char* state = transmitting ? "NADAJE" : radio.ok() ? "radio OK" : "BRAK LORA";
  oled.print(Oled::COLS - (int)strlen(state), 0, state, transmitting || !radio.ok());
  snprintf(line, sizeof(line), "%.6f %.6f", cfg.latE7 / 1e7, cfg.lonE7 / 1e7);
  oled.print(0, 1, line);
  int32_t left = (int32_t)(nextTxMs - nowMs());
  if (left < 0) left = 0;
  snprintf(line, sizeof(line), "TX %u bl %u za %ds", (unsigned)sent, (unsigned)failed, (int)((left + 999) / 1000));
  oled.print(0, 2, line);
  snprintf(line, sizeof(line), "ZAGROZENIA: %u", cfg.nInc);
  oled.print(0, 3, line, cfg.nInc > 0);
  const int listRows = Oled::ROWS - 4;
  for (int k = 0; k < cfg.nInc && k < listRows; k++) {
    if (k == listRows - 1 && cfg.nInc > listRows) {
      snprintf(line, sizeof(line), "... i %d wiecej", cfg.nInc - (listRows - 1));
    } else {
      const bunker::Incident& in = cfg.inc[k];
      snprintf(line, sizeof(line), "%d %-5s %+5dE %+5dN", k + 1, bunker::incidentShort(in.type), in.dx_m, in.dy_m);
    }
    oled.print(0, 4 + k, line);
  }
  if (cfg.nInc == 0) oled.print(0, 5, "brak - bezpiecznie");
  oled.show();
}

// ---------------------------------------------------------------- radio
static bool startRadio() {
  bunker::RadioPins p = {PIN_VSPI_SCK, PIN_VSPI_MISO, PIN_VSPI_MOSI, PIN_LORA_CS,
                         PIN_LORA_DIO0, PIN_LORA_RST, LORA_SPI_HOST};
  return radio.begin(p, radioCfg) == 0;
}

static void led(bool on) {
  if (PIN_LED >= 0) gpio_set_level((gpio_num_t)PIN_LED, on);
}

static void sendFrame() {
  uint8_t frame[bunker::MAX_PAYLOAD];
  size_t len = bunker::buildFrame(frame, cfg.id, seq, cfg.latE7, cfg.lonE7, cfg.inc, cfg.nInc);
  drawOled(true);
  led(true);
  int64_t t0 = esp_timer_get_time();
  int16_t state = radio.transmit(frame, len);
  int ms = (int)((esp_timer_get_time() - t0) / 1000);
  led(false);
  if (state == 0) {
    sent++;
    ESP_LOGI(TAG, "TX #%u: bunker %u, %.7f %.7f, %u incident(s), %u B, %d ms on air", seq, cfg.id, cfg.latE7 / 1e7,
             cfg.lonE7 / 1e7, cfg.nInc, (unsigned)len, ms);
  } else {
    failed++;
    ESP_LOGE(TAG, "TX #%u FAILED: %d (-5 = TX timeout: check DIO0 -> GPIO%d)", seq, state, PIN_LORA_DIO0);
  }
  seq++;
}

// ---------------------------------------------------------------- console
static void printStatus() {
  size_t len = frameLen();
  printf("\n  bunker id   %u\n", cfg.id);
  printf("  position    %.7f %.7f\n", cfg.latE7 / 1e7, cfg.lonE7 / 1e7);
  printf("  period      %u ms (+0-%d ms random)", (unsigned)cfg.periodMs, JITTER_MS);
  if (effectivePeriodMs() != cfg.periodMs)
    printf(" -> %u ms because of the %d%% duty cycle limit", (unsigned)effectivePeriodMs(), MAX_DUTY_PERCENT);
  printf("\n  frame       %u B, ~%u ms on air\n", (unsigned)len, (unsigned)airtimeMs(len));
  printf("  radio       %s, %.1f MHz SF%u BW %u kHz %d dBm | sent %u, failed %u\n", radio.ok() ? "OK" : "NOT FOUND",
         radioCfg.frequencyHz / 1e6, radioCfg.spreadingFactor, (unsigned)(radioCfg.bandwidthHz / 1000),
         radioCfg.powerDbm, (unsigned)sent, (unsigned)failed);
  printf("  incidents   %u\n", cfg.nInc);
  for (int k = 0; k < cfg.nInc; k++)
    printf("    %d. %-6s %-15s %+6d m E  %+6d m N\n", k + 1, bunker::incidentShort(cfg.inc[k].type),
           bunker::incidentName(cfg.inc[k].type), cfg.inc[k].dx_m, cfg.inc[k].dy_m);
  printf("\n");
}

static void printHelp() {
  printf("\n  commands (saved in flash at once):\n"
         "    status               settings and incidents\n"
         "    id N                 bunker id 1-255 (different on every bunker!)\n"
         "    pos LAT LON          bunker position, degrees (e.g. pos 52.2190 21.0110)\n"
         "    period MS            time between frames (>= %d)\n"
         "    add TYPE DX DY       incident: TUNEL / WODA / OGIEN / GAZ, DX metres east, DY metres north\n"
         "    del N                remove incident N (see status)\n"
         "    clear                remove all incidents\n"
         "    demo                 example incidents\n"
         "    send                 send a frame now\n\n",
         MIN_PERIOD_MS);
}

static int parseType(const char* s) {
  for (int t = bunker::INC_TUNNEL_COLLAPSE; t <= bunker::INC_GAS; t++)
    if (strcasecmp(s, bunker::incidentShort((uint8_t)t)) == 0) return t;
  int v = atoi(s);
  return v >= bunker::INC_TUNNEL_COLLAPSE && v <= bunker::INC_GAS ? v : -1;
}

static bool parseOffset(const char* s, int16_t& out) {
  char* end;
  long v = strtol(s, &end, 10);
  if (*end || v < -32768 || v > 32767) return false;
  out = (int16_t)v;
  return true;
}

static void command(char* line) {
  char* argv[5];
  int argc = 0;
  for (char* t = strtok(line, " \t"); t && argc < 5; t = strtok(nullptr, " \t")) argv[argc++] = t;
  if (argc == 0) return;
  const char* c = argv[0];

  if (!strcasecmp(c, "help") || !strcmp(c, "?")) {
    printHelp();
  } else if (!strcasecmp(c, "status")) {
    printStatus();
  } else if (!strcasecmp(c, "id") && argc == 2) {
    int v = atoi(argv[1]);
    if (v < 1 || v > 255) {
      printf("  ! id must be 1-255\n");
      return;
    }
    cfg.id = (uint8_t)v;
    saveSettings();
    printf("  bunker id = %u\n", cfg.id);
  } else if (!strcasecmp(c, "pos") && argc == 3) {
    double lat = atof(argv[1]), lon = atof(argv[2]);
    if (lat < -90 || lat > 90 || lon < -180 || lon > 180 || (lat == 0 && lon == 0)) {
      printf("  ! wrong position (degrees, e.g. pos 52.2190 21.0110)\n");
      return;
    }
    cfg.latE7 = (int32_t)(lat * 1e7 + (lat >= 0 ? 0.5 : -0.5));
    cfg.lonE7 = (int32_t)(lon * 1e7 + (lon >= 0 ? 0.5 : -0.5));
    saveSettings();
    printf("  position = %.7f %.7f\n", cfg.latE7 / 1e7, cfg.lonE7 / 1e7);
  } else if (!strcasecmp(c, "period") && argc == 2) {
    int v = atoi(argv[1]);
    if (v < MIN_PERIOD_MS) {
      printf("  ! period must be >= %d ms\n", MIN_PERIOD_MS);
      return;
    }
    cfg.periodMs = (uint32_t)v;
    saveSettings();
    printf("  period = %u ms (used: %u ms)\n", (unsigned)cfg.periodMs, (unsigned)effectivePeriodMs());
  } else if (!strcasecmp(c, "add") && argc == 4) {
    int type = parseType(argv[1]);
    int16_t dx, dy;
    if (type < 0 || !parseOffset(argv[2], dx) || !parseOffset(argv[3], dy)) {
      printf("  ! usage: add TUNEL|WODA|OGIEN|GAZ DX DY   (metres east / north of the bunker)\n");
      return;
    }
    if (!addIncident((uint8_t)type, dx, dy)) {
      printf("  ! at most %d incidents\n", MAX_STORED_INCIDENTS);
      return;
    }
    printf("  incident %u added: %s %+d m E %+d m N\n", cfg.nInc, bunker::incidentShort((uint8_t)type), dx, dy);
  } else if (!strcasecmp(c, "del") && argc == 2) {
    int k = atoi(argv[1]);
    if (k < 1 || k > cfg.nInc) {
      printf("  ! no incident %d (see status)\n", k);
      return;
    }
    memmove(&cfg.inc[k - 1], &cfg.inc[k], (cfg.nInc - k) * sizeof(bunker::Incident));
    cfg.nInc--;
    saveSettings();
    printf("  incident %d removed, %u left\n", k, cfg.nInc);
  } else if (!strcasecmp(c, "clear")) {
    setIncidents(nullptr, 0);
    printf("  all incidents removed\n");
  } else if (!strcasecmp(c, "demo")) {
    setDemoIncidents();
    saveSettings();
    printf("  example incidents set\n");
    printStatus();
  } else if (!strcasecmp(c, "send")) {
    sendNow = true;
  } else {
    printf("  ? unknown command or wrong arguments - type help\n");
  }
}

static void pollConsole() {
  static char line[96];
  static size_t len = 0;
  uint8_t buf[32];
  int n;
  while ((n = uart_read_bytes(CONSOLE_UART, buf, sizeof(buf), 0)) > 0)
    for (int i = 0; i < n; i++) {
      char ch = (char)buf[i];
      if (ch == '\r' || ch == '\n') {
        if (len == 0) continue;
        line[len] = 0;
        len = 0;
        command(line);
        fflush(stdout);
        drawOled(false);   // settings may have changed
      } else if ((ch == 8 || ch == 127) && len > 0) {   // backspace
        len--;
      } else if (ch >= 32 && ch < 127 && len < sizeof(line) - 1) {
        line[len++] = ch;
      }
    }
}

// ---------------------------------------------------------------- main task
static void beaconTask(void*) {
  if (PIN_LED >= 0) {
    gpio_reset_pin((gpio_num_t)PIN_LED);
    gpio_set_direction((gpio_num_t)PIN_LED, GPIO_MODE_OUTPUT);
    led(false);
  }
  esp_err_t err = uart_driver_install(CONSOLE_UART, 256, 0, 0, nullptr, 0);   // console input
  if (err != ESP_OK) ESP_LOGE(TAG, "console input not available: %s", esp_err_to_name(err));

#if USE_OLED
  oled.begin(PIN_I2C_SDA, PIN_I2C_SCL, 0, OLED_COL_OFFSET, OLED_FLIP_180);
#endif
  bool radioOk = startRadio();
  uint32_t lastTry = nowMs();
  seq = (uint8_t)esp_random();
  printStatus();
  printf("  type help for the commands\n\n");
  fflush(stdout);

  uint32_t next = nowMs() + 500;   // first frame soon after the start
  nextTxMs = next;
  uint32_t lastOled = 0;
  while (true) {
    pollConsole();
    uint32_t now = nowMs();
    if (now - lastOled >= OLED_REFRESH_MS) {
      lastOled = now;
      drawOled(false);
    }
    if (!radioOk) {
      if (now - lastTry >= RADIO_RETRY_MS) {
        lastTry = now;
        ESP_LOGW(TAG, "radio init again ...");
        radioOk = startRadio();
      }
    } else if (sendNow || (int32_t)(now - next) >= 0) {
      sendNow = false;
      sendFrame();
      next = nowMs() + effectivePeriodMs() + esp_random() % (JITTER_MS + 1);
      nextTxMs = next;
      drawOled(false);
      lastOled = nowMs();
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

extern "C" void app_main(void) {
  ESP_LOGI(TAG, "esp_bunker_beacon - Bunkier LoRa transmitter");
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    nvs_flash_erase();
    err = nvs_flash_init();
  }
  if (err != ESP_OK) ESP_LOGW(TAG, "NVS init failed: %s - settings are not saved", esp_err_to_name(err));
  loadSettings();
  xTaskCreate(beaconTask, "beacon", TASK_STACK, nullptr, 5, nullptr);
}
