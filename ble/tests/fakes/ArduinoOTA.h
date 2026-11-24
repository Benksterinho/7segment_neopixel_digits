#pragma once
using ota_error_t = unsigned int;
struct FakeArduinoOTA {
  void setHostname(const char*) {}
  void setPassword(const char*) {}
  template <typename T> void onStart(T) {}
  template <typename T> void onEnd(T) {}
  template <typename T> void onError(T) {}
  void begin() {}
  void end() {}
  void handle() {}
};
extern FakeArduinoOTA ArduinoOTA;
