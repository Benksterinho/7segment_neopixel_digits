#include "display_controller.h"
#include "timer_manager.h"
#include "display_hardware.h"
#include <Modular7Segment.h>
#include <Arduino.h>
#include <cassert>

FakeSerial Serial;
Adafruit_NeoPixel* Adafruit_NeoPixel::last = nullptr;
static uint32_t now_ms;
uint32_t millis() { return now_ms; }

static bool allPixelsAre(uint16_t first, uint16_t last, uint32_t color) {
  for (uint16_t pixel = first; pixel < last; ++pixel) {
    if (Adafruit_NeoPixel::last->pixels[pixel] != color) return false;
  }
  return true;
}

static void assertDigit(uint16_t first, uint8_t mask, uint32_t color) {
  for (uint8_t segment = 0; segment < 7; ++segment) {
    const uint32_t expected = (mask & (1U << segment)) ? color : 0;
    assert(allPixelsAre(first + segment * 4, first + (segment + 1) * 4, expected));
  }
}

int main() {
#if defined(EXPECTED_LED_DATA_PIN)
  static_assert(DisplayHardware::DATA_PIN == EXPECTED_LED_DATA_PIN,
                "The shared display data pin must honor the board selection");
#endif
  static_assert(DisplayHardware::LED_COUNT == 115,
                "The confirmed display chain must require 115 LEDs");
  static_assert(Modular7Segment::requiredLeds("D0", 4, 1) == 0,
                "Invalid inline pixel counts must be rejected");
  static_assert(Modular7Segment::requiredLeds("DD:X.D", 4, 1) == 0,
                "Invalid module characters must be rejected");
  static_assert(Modular7Segment::requiredLeds("D4D4:D2D2", 4, 1) == 86,
                "Inline per-module pixel counts must remain supported");
  static_assert(
      DisplayHardware::layoutMatchesModuleSequence("D4D4:1D4.1D4", "DD:D.D"),
      "Inline pixel counts must preserve the module sequence");
  static_assert(
      !DisplayHardware::layoutMatchesModuleSequence("DD:DD", "DD:D.D"),
      "Clock and temperature layouts must include their punctuation modules");

  DisplayController display;
  assert(display.begin());
  assert(Adafruit_NeoPixel::last->numPixels() == DisplayHardware::LED_COUNT);
  assert(allPixelsAre(0, DisplayHardware::LED_COUNT, 0));

  Modular7Segment renderer(
      *Adafruit_NeoPixel::last, DisplayHardware::LAYOUT,
      DisplayHardware::PIXELS_PER_SEGMENT, DisplayHardware::PIXELS_PER_DOT,
      DisplayHardware::DOT_BRIGHTNESS_PERCENT);
  assert(renderer.isValid());
  assert(renderer.requiredLeds() == DisplayHardware::LED_COUNT);
  Modular7Segment invalid_renderer(
      *Adafruit_NeoPixel::last, "DD:X.D", DisplayHardware::PIXELS_PER_SEGMENT,
      DisplayHardware::PIXELS_PER_DOT);
  assert(!invalid_renderer.isValid());
  const uint32_t frame_color = Adafruit_NeoPixel::last->Color(1, 2, 3);

  renderer.printString("12:34", frame_color);
  assert(allPixelsAre(0, 20, 0));
  assert(allPixelsAre(20, 28, frame_color));
  assert(allPixelsAre(28, 40, frame_color));
  assert(allPixelsAre(40, 44, 0));
  assert(allPixelsAre(44, 52, frame_color));
  assert(allPixelsAre(52, 56, 0));
  assert(allPixelsAre(56, 58, frame_color));
  assert(allPixelsAre(58, 62, frame_color));
  assert(allPixelsAre(62, 66, 0));
  assert(allPixelsAre(66, 70, frame_color));
  assert(allPixelsAre(70, 74, 0));
  assert(allPixelsAre(74, 86, frame_color));
  assert(allPixelsAre(86, 87, 0));
  assert(allPixelsAre(87, 95, 0));
  assert(allPixelsAre(95, 103, frame_color));
  assert(allPixelsAre(103, 107, 0));
  assert(allPixelsAre(107, 115, frame_color));

  const uint32_t digit_color = Adafruit_NeoPixel::last->Color(100, 50, 25);
  const uint32_t dot_color = Adafruit_NeoPixel::last->Color(100, 50, 25);
  renderer.printString("88:8.8", digit_color);
  assert(allPixelsAre(0, 56, digit_color));
  assert(allPixelsAre(56, 58, dot_color));
  assert(allPixelsAre(58, 86, digit_color));
  assert(allPixelsAre(86, 87, dot_color));
  assert(allPixelsAre(87, 115, digit_color));
  renderer.printString("88:8.8", Adafruit_NeoPixel::last->Color(255, 200, 100));
  const uint32_t clipped_dot_color = Adafruit_NeoPixel::last->Color(255, 200, 100);
  assert(allPixelsAre(56, 58, clipped_dot_color));
  assert(allPixelsAre(86, 87, clipped_dot_color));

  renderer.printString(" 25.7", frame_color);
  assert(allPixelsAre(0, 28, 0));
  assert(allPixelsAre(28, 40, frame_color));
  assert(allPixelsAre(40, 44, 0));
  assert(allPixelsAre(44, 52, frame_color));
  assert(allPixelsAre(52, 56, 0));
  assert(allPixelsAre(56, 58, 0));
  assert(allPixelsAre(58, 62, frame_color));
  assert(allPixelsAre(62, 66, 0));
  assert(allPixelsAre(66, 70, frame_color));
  assert(allPixelsAre(70, 74, frame_color));
  assert(allPixelsAre(74, 78, frame_color));
  assert(allPixelsAre(78, 82, 0));
  assert(allPixelsAre(82, 86, frame_color));
  assert(allPixelsAre(86, 87, frame_color));
  assert(allPixelsAre(87, 103, 0));
  assert(allPixelsAre(103, 115, frame_color));

  assert(display.configure_counter(true, 2));
  assert(display.get_counter() == 0);
  assert(display.step_counter());
  assert(display.get_counter() == 1);
  assert(display.step_counter());
  assert(!display.step_counter());
  assert(display.get_counter() == 2);
  assert(display.configure_counter(false, 2));
  assert(display.get_counter() == 2);
  assert(display.step_counter());
  assert(display.step_counter());
  assert(!display.step_counter());
  assert(display.get_counter() == 0);
  assert(!display.configure_counter(true, 0));
  assert(!display.configure_counter(false, 10000));
  assert(display.restore_counter(4, false, 0));
  assert(display.step_counter());
  assert(display.get_counter() == 3);
  assert(!display.restore_counter(4, false, 5));
  assert(!display.restore_counter(4, true, 0));

  display.set_mode(MODE_SCOREBOARD);
  now_ms = 33;
  struct ScoreFrame {
    uint8_t left, right, outer_left, inner_left, inner_right, outer_right;
  };
  constexpr uint8_t zero = 0x7b, one = 0x60, two = 0x37, three = 0x75;
  constexpr uint8_t four = 0x6c, eight = 0x7f, nine = 0x7d;
  const ScoreFrame frames[] = {
      {0, 0, zero, 0, 0, zero},
      {3, 1, three, 0, 0, one},
      {9, 9, nine, 0, 0, nine},
      {10, 9, one, zero, 0, nine},
      {9, 10, nine, 0, one, zero},
      {42, 8, four, two, 0, eight},
      {8, 42, eight, 0, four, two},
      {10, 10, one, zero, one, zero},
      {9, 9, nine, 0, 0, nine},
      {99, 99, nine, nine, nine, nine},
      {9, 1, nine, 0, 0, one},
  };
  for (const auto& frame : frames) {
    display.set_scores(frame.left, frame.right);
    now_ms += 33;
    display.update();
    assertDigit(0, frame.outer_left, 0x0000FF);
    assertDigit(28, frame.inner_left, 0x0000FF);
    assert(allPixelsAre(56, 58, 0x202020));
    assertDigit(58, frame.inner_right, 0x00FF00);
    assert(allPixelsAre(86, 87, 0));
    assertDigit(87, frame.outer_right, 0x00FF00);
  }
  display.set_score_color(true, 0x123456);
  display.set_score_color(false, 0xABCDEF);
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->pixels[0] == 0x123456);
  assert(Adafruit_NeoPixel::last->pixels[107] == 0xABCDEF);
  display.set_power(false);
  now_ms += 33;
  display.update();
  assert(allPixelsAre(0, DisplayHardware::LED_COUNT, 0));
  display.set_power(true);
  now_ms += 33;
  display.update();
  assert(display.score(true) == 9 && display.score(false) == 1);
  assert(Adafruit_NeoPixel::last->pixels[0] == 0x123456);
  assert(display.start_led_test());
  now_ms += 33;
  display.update();
  display.stop_led_test();
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->pixels[0] == 0x123456);

  display.set_mode(MODE_COUNTER);
  display.set_counter(0);
  now_ms = 33;
  display.update();
  const auto zero_pixels = Adafruit_NeoPixel::last->pixels;
  const unsigned int initial_shows = Adafruit_NeoPixel::last->show_count;
  for (int i = 0; i < 30; ++i) {
    now_ms += 33;
    display.update();
  }
  assert(Adafruit_NeoPixel::last->show_count == initial_shows);
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->show_count == initial_shows + 1);
  display.set_color(20, 40, 60);
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->show_count == initial_shows + 2);
  display.set_color(255, 0, 255);
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->pixels == zero_pixels);
  const unsigned int before_brightness = Adafruit_NeoPixel::last->show_count;
  display.set_brightness(100);
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->show_count == before_brightness + 1);
  assert(Adafruit_NeoPixel::last->brightness == 100);
  display.set_brightness(179);
  now_ms += 33;
  display.update();
  display.set_power(false);
  now_ms += 33;
  display.update();
  assert(allPixelsAre(0, DisplayHardware::LED_COUNT, 0));
  const unsigned int off_shows = Adafruit_NeoPixel::last->show_count;
  for (int i = 0; i < 30; ++i) {
    now_ms += 33;
    display.update();
  }
  assert(Adafruit_NeoPixel::last->show_count == off_shows);
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->show_count == off_shows + 1);
  display.set_power(true);
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->pixels == zero_pixels);
  display.set_brightness(179);
  assert(display.start_led_test());
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->brightness == 32);
  assert(allPixelsAre(0, 56, 0x640000));
  assert(allPixelsAre(56, 58, 0x640000));
  assert(allPixelsAre(58, 86, 0x640000));
  assert(allPixelsAre(86, 87, 0x640000));
  assert(allPixelsAre(87, 115, 0x640000));
  assert(display.get_mode() == MODE_COUNTER);
  assert(display.get_brightness() == 179);
  now_ms += 30000;
  display.update();
  assert(Adafruit_NeoPixel::last->pixels == zero_pixels);
  assert(Adafruit_NeoPixel::last->brightness == 179);
  display.set_power(false);
  assert(!display.start_led_test());
  display.set_power(true);
  display.set_brightness(0);
  assert(!display.start_led_test());
  display.set_brightness(10);
  assert(display.start_led_test());
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->brightness == 10);
  display.stop_led_test();
  display.set_brightness(179);
  display.set_mode(MODE_OFF);
  assert(!display.start_led_test());
  display.set_mode(MODE_COUNTER);
  display.set_counter(1);
  now_ms += 33;
  display.update();
  assert(zero_pixels != Adafruit_NeoPixel::last->pixels);

  display.set_brightness(255);
  const uint32_t generation_before_show = display.get_state_generation();
  assert(display.set_show_mode(SHOW_RAINBOW));
  assert(display.get_state_generation() == generation_before_show + 1);
  now_ms += 33;
  display.update();
  assert(display.get_mode() == MODE_COUNTER);
  assert(Adafruit_NeoPixel::last->brightness == 255);
  for (uint16_t pixel = 0; pixel < 56; ++pixel) {
    assert(Adafruit_NeoPixel::last->pixels[pixel] != 0);
  }
  assert(Adafruit_NeoPixel::last->pixels[56] == 0);
  assert(Adafruit_NeoPixel::last->pixels[57] == 0);
  assert(Adafruit_NeoPixel::last->pixels[86] == 0);
  for (uint16_t pixel = 58; pixel < 86; ++pixel) {
    assert(Adafruit_NeoPixel::last->pixels[pixel] != 0);
  }
  for (uint16_t pixel = 87; pixel < DisplayHardware::LED_COUNT; ++pixel) {
    assert(Adafruit_NeoPixel::last->pixels[pixel] != 0);
  }
  const unsigned int first_rainbow_frame = Adafruit_NeoPixel::last->show_count;
  const uint32_t generation_during_animation = display.get_state_generation();
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->show_count == first_rainbow_frame);
  assert(display.get_state_generation() == generation_during_animation);
  now_ms += 67;
  display.update();
  assert(Adafruit_NeoPixel::last->show_count > first_rainbow_frame);
  assert(display.get_state_generation() == generation_during_animation);
  assert(display.set_show_mode(SHOW_OFF));
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->brightness == 255);
  assert(display.get_show_mode() == SHOW_OFF);

  const ble_show_mode_t effects[] = {
      SHOW_SNAKE, SHOW_SPINNER, SHOW_SPARK, SHOW_RACE, SHOW_AUTO,
  };
  for (ble_show_mode_t effect : effects) {
    assert(display.set_show_mode(effect));
    now_ms += 33;
    display.update();
    assert(display.get_mode() == MODE_COUNTER);
    assert(Adafruit_NeoPixel::last->brightness == 255);
    assert(Adafruit_NeoPixel::last->pixels.size() == DisplayHardware::LED_COUNT);
    assert(Adafruit_NeoPixel::last->pixels[56] == 0);
    assert(Adafruit_NeoPixel::last->pixels[57] == 0);
    assert(Adafruit_NeoPixel::last->pixels[86] == 0);
  }
  assert(display.get_show_mode() == SHOW_AUTO);
  const auto auto_rainbow_frame = Adafruit_NeoPixel::last->pixels;
  for (uint8_t transition = 0; transition < 5; ++transition) {
    now_ms += 12000;
    display.update();
  }
  assert(Adafruit_NeoPixel::last->pixels == auto_rainbow_frame);
  assert(display.get_show_mode() == SHOW_AUTO);
  assert(display.set_show_mode(SHOW_OFF));
  now_ms += 33;
  display.update();
  assert(display.get_mode() == MODE_COUNTER);
  display.set_brightness(179);
  assert(display.set_show_mode(SHOW_SNAKE));
  display.set_power(false);
  assert(display.get_show_mode() == SHOW_OFF);
  display.set_power(true);
  now_ms += 33;
  display.update();
  assert(display.get_mode() == MODE_COUNTER);

  TimerManager* timer = display.get_timer_manager();
  assert(timer->start(TIMER_UP, 2));
  assert(!display.start_led_test());
  assert(timer->pause());
  assert(!display.start_led_test());
  assert(timer->resume());
  display.set_mode(MODE_TIMER);
  now_ms += 33;
  display.update();
  const auto timer_pixels = Adafruit_NeoPixel::last->pixels;
  now_ms += 1000;
  display.update();
  assert(timer_pixels != Adafruit_NeoPixel::last->pixels);
  now_ms += 1000;
  display.update();
  assert(display.get_mode() == MODE_TIMER);
  assert(timer->get_state() == TIMER_FINISHED);
  assert(!display.start_led_test());
  assert(timer->get_seconds() == 2);
  if ((now_ms / 500) % 2 != 0) {
    now_ms += 1000 - (now_ms % 1000);
    display.update();
  }
  bool found_red = false;
  for (uint32_t pixel : Adafruit_NeoPixel::last->pixels) {
    if (pixel) {
      assert(pixel == 0xff0000);
      found_red = true;
    }
  }
  assert(found_red);
  now_ms += 500;
  display.update();
  for (uint32_t pixel : Adafruit_NeoPixel::last->pixels) assert(pixel == 0);
  now_ms += 500;
  display.update();
  assert(display.get_mode() == MODE_TIMER);
  now_ms += 5000;
  display.update();
  assert(display.get_mode() == MODE_TIMER);
  assert(timer->get_state() == TIMER_FINISHED);
  display.set_mode(MODE_TIME);
  assert(timer->get_state() == TIMER_STOPPED);

  assert(display.start_led_test());
  assert(timer->start(TIMER_UP, 2));
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->brightness == 179);
  timer->stop();

  assert(timer->start(TIMER_DOWN, 1));
  display.set_mode(MODE_TIMER);
  now_ms += 1000;
  display.set_mode(MODE_TIME);
  display.update();
  assert(display.get_mode() == MODE_TIME);
  assert(timer->get_state() == TIMER_STOPPED);

  assert(timer->start(TIMER_DOWN, 1));
  display.set_mode(MODE_COUNTER);
  now_ms += 1000;
  display.update();
  assert(display.get_mode() == MODE_TIMER);
  assert(timer->get_state() == TIMER_FINISHED);
  display.set_mode(MODE_COUNTER);
  assert(timer->start(TIMER_UP, 1));
  now_ms += 1000;
  assert(!timer->pause());
  display.update();
  assert(display.get_mode() == MODE_TIMER);
  assert(timer->get_state() == TIMER_FINISHED);
  display.set_mode(MODE_COUNTER);
  display.set_counter(0);
  now_ms = UINT32_MAX - 1000;
  assert(display.start_led_test());
  now_ms += 33;
  display.update();
  assert(allPixelsAre(0, 56, 0x640000));
  now_ms += 30000;
  display.update();
  assert(Adafruit_NeoPixel::last->pixels == zero_pixels);
}
