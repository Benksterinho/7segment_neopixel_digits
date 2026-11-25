#pragma once
#include "Arduino.h"
#include <vector>

#define NEO_GRB 0
#define NEO_KHZ800 0

class Adafruit_NeoPixel {
public:
  Adafruit_NeoPixel(uint16_t count, int, int) : pixels(count, 0x010101) { last = this; }
  void begin() {}
  void show() { ++show_count; }
  void clear() {
    for (uint32_t& pixel : pixels) pixel = 0;
  }
  void setBrightness(uint8_t value) { brightness = value; }
  uint16_t numPixels() const { return static_cast<uint16_t>(pixels.size()); }
  void setPixelColor(uint16_t index, uint32_t color) { pixels.at(index) = color; }
  uint32_t getPixelColor(uint16_t index) const { return pixels.at(index); }
  uint32_t Color(uint8_t r, uint8_t g, uint8_t b) const {
    return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;
  }
  std::vector<uint32_t> pixels;
  uint8_t brightness = 0;
  unsigned int show_count = 0;
  static Adafruit_NeoPixel* last;
};
