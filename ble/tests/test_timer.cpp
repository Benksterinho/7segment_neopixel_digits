#include "timer_manager.h"
#include <Arduino.h>
#include <cassert>
#include <cstring>

FakeSerial Serial;
static uint32_t now_ms;
uint32_t millis() { return now_ms; }

int main() {
  TimerManager timer;
  assert(!timer.start(TIMER_DOWN, 0));
  assert(!timer.start(TIMER_UP, 6000));
  assert(timer.start(TIMER_DOWN, 300));
  assert(timer.get_seconds() == 300);
  now_ms = 1;
  assert(timer.get_seconds() == 300);
  now_ms = 1000;
  assert(timer.get_seconds() == 299);
  assert(timer.pause());
  now_ms += 30000;
  assert(timer.get_seconds() == 299);
  assert(timer.resume());
  now_ms += 299000;
  assert(timer.update());
  assert(timer.get_seconds() == 0);
  assert(timer.get_state() == TIMER_FINISHED);
  assert(!timer.resume());

  assert(timer.start(TIMER_UP, 3));
  assert(timer.get_seconds() == 0);
  now_ms += 2999;
  assert(timer.get_seconds() == 2);
  now_ms++;
  assert(timer.update());
  assert(timer.get_seconds() == 3);

  now_ms = UINT32_MAX - 500;
  assert(timer.start(TIMER_UP, 0));
  now_ms += 1000;
  assert(timer.get_seconds() == 1);
  now_ms += 5998000;
  assert(timer.update());
  assert(timer.get_seconds() == 5999);
  char text[6];
  timer.get_time_string(text, sizeof(text));
  assert(std::strcmp(text, "99:59") == 0);
}
