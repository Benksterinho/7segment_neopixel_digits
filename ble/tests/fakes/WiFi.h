#pragma once
constexpr int WL_CONNECTED = 1;
constexpr int WIFI_STA = 1;
constexpr int WIFI_OFF = 0;
struct FakeIP {
  uint8_t operator[](int index) const {
    const uint8_t values[] = {127, 0, 0, 1};
    return values[index];
  }
};
using IPAddress = FakeIP;
struct FakeWiFi {
  int status() const { return 0; }
  void mode(int) {}
  void setAutoReconnect(bool) {}
  void begin(const char*, const char*) {}
  bool disconnect(bool = false) { return true; }
  FakeIP localIP() const { return {}; }
};
extern FakeWiFi WiFi;
