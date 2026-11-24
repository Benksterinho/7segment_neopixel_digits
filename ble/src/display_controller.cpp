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

DisplayController::DisplayController()
    : _strip(nullptr),
      _segments(nullptr),
      _color_r(DEFAULT_COLOR_R), _color_g(DEFAULT_COLOR_G), _color_b(DEFAULT_COLOR_B),
      _brightness(DEFAULT_BRIGHTNESS), _mode(DEFAULT_DISPLAY_MODE),
      _counter(0), _counter_target(9999), _counter_up(true),
      _power_on(true), _current_time(0), _last_update_ms(0),
      _timer(nullptr), _led_test_active(false), _led_test_started_ms(0),
      _last_text{}, _last_color(0), _last_show_ms(0), _last_brightness(0),
      _last_frame_valid(false), _last_frame_off(false), _state_generation(0) {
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
    if (_timer->get_state() == TIMER_FINISHED) _mode = MODE_TIMER;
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

  switch (_mode) {
    case MODE_TIME:
      _render_time();
      break;
    case MODE_COUNTER:
      _render_counter();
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
  if (mode != MODE_TIMER && _timer) {
    _timer->update();
    if (_timer->get_state() == TIMER_FINISHED) _timer->stop();
  }
  _mode = mode;
  if (changed) ++_state_generation;
}

ble_display_mode_t DisplayController::get_mode() const {
  return _mode;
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

void DisplayController::_update_time_display() {
  // Update display every second
  static uint32_t last_second = 0;
  uint32_t now = millis() / 1000;

  if (now != last_second) {
    last_second = now;
    _render_time();
  }
}

TimerManager* DisplayController::get_timer_manager() const {
  return _timer;
}
