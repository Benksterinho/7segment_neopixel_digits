#include "ble_manager.h"
#include "command_handler.h"
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <cassert>

FakeSerial Serial;
NimBLEServer NimBLEDevice::server;
NimBLEAdvertising NimBLEDevice::advertising;
static uint32_t now_ms;
static bool disconnect_on_delay;
uint32_t millis() { return now_ms; }
void delay(uint32_t duration) {
  now_ms += duration;
  if (disconnect_on_delay) {
    disconnect_on_delay = false;
    NimBLEDevice::server.disconnect(1);
  }
}
bool CommandHandler::process_command(const char*) { return true; }
void CommandHandler::respond_error(const char*, const char*) {}

int main() {
  BLEManager manager;
  assert(manager.begin());
  NimBLEDevice::server.connect();
  NimBLECharacteristic& tx = NimBLEDevice::server.service.tx;

  assert(manager.send_message("PONG") == 5);
  assert(tx.notifications.size() == 1 && tx.notifications[0] == "PONG\n");
  tx.notifications.clear();
  assert(manager.send_message("1234567890123456789") == 20);
  assert(tx.notifications.size() == 1 &&
         tx.notifications[0] == "1234567890123456789\n");
  tx.notifications.clear();
  tx.fail_on_attempt = tx.attempts + 2;
  assert(manager.send_message("12345678901234567890") == 21);
  assert(tx.notifications.size() == 2 &&
         tx.notifications[0] == "12345678901234567890" &&
         tx.notifications[1] == "\n");
  assert(tx.attempts == tx.fail_on_attempt + 1);
  tx.fail_on_attempt = 0;

  tx.notifications.clear();
  tx.failures = 3;
  const uint32_t started = now_ms;
  assert(manager.send_message("OK") == 3);
  assert(now_ms > started && tx.notifications.size() == 1 &&
         tx.notifications[0] == "OK\n");

  tx.failures = -1;
  disconnect_on_delay = true;
  assert(manager.send_message("OK") == -1);
  assert(NimBLEDevice::server.disconnects == 1);
  assert(!manager.is_connected());
  NimBLEDevice::server.connect();

  tx.failures = -1;
  NimBLEDevice::server.defer_disconnect = true;
  const uint32_t timeout_started = now_ms;
  const unsigned attempts_started = tx.attempts;
  assert(manager.send_message("STATUS") == -1);
  assert(now_ms - timeout_started == 100);
  assert(tx.attempts - attempts_started == 51);
  assert(NimBLEDevice::server.disconnects == 2);
  assert(!manager.is_connected());
  manager.update();
  tx.failures = 0;
  assert(manager.send_message("PONG") == -1);
  NimBLEDevice::server.finishDisconnect();
  NimBLEDevice::server.connect();
  assert(manager.send_message("PONG") == 5);
}
