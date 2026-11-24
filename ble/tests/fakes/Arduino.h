#pragma once
#include <stdint.h>
#include <stddef.h>
#include <cstdio>
#include <string>
uint32_t millis();
void delay(uint32_t);
void configTzTime(const char*, const char*);

struct FakeSerial {
  std::string output;
  void begin(unsigned long) {}
  void print(const char*) {}
  void println() {}
  void println(const char*) {}
  template <typename... Args>
  void printf(const char* format, Args... args) {
    char buffer[512];
    std::snprintf(buffer, sizeof(buffer), format, args...);
    output += buffer;
  }
};
extern FakeSerial Serial;
