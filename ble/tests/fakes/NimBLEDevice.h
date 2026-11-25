#pragma once

#include <stdint.h>
#include <string>
#include <vector>

class NimBLEConnInfo {
public:
  uint16_t getConnHandle() const { return 1; }
};
class NimBLEServer;
class NimBLECharacteristic;

class NimBLEServerCallbacks {
public:
  virtual ~NimBLEServerCallbacks() {}
  virtual void onConnect(NimBLEServer*, NimBLEConnInfo&) {}
  virtual void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) {}
};

class NimBLECharacteristicCallbacks {
public:
  virtual ~NimBLECharacteristicCallbacks() {}
  virtual void onWrite(NimBLECharacteristic*, NimBLEConnInfo&) {}
};

namespace NIMBLE_PROPERTY {
  enum { WRITE = 1, WRITE_NR = 2, READ = 4, NOTIFY = 8 };
}

class NimBLECharacteristic {
public:
  int failures = 0;
  unsigned attempts = 0;
  unsigned fail_on_attempt = 0;
  std::vector<std::string> notifications;
  NimBLECharacteristicCallbacks* callbacks = nullptr;
  std::string value;
  void setCallbacks(NimBLECharacteristicCallbacks* callback) { callbacks = callback; }
  std::string getValue() const { return value; }
  void write(const std::string& data) {
    value = data;
    NimBLEConnInfo info;
    callbacks->onWrite(this, info);
  }
  bool notify(const uint8_t* data, size_t size, uint16_t = 0xFFFF) {
    ++attempts;
    if (attempts == fail_on_attempt) return false;
    if (failures != 0) {
      if (failures > 0) --failures;
      return false;
    }
    notifications.emplace_back(reinterpret_cast<const char*>(data), size);
    return true;
  }
};

class NimBLEService {
public:
  NimBLECharacteristic rx, tx;
  NimBLECharacteristic* createCharacteristic(const char*, int properties) {
    return properties & NIMBLE_PROPERTY::NOTIFY ? &tx : &rx;
  }
};

class NimBLEServer {
public:
  NimBLEServerCallbacks* callbacks = nullptr;
  NimBLEService service;
  bool connected = false;
  bool defer_disconnect = false;
  unsigned disconnects = 0;
  void setCallbacks(NimBLEServerCallbacks* value, bool) { callbacks = value; }
  NimBLEService* createService(const char*) { return &service; }
  unsigned getConnectedCount() const { return connected ? 1 : 0; }
  std::vector<uint16_t> getPeerDevices() const {
    return connected ? std::vector<uint16_t>{1} : std::vector<uint16_t>{};
  }
  bool disconnect(uint16_t) {
    ++disconnects;
    if (!defer_disconnect) finishDisconnect();
    return true;
  }
  void finishDisconnect(int reason = 0) {
    connected = false;
    NimBLEConnInfo info;
    callbacks->onDisconnect(this, info, reason);
  }
  void connect() {
    connected = true;
    NimBLEConnInfo info;
    callbacks->onConnect(this, info);
  }
};

class NimBLEAdvertising {
public:
  void enableScanResponse(bool) {}
  bool setName(const char*) { return true; }
  bool addServiceUUID(const char*) { return true; }
  bool start() { return true; }
};

class NimBLEDevice {
public:
  static NimBLEServer server;
  static NimBLEAdvertising advertising;
  static bool init(const char*) { return true; }
  static void deinit() {}
  static NimBLEServer* createServer() { return &server; }
  static NimBLEAdvertising* getAdvertising() { return &advertising; }
  static bool startAdvertising() { return true; }
};
