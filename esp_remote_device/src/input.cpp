#include "input.h"

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/queue.h"

namespace input {

static const char* TAG = "input";
static const int POLL_MS = 5;
static const int DEBOUNCE_SAMPLES = 4;   // 4 x 5 ms = stable for 20 ms

static QueueHandle_t queue_ = nullptr;
static Config cfg_;

// ---------------------------------------------------------------- encoder (interrupts)
// State machine decoder (after Ben Buxton's "rotary" library): a step is reported only after the
// whole valid sequence of A/B changes up to the next rest position (click). Contact bounce or a
// half-turned knob that goes back produce no step - unlike simply counting edges, which can give
// a step in the wrong direction or one too many.
// Index = AB pins (A = bit 1, B = bit 0). Encoders rest with both pins HIGH (11, pull-ups).
constexpr uint8_t DIR_CW = 0x10, DIR_CCW = 0x20;

// full step: 4 changes per click (rest at 11)
constexpr uint8_t F_START = 0, F_CW_FINAL = 1, F_CW_BEGIN = 2, F_CW_NEXT = 3, F_CCW_BEGIN = 4, F_CCW_FINAL = 5,
                  F_CCW_NEXT = 6;
static const uint8_t FULL[7][4] = {
    /* F_START     */ {F_START, F_CW_BEGIN, F_CCW_BEGIN, F_START},
    /* F_CW_FINAL  */ {F_CW_NEXT, F_START, F_CW_FINAL, F_START | DIR_CW},
    /* F_CW_BEGIN  */ {F_CW_NEXT, F_CW_BEGIN, F_START, F_START},
    /* F_CW_NEXT   */ {F_CW_NEXT, F_CW_BEGIN, F_CW_FINAL, F_START},
    /* F_CCW_BEGIN */ {F_CCW_NEXT, F_START, F_CCW_BEGIN, F_START},
    /* F_CCW_FINAL */ {F_CCW_NEXT, F_CCW_FINAL, F_START, F_START | DIR_CCW},
    /* F_CCW_NEXT  */ {F_CCW_NEXT, F_CCW_FINAL, F_CCW_BEGIN, F_START},
};

// half step: 2 changes per click (rest at 11 = H_START and at 00 = H_START_M)
constexpr uint8_t H_START = 0, H_CCW_BEGIN = 1, H_CW_BEGIN = 2, H_START_M = 3, H_CW_BEGIN_M = 4, H_CCW_BEGIN_M = 5;
static const uint8_t HALF[6][4] = {
    /* H_START (11)  */ {H_START_M, H_CW_BEGIN, H_CCW_BEGIN, H_START},
    /* H_CCW_BEGIN   */ {H_START_M | DIR_CCW, H_START, H_CCW_BEGIN, H_START},
    /* H_CW_BEGIN    */ {H_START_M | DIR_CW, H_CW_BEGIN, H_START, H_START},
    /* H_START_M (00)*/ {H_START_M, H_CCW_BEGIN_M, H_CW_BEGIN_M, H_START},
    /* H_CW_BEGIN_M  */ {H_START_M, H_START_M, H_CW_BEGIN_M, H_START | DIR_CW},
    /* H_CCW_BEGIN_M */ {H_START_M, H_CCW_BEGIN_M, H_START_M, H_START | DIR_CCW},
};

static volatile uint8_t encState_ = 0;

static void IRAM_ATTR encoderIsr(void*) {
  uint8_t ab = (uint8_t)((gpio_get_level((gpio_num_t)cfg_.encA) << 1) | gpio_get_level((gpio_num_t)cfg_.encB));
  uint8_t st = cfg_.stepsPerDetent >= 4 ? FULL[encState_ & 0x0F][ab] : HALF[encState_ & 0x0F][ab];
  encState_ = st & 0x0F;
  uint8_t dir = st & 0x30;
  if (!dir) return;
  bool right = (dir == DIR_CW) != cfg_.reverse;
  ui::Key k = right ? ui::Key::Right : ui::Key::Left;
  BaseType_t woken = pdFALSE;
  xQueueSendFromISR(queue_, &k, &woken);
  if (woken) portYIELD_FROM_ISR();
}

// ---------------------------------------------------------------- buttons (polling)
struct Button {
  int pin;
  ui::Key key;
  bool hasHold;    // true: key on release (short) or Key::Hold (long); false: key on press
  bool pressed;
  int count;
  int heldMs;
  bool holdSent;
};
static Button buttons_[3];

static void pollButtons(void*) {
  for (Button& b : buttons_) {
    bool down = gpio_get_level((gpio_num_t)b.pin) == 0;   // active low
    if (b.pressed && b.hasHold && !b.holdSent) {           // long press detection
      b.heldMs += POLL_MS;
      if (b.heldMs >= cfg_.holdMs) {
        ui::Key k = ui::Key::Hold;
        xQueueSend(queue_, &k, 0);
        b.holdSent = true;
      }
    }
    if (down == b.pressed) {
      b.count = 0;
      continue;
    }
    if (++b.count < DEBOUNCE_SAMPLES) continue;
    b.pressed = down;
    b.count = 0;
    if (down) {
      b.heldMs = 0;
      b.holdSent = false;
      if (!b.hasHold) xQueueSend(queue_, &b.key, 0);       // plain button: event on press
    } else if (b.hasHold && !b.holdSent) {
      xQueueSend(queue_, &b.key, 0);                       // short click: event on release
    }
  }
}

esp_err_t begin(const Config& cfg) {
  cfg_ = cfg;
  cfg_.stepsPerDetent = cfg_.stepsPerDetent >= 4 ? 4 : 2;   // 4 = full step, 2 = half step decoder
  queue_ = xQueueCreate(16, sizeof(ui::Key));
  if (!queue_) return ESP_ERR_NO_MEM;

  gpio_config_t io = {};
  io.pin_bit_mask = (1ULL << cfg.encA) | (1ULL << cfg.encB) | (1ULL << cfg.encSw) | (1ULL << cfg.button1) |
                    (1ULL << cfg.button2);
  io.mode = GPIO_MODE_INPUT;
  io.pull_up_en = GPIO_PULLUP_ENABLE;
  io.intr_type = GPIO_INTR_DISABLE;
  esp_err_t err = gpio_config(&io);
  if (err != ESP_OK) return err;

  encState_ = cfg_.stepsPerDetent >= 4 ? F_START : H_START;   // knob at rest: both pins HIGH
  err = gpio_install_isr_service(0);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;   // INVALID_STATE = already installed
  gpio_set_intr_type((gpio_num_t)cfg.encA, GPIO_INTR_ANYEDGE);
  gpio_set_intr_type((gpio_num_t)cfg.encB, GPIO_INTR_ANYEDGE);
  gpio_isr_handler_add((gpio_num_t)cfg.encA, encoderIsr, nullptr);
  gpio_isr_handler_add((gpio_num_t)cfg.encB, encoderIsr, nullptr);

  buttons_[0] = {cfg.encSw, ui::Key::Press, true, false, 0, 0, false};
  buttons_[1] = {cfg.button1, ui::Key::Back, false, false, 0, 0, false};
  buttons_[2] = {cfg.button2, ui::Key::Action, false, false, 0, 0, false};
  esp_timer_create_args_t targs = {};
  targs.callback = pollButtons;
  targs.name = "buttons";
  esp_timer_handle_t timer;
  err = esp_timer_create(&targs, &timer);
  if (err == ESP_OK) err = esp_timer_start_periodic(timer, POLL_MS * 1000);
  if (err != ESP_OK) return err;

  ESP_LOGI(TAG, "encoder A %d B %d SW %d (%d steps/detent%s, hold %d ms), button1 %d, button2 %d", cfg.encA,
           cfg.encB, cfg.encSw, cfg_.stepsPerDetent, cfg.reverse ? ", reversed" : "", cfg_.holdMs, cfg.button1,
           cfg.button2);
  ESP_LOGI(TAG, "levels now (1 = released): SW %d, B1 %d, B2 %d", gpio_get_level((gpio_num_t)cfg.encSw),
           gpio_get_level((gpio_num_t)cfg.button1), gpio_get_level((gpio_num_t)cfg.button2));
  return ESP_OK;
}

bool get(ui::Key& key, TickType_t wait) { return queue_ && xQueueReceive(queue_, &key, wait) == pdTRUE; }

}  // namespace input
