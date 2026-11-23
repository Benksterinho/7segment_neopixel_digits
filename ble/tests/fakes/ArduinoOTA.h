#pragma once
using ota_error_t = unsigned int;
struct FakeArduinoOTA {
  void setHostname(const char*) {}
  template <typename T> void onError(T) {}
  void begin() {}
  void handle() {}
};
extern FakeArduinoOTA ArduinoOTA;
