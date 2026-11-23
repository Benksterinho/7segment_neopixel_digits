#pragma once
#include <stdint.h>
#include <stddef.h>
uint32_t millis();
void delay(uint32_t);
void configTzTime(const char*, const char*);

struct FakeSerial {
  void begin(unsigned long) {}
  void print(const char*) {}
  void println() {}
  void println(const char*) {}
  template <typename... Args>
  void printf(const char*, Args...) {}
};
extern FakeSerial Serial;
