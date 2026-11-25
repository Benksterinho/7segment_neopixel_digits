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
static unsigned disconnect_cleanups;
static std::string received_command;
static std::string rejected_command;
static BLEManager* active_manager;
static bool reconnect_during_command;
static int stale_send_result;
uint32_t millis() { return now_ms; }
void delay(uint32_t duration) {
  now_ms += duration;
  if (disconnect_on_delay) {
    disconnect_on_delay = false;
    NimBLEDevice::server.disconnect(1);
  }
}
CommandHandler::CommandHandler(DisplayController*, BLEManager*) {}
bool CommandHandler::process_command(const char* line) {
  received_command = line;
  if (reconnect_during_command) {
    reconnect_during_command = false;
    NimBLEDevice::server.finishDisconnect();
    NimBLEDevice::server.connect();
    stale_send_result = active_manager->send_message("@24:PONG");
  }
  return true;
}
void CommandHandler::respond_error(const char*, const char*) {}
void CommandHandler::respond_busy(const char* line) { rejected_command = line; }
void CommandHandler::client_disconnected() { ++disconnect_cleanups; }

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

  CommandHandler handler(nullptr, &manager);
  manager.set_command_handler(&handler);
  manager.update();
  assert(disconnect_cleanups == 1);
  NimBLECharacteristic& rx = NimBLEDevice::server.service.rx;
  rx.write("@17:pow");
  rx.write("er:off\r\n@18:STATUS\n");
  manager.update();
  assert(received_command == "@17:power:off");
  manager.update();
  assert(received_command == "@18:STATUS");
  for (int i = 0; i < 8; ++i) rx.write("@1:PING\n");
  rx.write("@4294967295:POWER:OFF\n");
  manager.update();
  assert(rejected_command == "@4294967295:");
  rx.write("@23:partial");
  NimBLEDevice::server.finishDisconnect(37);
  NimBLEDevice::server.connect();
  rx.write("@24:PING\n");
  assert(Serial.output.find("reason=37 handle=1 boot=") != std::string::npos);
  assert(Serial.output.find("queued=8 transmitting=0") != std::string::npos);
  char diag[96];
  manager.diagnostics(diag, sizeof(diag));
  assert(std::string(diag).find("DIAGLOG:Reset=BROWNOUT|") == 0);
  assert(std::string(diag).find("|LastReason=37|") != std::string::npos);
  assert(std::string(diag).find("|NotifyFail=1|") != std::string::npos);
  manager.update();
  assert(disconnect_cleanups == 2);
  manager.update();
  assert(received_command == "@24:PING");
  active_manager = &manager;
  reconnect_during_command = true;
  rx.write("@25:PING\n");
  manager.update();
  assert(stale_send_result == -1);
}
