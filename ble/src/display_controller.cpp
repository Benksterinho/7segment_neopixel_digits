#include "display_controller.h"
#include "timer_manager.h"
#include "ble_config.h"
#include "display_hardware.h"
#include "Modular7Segment.h"
#include <Adafruit_NeoPixel.h>
#include <time.h>
#include <sys/time.h>
#include <cstdio>
#include <cstring>

namespace {
constexpr uint32_t SCORE_COLOR_LEFT_DEFAULT = 0x0000FF;
constexpr uint32_t SCORE_COLOR_RIGHT_DEFAULT = 0x00FF00;
constexpr uint8_t SHOW_SNAKE_ROUTE[] = {
    4, 5, 6, 0, 1, 3, 2,
    11, 12, 13, 7, 8, 10, 9,
    18, 19, 20, 14, 15, 17, 16,
    25, 26, 27, 21, 22, 24, 23,
};
constexpr uint8_t SHOW_SNAKE_ROUTE_LENGTH =
    sizeof(SHOW_SNAKE_ROUTE) / sizeof(SHOW_SNAKE_ROUTE[0]);
constexpr uint16_t SHOW_DIGIT_OFFSETS[] = {0, 28, 58, 87};
constexpr uint8_t SHOW_OUTER_SEGMENTS[] = {4, 5, 6, 0, 1, 3};
constexpr uint8_t SHOW_RACE_SEGMENTS[] = {4, 5, 6, 0, 1, 3, 2};
constexpr uint32_t AUTO_EFFECT_DURATION_MS = 12000;
constexpr uint8_t AUTO_EFFECT_COUNT = 5;
}

DisplayController::DisplayController()
    : _strip(nullptr),
      _segments(nullptr),
      _color_r(DEFAULT_COLOR_R), _color_g(DEFAULT_COLOR_G), _color_b(DEFAULT_COLOR_B),
      _brightness(DEFAULT_BRIGHTNESS), _mode(DEFAULT_DISPLAY_MODE),
      _persisted_mode(DEFAULT_DISPLAY_MODE),
      _counter(0), _counter_target(9999), _counter_up(true),
      _score_left(0), _score_right(0),
      _score_color_left(SCORE_COLOR_LEFT_DEFAULT),
      _score_color_right(SCORE_COLOR_RIGHT_DEFAULT),
      _power_on(true), _last_update_ms(0),
      _timer(nullptr), _show_mode(SHOW_OFF), _show_started_ms(0),
      _show_next_frame_ms(0), _show_prng(0x6D2B79F5), _show_hue(0),
      _show_position(0), _show_auto_index(0), _show_winner(0xFF),
      _show_winner_flash(0xFF),
      _show_sparks_position{}, _show_sparks_life{}, _show_race_progress{},
      _show_race_next_ms{}, _show_winner_started_ms(0),
      _show_frame_changed(false), _led_test_active(false),
      _led_test_started_ms(0),
      _last_text{}, _last_color(0), _last_show_ms(0), _last_brightness(0),
      _last_frame_valid(false), _last_frame_off(false),
      _last_frame_scoreboard(false), _state_generation(0) {
}

DisplayController::~DisplayController() {
  delete _segments;
  if (_strip) {
    delete _strip;
  }
  if (_timer) {
    delete _timer;
  }
}

bool DisplayController::begin() {
  // Initialize NeoPixel strip
  _strip = new Adafruit_NeoPixel(DisplayHardware::LED_COUNT,
                                 DisplayHardware::DATA_PIN,
                                 NEO_GRB + NEO_KHZ800);
  if (!_strip) {
    return false;
  }

  _strip->begin();
  _strip->clear();
  _strip->show();

  _segments = new Modular7Segment(
      *_strip, DisplayHardware::LAYOUT, DisplayHardware::PIXELS_PER_SEGMENT,
      DisplayHardware::PIXELS_PER_DOT, DisplayHardware::DOT_BRIGHTNESS_PERCENT);
  if (!_segments || !_segments->isValid() ||
      _segments->requiredLeds() != DisplayHardware::LED_COUNT) {
    Serial.println("ERROR: Display layout does not match LED count");
    return false;
  }

  _timer = new TimerManager();
  return _timer != nullptr;
}

void DisplayController::update() {
  uint32_t now = millis();

  // Update at ~30 Hz
  if (now - _last_update_ms < 33) {
    return;
  }
  _last_update_ms = now;

  if (_timer) {
    _timer->update();
    if (_timer->get_state() == TIMER_FINISHED) set_mode(MODE_TIMER);
  }

  if (_led_test_active &&
      (now - _led_test_started_ms >= 30000 || !_power_on ||
       _mode == MODE_OFF || !_timer || _timer->get_state() != TIMER_STOPPED)) {
    stop_led_test();
  }

  if (!_power_on) {
    _render_off();
    return;
  }

  if (_led_test_active) {
    _render_text("88:8.8", _strip->Color(100, 0, 0),
                 _brightness < 32 ? _brightness : 32);
    return;
  }

  if (_show_mode != SHOW_OFF) {
    _update_show(now);
    return;
  }

  switch (_mode) {
    case MODE_TIME:
      _render_time();
      break;
    case MODE_COUNTER:
      _render_counter();
      break;
    case MODE_SCOREBOARD:
      _render_scoreboard();
      break;
    case MODE_TIMER:
      _render_timer();
      break;
    case MODE_OFF:
      _render_off();
      break;
    case MODE_TEMP:
    case MODE_CO2:
    case MODE_MAX:
      // These modes are not implemented in BLE variant
      _render_off();
      break;
  }
}

void DisplayController::set_color(uint8_t r, uint8_t g, uint8_t b) {
  if (_color_r == r && _color_g == g && _color_b == b) return;
  _color_r = r;
  _color_g = g;
  _color_b = b;
  ++_state_generation;
}

void DisplayController::get_color(uint8_t* r, uint8_t* g, uint8_t* b) const {
  if (r) *r = _color_r;
  if (g) *g = _color_g;
  if (b) *b = _color_b;
}

void DisplayController::set_brightness(uint8_t brightness) {
  if (_brightness == brightness) return;
  _brightness = brightness;
  ++_state_generation;
}

uint8_t DisplayController::get_brightness() const {
  return _brightness;
}

void DisplayController::set_mode(ble_display_mode_t mode) {
  const bool changed = _mode != mode;
  if (mode != MODE_TIMER && mode != MODE_SCOREBOARD && _timer) {
    _timer->update();
    if (_timer->get_state() == TIMER_FINISHED) _timer->stop();
  }
  _mode = mode;
  if (mode != MODE_SCOREBOARD) _persisted_mode = mode;
  if (changed) {
    _last_frame_valid = false;
    ++_state_generation;
  }
}

ble_display_mode_t DisplayController::get_mode() const {
  return _mode;
}

ble_display_mode_t DisplayController::get_persisted_mode() const {
  return _persisted_mode;
}

bool DisplayController::set_show_mode(ble_show_mode_t mode) {
  if (mode < SHOW_OFF || mode > SHOW_AUTO) return false;
  if (_show_mode == mode) return true;
  _show_mode = mode;
  const uint32_t now = millis();
  _show_started_ms = now;
  _show_auto_index = 0;
  _reset_show_effect(now);
  _last_frame_valid = false;
  _last_frame_off = false;
  ++_state_generation;
  return true;
}

ble_show_mode_t DisplayController::get_show_mode() const {
  return _show_mode;
}

const char* DisplayController::get_show_mode_string() const {
  switch (_show_mode) {
    case SHOW_OFF: return "OFF";
    case SHOW_RAINBOW: return "RAINBOW";
    case SHOW_SNAKE: return "SNAKE";
    case SHOW_SPINNER: return "SPINNER";
    case SHOW_SPARK: return "SPARK";
    case SHOW_RACE: return "RACE";
    case SHOW_AUTO: return "AUTO";
    default: return "OFF";
  }
}

void DisplayController::increment_counter(int16_t delta) {
  int32_t value = _counter + delta;
  if (value < 0) value = 0;
  if (value > 9999) value = 9999;
  if (_counter != value) {
    _counter = value;
    ++_state_generation;
  }
}

void DisplayController::set_counter(uint16_t value) {
  if (value > 9999) value = 9999;
  if (_counter == value) return;
  _counter = value;
  ++_state_generation;
}

uint16_t DisplayController::get_counter() const {
  return _counter;
}

bool DisplayController::configure_counter(bool count_up, uint16_t endpoint) {
  if (endpoint == 0 || endpoint > 9999) return false;
  const uint16_t counter = count_up ? 0 : endpoint;
  const uint16_t target = count_up ? endpoint : 0;
  const bool changed = _counter_up != count_up || _counter != counter ||
                       _counter_target != target;
  _counter_up = count_up;
  _counter = counter;
  _counter_target = target;
  if (changed) ++_state_generation;
  return true;
}

bool DisplayController::step_counter() {
  if (_counter == _counter_target) return false;
  if (_counter_up) {
    if (_counter > _counter_target) return false;
    ++_counter;
  } else {
    if (_counter < _counter_target) return false;
    --_counter;
  }
  ++_state_generation;
  return true;
}

bool DisplayController::counter_counts_up() const { return _counter_up; }
uint16_t DisplayController::counter_target() const { return _counter_target; }

bool DisplayController::restore_counter(uint16_t value, bool count_up, uint16_t target) {
  if (value > 9999 || target > 9999 ||
      (count_up && target == 0) || (!count_up && target != 0)) return false;
  _counter = value;
  _counter_up = count_up;
  _counter_target = target;
  return true;
}

uint8_t DisplayController::score(bool left) const {
  return left ? _score_left : _score_right;
}

uint32_t DisplayController::score_color(bool left) const {
  return left ? _score_color_left : _score_color_right;
}

void DisplayController::set_scores(uint8_t left, uint8_t right) {
  if (_score_left == left && _score_right == right) return;
  _score_left = left;
  _score_right = right;
  _last_frame_valid = false;
  ++_state_generation;
}

bool DisplayController::step_score(bool left, bool increment) {
  uint8_t& value = left ? _score_left : _score_right;
  if ((increment && value == 99) || (!increment && value == 0)) return false;
  value = static_cast<uint8_t>(increment ? value + 1 : value - 1);
  _last_frame_valid = false;
  ++_state_generation;
  return true;
}

void DisplayController::set_score_color(bool left, uint32_t color) {
  uint32_t& current = left ? _score_color_left : _score_color_right;
  if (current == color) return;
  current = color;
  _last_frame_valid = false;
  ++_state_generation;
}

void DisplayController::reset_scoreboard() {
  set_scores(0, 0);
  set_score_color(true, SCORE_COLOR_LEFT_DEFAULT);
  set_score_color(false, SCORE_COLOR_RIGHT_DEFAULT);
}

bool DisplayController::set_time(time_t unix_timestamp) {
  const timeval tv = {unix_timestamp, 0};
  if (settimeofday(&tv, nullptr) != 0) {
    Serial.println("ERROR: Failed to set clock");
    return false;
  }
  ++_state_generation;
  return true;
}

void DisplayController::set_power(bool on) {
  if (_power_on == on) return;
  if (!on) set_show_mode(SHOW_OFF);
  _power_on = on;
  ++_state_generation;
}

bool DisplayController::is_power_on() const {
  return _power_on;
}

bool DisplayController::is_clock_set() const {
  return time(nullptr) >= 1577836800;
}

bool DisplayController::is_led_test_active() const {
  return _led_test_active.load();
}

uint32_t DisplayController::get_state_generation() const {
  return _state_generation;
}

bool DisplayController::start_led_test() {
  if (!_strip || !_segments || !_timer || !_power_on || _mode == MODE_OFF ||
      _brightness == 0) return false;
  _timer->update();
  if (_timer->get_state() != TIMER_STOPPED) return false;
  _led_test_started_ms = millis();
  _led_test_active = true;
  ++_state_generation;
  return true;
}

void DisplayController::stop_led_test() {
  if (_led_test_active.exchange(false)) ++_state_generation;
}

const char* DisplayController::get_mode_string() const {
  switch (_mode) {
    case MODE_TIME:
      return "TIME";
    case MODE_COUNTER:
      return "COUNTER";
    case MODE_SCOREBOARD:
      return "SCOREBOARD";
    case MODE_TIMER:
      return "TIMER";
    case MODE_OFF:
      return "OFF";
    default:
      return "UNKNOWN";
  }
}

void DisplayController::get_status_string(char* buffer, size_t size) const {
  if (!buffer || size == 0) {
    return;
  }

  uint32_t rgb = (_color_r << 16) | (_color_g << 8) | _color_b;

  snprintf(buffer, size,
    "INFO:Device=%s|Mode=%s|Color=%06lX|Bright=%d|Counter=%d|Power=%s",
    BLE_DEVICE_NAME,
    get_mode_string(),
    static_cast<unsigned long>(rgb),
    _brightness,
    _counter,
    _power_on ? "on" : "off");
}

void DisplayController::_render_text(const char* text, uint32_t color,
                                     uint8_t brightness) {
  if (!_strip || !_segments) return;
  const uint32_t now = millis();
  if (_last_frame_valid && !_last_frame_off && _last_color == color &&
      _last_brightness == brightness && strcmp(_last_text, text) == 0 &&
      now - _last_show_ms < 1000) return;
  _strip->setBrightness(brightness);
  _segments->printString(text, color);
  _strip->show();
  snprintf(_last_text, sizeof(_last_text), "%s", text);
  _last_color = color;
  _last_brightness = brightness;
  _last_show_ms = now;
  _last_frame_valid = true;
  _last_frame_off = false;
  _last_frame_scoreboard = false;
}

void DisplayController::_render_time() {
  if (!_strip || !_segments) return;
  const time_t now = time(nullptr);
  struct tm timeinfo = {};
  localtime_r(&now, &timeinfo);
  char text[6] = "----";
  if (timeinfo.tm_year >= 120) {
    strftime(text, sizeof(text), (now % 2) ? "%H:%M" : "%H%M", &timeinfo);
  }
  _render_text(text, _strip->Color(_color_r, _color_g, _color_b), _brightness);
}

void DisplayController::_render_counter() {
  if (!_strip || !_segments) return;
  char text[6];
  snprintf(text, sizeof(text), "%04u", _counter);
  _render_text(text, _strip->Color(_color_r, _color_g, _color_b), _brightness);
}

void DisplayController::_render_scoreboard() {
  if (!_strip || !_segments) return;
  const uint32_t now = millis();
  if (_last_frame_valid && _last_frame_scoreboard &&
      _last_brightness == _brightness && now - _last_show_ms < 1000) return;
  _strip->setBrightness(_brightness);
  _segments->setModule(0, '0' + (_score_left >= 10 ? _score_left / 10 : _score_left),
                       _score_color_left);
  _segments->setModule(1, _score_left >= 10 ? '0' + _score_left % 10 : ' ',
                       _score_color_left);
  _segments->setModule(2, ':', _strip->Color(32, 32, 32));
  _segments->setModule(3, _score_right >= 10 ? '0' + _score_right / 10 : ' ',
                       _score_color_right);
  _segments->setModule(4, ' ', 0);
  _segments->setModule(5, '0' + _score_right % 10, _score_color_right);
  _strip->show();
  _last_brightness = _brightness;
  _last_show_ms = now;
  _last_frame_valid = true;
  _last_frame_off = false;
  _last_frame_scoreboard = true;
}

void DisplayController::_render_off() {
  if (!_strip) return;
  const uint32_t now = millis();
  if (_last_frame_valid && _last_frame_off && now - _last_show_ms < 1000) return;

  for (uint16_t i = 0; i < DisplayHardware::LED_COUNT; i++) {
    _strip->setPixelColor(i, 0);
  }
  _strip->show();
  _last_show_ms = now;
  _last_frame_valid = true;
  _last_frame_off = true;
  _last_frame_scoreboard = false;
}

void DisplayController::_update_show(uint32_t now) {
  if (_show_mode == SHOW_AUTO &&
      now - _show_started_ms >= AUTO_EFFECT_DURATION_MS) {
    _show_started_ms = now;
    _show_auto_index = static_cast<uint8_t>(
        (_show_auto_index + 1) % AUTO_EFFECT_COUNT);
    _reset_show_effect(now);
  }

  const uint8_t effect = _show_mode == SHOW_AUTO
      ? static_cast<uint8_t>(SHOW_RAINBOW + _show_auto_index)
      : static_cast<uint8_t>(_show_mode);
  if (effect == SHOW_RACE) {
    if (_update_race(now) || !_last_frame_valid) _render_show(now);
    return;
  }

  if (static_cast<int32_t>(now - _show_next_frame_ms) < 0) return;
  _show_next_frame_ms = now + 100;

  switch (effect) {
    case SHOW_RAINBOW:
      _show_hue = static_cast<uint16_t>(_show_hue + 12);
      if (_show_hue >= 1536) _show_hue -= 1536;
      break;
    case SHOW_SNAKE:
      _show_position = static_cast<uint8_t>(
          (_show_position + 1) % SHOW_SNAKE_ROUTE_LENGTH);
      break;
    case SHOW_SPINNER:
      _show_position = static_cast<uint8_t>((_show_position + 1) % 6);
      break;
    case SHOW_SPARK:
      for (uint8_t i = 0; i < 3; ++i) {
        if (_show_sparks_life[i] > 0) --_show_sparks_life[i];
      }
      if ((_next_show_random() % 3) == 0) {
        for (uint8_t i = 0; i < 3; ++i) {
          if (_show_sparks_life[i] == 0) {
            _show_sparks_position[i] = static_cast<uint8_t>(
                _next_show_random() % SHOW_SNAKE_ROUTE_LENGTH);
            _show_sparks_life[i] = 3;
            break;
          }
        }
      }
      break;
    case SHOW_RACE:
      break;
    default:
      break;
  }
  _render_show(now);
}

bool DisplayController::_update_race(uint32_t now) {
  if (_show_winner != 0xFF) {
    const uint8_t flash = static_cast<uint8_t>(
        (now - _show_winner_started_ms) / 180);
    if (_show_winner_flash != flash) {
      _show_winner_flash = flash;
      return true;
    }
    if (now - _show_winner_started_ms < 1800) return false;
    _show_winner = 0xFF;
    _show_winner_flash = 0xFF;
    for (uint8_t digit = 0; digit < 4; ++digit) {
      _show_race_progress[digit] = 0;
      _show_race_next_ms[digit] =
          now + 100 + (_next_show_random() % 300);
    }
    return true;
  }

  bool changed = false;
  for (uint8_t digit = 0; digit < 4; ++digit) {
    if (static_cast<int32_t>(now - _show_race_next_ms[digit]) < 0) continue;
    if (_show_race_progress[digit] < 7) {
      ++_show_race_progress[digit];
      changed = true;
      if (_show_race_progress[digit] == 7) {
        _show_winner = digit;
        _show_winner_started_ms = now;
        _show_winner_flash = 0;
        break;
      }
    }
    _show_race_next_ms[digit] =
        now + 100 + (_next_show_random() % 300);
  }
  return changed;
}

void DisplayController::_render_show(uint32_t now) {
  if (!_strip) return;
  _strip->setBrightness(_brightness);
  _last_brightness = _brightness;
  _show_frame_changed = false;
  _clear_show_frame();

  const uint8_t effect = _show_mode == SHOW_AUTO
      ? static_cast<uint8_t>(SHOW_RAINBOW + _show_auto_index)
      : static_cast<uint8_t>(_show_mode);
  switch (effect) {
    case SHOW_RAINBOW: _render_show_rainbow(); break;
    case SHOW_SNAKE: _render_show_snake(); break;
    case SHOW_SPINNER: _render_show_spinner(); break;
    case SHOW_SPARK: _render_show_spark(); break;
    case SHOW_RACE: _render_show_race(now); break;
    default: break;
  }

  if (_show_frame_changed) {
    _strip->show();
    _last_show_ms = now;
  }
  _last_frame_valid = true;
  _last_frame_off = false;
  _last_frame_scoreboard = false;
}

void DisplayController::_render_show_rainbow() {
  uint32_t colors[4];
  for (uint8_t digit = 0; digit < 4; ++digit) {
    uint16_t hue = static_cast<uint16_t>(_show_hue + digit * 384);
    while (hue >= 1536) hue -= 1536;
    colors[digit] = _show_wheel_color(hue);
    for (uint8_t segment = 0; segment < 7; ++segment) {
      _set_show_segment(digit, segment, colors[digit]);
    }
  }
}

void DisplayController::_render_show_snake() {
  static const uint8_t levels[] = {255, 160, 96, 56, 28};
  const uint32_t tail_color = _strip->Color(48, 180, 255);
  for (uint8_t tail = 0; tail < sizeof(levels); ++tail) {
    const uint8_t route_index = static_cast<uint8_t>(
        (_show_position + SHOW_SNAKE_ROUTE_LENGTH - tail) %
        SHOW_SNAKE_ROUTE_LENGTH);
    const uint32_t color = tail == 0
        ? _strip->Color(255, 255, 255)
        : _scale_color(tail_color, levels[tail]);
    _set_show_path_cell(SHOW_SNAKE_ROUTE[route_index], color);
  }
}

void DisplayController::_render_show_spinner() {
  for (uint8_t digit = 0; digit < 4; ++digit) {
    uint8_t phase = static_cast<uint8_t>(_show_position + digit);
    if (phase >= 6) phase -= 6;
    const uint32_t color = _strip->Color(
        static_cast<uint8_t>(40 + digit * 45),
        static_cast<uint8_t>(220 - digit * 35),
        static_cast<uint8_t>(255 - digit * 30));
    _set_show_segment(digit, SHOW_OUTER_SEGMENTS[phase], color);
    const uint8_t tail = phase == 0 ? 5 : static_cast<uint8_t>(phase - 1);
    _set_show_segment(digit, SHOW_OUTER_SEGMENTS[tail],
                      _scale_color(color, 64));
  }
}

void DisplayController::_render_show_spark() {
  for (uint8_t i = 0; i < 3; ++i) {
    const uint8_t life = _show_sparks_life[i];
    if (life == 0) continue;
    const uint8_t level = life == 3 ? 255 : (life == 2 ? 144 : 56);
    _set_show_path_cell(_show_sparks_position[i],
                        _scale_color(_strip->Color(255, 208, 112), level));
  }
}

void DisplayController::_render_show_race(uint32_t now) {
  static const uint32_t colors[] = {
      0x00A0FF, 0xFF4A20, 0x50FF50, 0xD850FF,
  };
  const bool winner_lit = _show_winner == 0xFF ||
      (((now - _show_winner_started_ms) / 180) & 1) == 0;
  for (uint8_t digit = 0; digit < 4; ++digit) {
    uint32_t color = colors[digit];
    if (_show_winner != 0xFF && digit != _show_winner) {
      color = _scale_color(color, 48);
    }
    for (uint8_t step = 0; step < _show_race_progress[digit]; ++step) {
      if (digit == _show_winner && !winner_lit) continue;
      const uint8_t segment = SHOW_RACE_SEGMENTS[step];
      _set_show_segment(
          digit, segment,
          digit == _show_winner && winner_lit
              ? _strip->Color(255, 255, 255) : color);
    }
  }
}

void DisplayController::_reset_show_effect(uint32_t now) {
  _show_hue = 0;
  _show_position = 0;
  _show_winner = 0xFF;
  _show_winner_flash = 0xFF;
  _show_winner_started_ms = 0;
  for (uint8_t i = 0; i < 3; ++i) {
    _show_sparks_position[i] = 0;
    _show_sparks_life[i] = 0;
  }
  for (uint8_t digit = 0; digit < 4; ++digit) {
    _show_race_progress[digit] = 0;
    _show_race_next_ms[digit] =
        now + 100 + (_next_show_random() % 300);
  }
  _show_next_frame_ms = now;
}

uint32_t DisplayController::_next_show_random() {
  uint32_t value = _show_prng;
  value ^= value << 13;
  value ^= value >> 17;
  value ^= value << 5;
  _show_prng = value ? value : 0x6D2B79F5;
  return _show_prng;
}

void DisplayController::_clear_show_frame() {
  for (uint16_t pixel = 0; pixel < DisplayHardware::LED_COUNT; ++pixel) {
    if (_strip->getPixelColor(pixel) != 0) {
      _strip->setPixelColor(pixel, 0);
      _show_frame_changed = true;
    }
  }
}

void DisplayController::_set_show_segment(uint8_t digit, uint8_t segment,
                                          uint32_t color) {
  if (digit >= 4 || segment >= 7) return;
  const uint16_t first = static_cast<uint16_t>(
      SHOW_DIGIT_OFFSETS[digit] + segment * 4);
  for (uint8_t pixel = 0; pixel < 4; ++pixel) {
    const uint16_t index = first + pixel;
    if (_strip->getPixelColor(index) != color) {
      _strip->setPixelColor(index, color);
      _show_frame_changed = true;
    }
  }
}

void DisplayController::_set_show_path_cell(uint8_t position,
                                            uint32_t color) {
  if (position < 28) {
    _set_show_segment(position / 7, position % 7, color);
  }
}

uint32_t DisplayController::_show_wheel_color(uint16_t hue) const {
  while (hue >= 1536) hue -= 1536;
  const uint8_t sector = static_cast<uint8_t>(hue >> 8);
  const uint8_t fraction = static_cast<uint8_t>(hue & 0xFF);
  const uint8_t down = static_cast<uint8_t>(255 - fraction);
  switch (sector) {
    case 0: return _strip->Color(255, fraction, 0);
    case 1: return _strip->Color(down, 255, 0);
    case 2: return _strip->Color(0, 255, fraction);
    case 3: return _strip->Color(0, down, 255);
    case 4: return _strip->Color(fraction, 0, 255);
    default: return _strip->Color(255, 0, down);
  }
}

uint32_t DisplayController::_scale_color(uint32_t color, uint8_t scale) {
  const uint8_t red = static_cast<uint8_t>((color >> 16) & 0xFF);
  const uint8_t green = static_cast<uint8_t>((color >> 8) & 0xFF);
  const uint8_t blue = static_cast<uint8_t>(color & 0xFF);
  return (static_cast<uint32_t>(
              (static_cast<uint16_t>(red) * scale + 127) / 255)
          << 16) |
         (static_cast<uint32_t>(
              (static_cast<uint16_t>(green) * scale + 127) / 255)
          << 8) |
         static_cast<uint8_t>(
             (static_cast<uint16_t>(blue) * scale + 127) / 255);
}

void DisplayController::_render_timer() {
  if (!_strip || !_segments || !_timer) return;
  char text[6];
  _timer->get_time_string(text, sizeof(text));
  const bool finished = _timer->get_state() == TIMER_FINISHED;
  const uint32_t color = finished
      ? ((millis() / 500) % 2 == 0 ? _strip->Color(255, 0, 0) : 0)
      : _strip->Color(_color_r, _color_g, _color_b);
  _render_text(text, color, _brightness);
}

TimerManager* DisplayController::get_timer_manager() const {
  return _timer;
}
