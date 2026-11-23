#pragma once
constexpr int WL_CONNECTED = 1;
constexpr int WIFI_STA = 1;
struct FakeWiFi {
  int status() const { return 0; }
  void mode(int) {}
  void setAutoReconnect(bool) {}
  void begin(const char*, const char*) {}
  const char* localIP() const { return "127.0.0.1"; }
};
extern FakeWiFi WiFi;
