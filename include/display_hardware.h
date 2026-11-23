#pragma once

#include <Modular7Segment.h>
#include <stdint.h>

#ifndef LED_DATA_PIN
#define LED_DATA_PIN 27
#endif

namespace DisplayHardware {

constexpr uint8_t DATA_PIN = LED_DATA_PIN;
constexpr char LAYOUT[] = "DD:D.D";
constexpr uint8_t DIGIT_COUNT = 4;
constexpr uint8_t PIXELS_PER_SEGMENT = 4;
constexpr uint8_t PIXELS_PER_DOT = 1;
constexpr uint8_t DOT_BRIGHTNESS_PERCENT = 110;
constexpr uint16_t LED_COUNT = Modular7Segment::requiredLeds(
    LAYOUT, PIXELS_PER_SEGMENT, PIXELS_PER_DOT);

constexpr const char* skipInlinePixelCount(const char* module) {
  return *module >= '0' && *module <= '9'
             ? skipInlinePixelCount(module + 1)
             : module;
}

constexpr bool layoutMatchesModuleSequence(const char* layout,
                                           const char* sequence) {
  return *sequence == '\0'
             ? *layout == '\0'
             : *layout == *sequence &&
                   layoutMatchesModuleSequence(
                       skipInlinePixelCount(layout + 1), sequence + 1);
}

static_assert(layoutMatchesModuleSequence(LAYOUT, "DD:D.D"),
              "Display layout must support four-digit time and temperature");
static_assert(LED_COUNT > 0, "Invalid display layout or pixel count");

}  // namespace DisplayHardware
