#include "ble_manager.h"
#include "command_handler.h"
#include "display_controller.h"
#include "nvs_storage.h"
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <WiFi.h>
#include <cassert>
#include <string>
#include <cstring>

FakeSerial Serial;
FakeArduinoOTA ArduinoOTA;
FakeWiFi WiFi;
Adafruit_NeoPixel* Adafruit_NeoPixel::last = nullptr;
static uint32_t now_ms;
uint32_t millis() { return now_ms; }
void delay(uint32_t ms) { now_ms += ms; }
void configTzTime(const char*, const char*) {}

static uint32_t fake_revision;
static CommandHandler* fake_handler;
static bool fake_disconnected;
static bool fake_connected;
static unsigned sent_messages;
static std::string last_message;
BLEManager::BLEManager() {}
BLEManager::~BLEManager() {}
bool BLEManager::begin() { return true; }
void BLEManager::set_command_handler(CommandHandler* handler) { fake_handler = handler; }
void BLEManager::update() {
  if (fake_disconnected) {
    fake_disconnected = false;
    fake_handler->client_disconnected();
  }
}
bool BLEManager::is_connected() const { return fake_connected; }
uint32_t BLEManager::boot_id() const { return 0x4A92C013; }
void BLEManager::diagnostics(char* out, size_t size) const {
  snprintf(out, size, "DIAGLOG:Reset=BROWNOUT|Disc=2|LastReason=520|NotifyFail=0|Uptime=9|Peers=1");
}
uint32_t BLEManager::state_revision() const { return fake_revision; }
uint32_t BLEManager::advance_state_revision() { return ++fake_revision; }
int BLEManager::send_message(const char* message) {
  ++sent_messages;
  last_message = message;
  return 1;
}

static bool has_saved;
static bool fail_save;
static unsigned save_calls;
static SavedDisplayState saved;
bool NVSStorage::init() { return true; }
bool NVSStorage::save(const SavedDisplayState& state) {
  ++save_calls;
  if (fail_save) return false;
  saved = state;
  has_saved = true;
  return true;
}
StorageLoadResult NVSStorage::load(SavedDisplayState& state) {
  if (!has_saved) return StorageLoadResult::NOT_FOUND;
  state = saved;
  return StorageLoadResult::OK;
}
bool NVSStorage::clear_all() { has_saved = false; return true; }

#include "../src/main_ble.cpp"

int main() {
  setup();
  assert(g_display_controller->get_brightness() == 179);
  assert(g_command_handler->process_command("COUNTER:DOWN:20"));
  assert(g_command_handler->process_command("COUNTER:NEXT"));
  assert(g_command_handler->process_command("TIMER:SET:UP:180"));
  assert(g_command_handler->process_command("BRIGHT:128"));
  assert(g_command_handler->process_command("COLOR:010203"));
  loop();
  assert(!has_saved);
  now_ms += 1998;
  loop();
  assert(!has_saved);
  now_ms += 1;
  loop();
  assert(has_saved);
  assert(saved.counter == 19 && !saved.counter_up && saved.counter_target == 0);
  assert(saved.timer_direction == TIMER_UP && saved.timer_seconds == 180);
  assert(saved.r == 1 && saved.g == 2 && saved.b == 3 && saved.brightness == 128);

  delete g_command_handler;
  delete g_ble_manager;
  delete g_display_controller;
  g_state_dirty = false;
  g_ota_initialized = false;
  setup();
  assert(g_display_controller->get_mode() == MODE_COUNTER);
  assert(g_display_controller->get_brightness() == 128);
  assert(g_display_controller->get_counter() == 19);
  assert(!g_display_controller->counter_counts_up());
  assert(g_display_controller->counter_target() == 0);
  assert(g_command_handler->timer_direction() == TIMER_UP);
  assert(g_command_handler->timer_seconds() == 180);
  assert(g_display_controller->get_timer_manager()->get_state() == TIMER_STOPPED);
  assert(g_command_handler->process_command("COUNTER:NEXT"));
  assert(g_display_controller->get_counter() == 18);
  assert(g_command_handler->process_command("TIMER:START"));
  assert(g_display_controller->get_timer_manager()->get_state() == TIMER_RUNNING);
  assert(g_display_controller->get_timer_manager()->get_seconds() == 0);

  fail_save = true;
  loop();
  now_ms += 2000;
  loop();
  const unsigned calls_after_failure = save_calls;
  assert(g_state_dirty);
  fail_save = false;
  now_ms += 2000;
  loop();
  assert(save_calls == calls_after_failure + 1);
  assert(!g_state_dirty && saved.counter == 18);

  assert(g_command_handler->process_command("TIMER:SET:DOWN:0"));
  assert(g_display_controller->get_timer_manager()->get_state() == TIMER_STOPPED);
  loop();
  now_ms += 2000;
  loop();
  assert(saved.timer_direction == TIMER_DOWN && saved.timer_seconds == 0);

  delete g_command_handler;
  delete g_ble_manager;
  delete g_display_controller;
  g_state_dirty = false;
  g_ota_initialized = false;
  setup();
  assert(g_command_handler->timer_direction() == TIMER_DOWN);
  assert(g_command_handler->timer_seconds() == 0);
  assert(g_display_controller->get_timer_manager()->get_state() == TIMER_STOPPED);
  assert(!g_command_handler->process_command("TIMER:START"));

  assert(g_command_handler->process_command("DIAG:START"));
  now_ms += 33;
  loop();
  assert(Adafruit_NeoPixel::last->pixels[0] == 0x640000);
  const uint32_t diagnostic_revision = fake_revision;
  const unsigned before_disconnect = sent_messages;
  fake_disconnected = true;
  now_ms += 33;
  loop();
  assert(!g_display_controller->is_led_test_active());
  assert(Adafruit_NeoPixel::last->pixels[0] != 0x640000);
  assert(fake_revision == diagnostic_revision + 1);
  assert(sent_messages == before_disconnect);
  assert(g_command_handler->process_command("STATUS"));
  assert(last_message.find("|Diagnostic=off") != std::string::npos);
  assert(g_command_handler->process_command("TIMER:START:UP"));
  fake_disconnected = true;
  loop();
  assert(g_display_controller->get_timer_manager()->get_state() == TIMER_RUNNING);

  assert(g_command_handler->process_command("TIMER:STOP"));
  assert(g_command_handler->process_command("DIAG:START"));
  assert(g_command_handler->process_command("SHOW:SNAKE"));
  assert(g_display_controller->get_show_mode() == SHOW_SNAKE);
  delete g_command_handler;
  delete g_ble_manager;
  delete g_display_controller;
  g_state_dirty = false;
  g_ota_initialized = false;
  setup();
  assert(!g_display_controller->is_led_test_active());
  assert(g_display_controller->get_show_mode() == SHOW_OFF);
  assert(g_command_handler->process_command("SHOW:RACE"));
  fake_disconnected = true;
  now_ms += 33;
  loop();
  assert(g_display_controller->get_show_mode() == SHOW_RACE);
  assert(g_command_handler->process_command("SHOW:STOP"));
  assert(g_command_handler->process_command("OTA:ENABLE"));
  loop();
  assert(g_command_handler->ota_state() == OTA_ERROR);
  assert(strcmp(g_command_handler->ota_error(), "NO_CREDENTIALS") == 0);
  assert(g_command_handler->process_command("OTA:DISABLE"));
  loop();
  assert(g_command_handler->ota_state() == OTA_OFF);
  assert(g_command_handler->process_command("MODE:COUNTER"));
  loop();
  fake_connected = true;
  const uint32_t before_score = fake_revision;
  assert(g_command_handler->process_command("SCORE:SET:12:7"));
  loop();
  assert(fake_revision == before_score + 1);
  assert(last_message.find("EVENT:4A92C013:") == 0);
  assert(last_message.find("|ScoreLeft=12|ScoreRight=7|") != std::string::npos);
  assert(g_command_handler->process_command("SCORE:SET:12:7"));
  const unsigned before_noop_loop = sent_messages;
  loop();
  assert(fake_revision == before_score + 1);
  assert(sent_messages == before_noop_loop);
  assert(!g_command_handler->process_command("SCORE:SET:100:7"));
  loop();
  assert(fake_revision == before_score + 1);
  assert(g_command_handler->process_command("SCORE:COLOR:LEFT:123456"));
  loop();
  assert(fake_revision == before_score + 2);
  assert(g_command_handler->process_command("BRIGHT:77"));
  loop();
  now_ms += 2000;
  loop();
  assert(saved.mode == MODE_COUNTER && saved.brightness == 77);
  fake_disconnected = true;
  fake_connected = false;
  loop();
  assert(g_display_controller->score(true) == 12 && g_display_controller->score(false) == 7);
  delete g_command_handler;
  delete g_ble_manager;
  delete g_display_controller;
  g_state_dirty = false;
  g_ota_initialized = false;
  setup();
  assert(g_display_controller->get_mode() == MODE_COUNTER);
  assert(g_display_controller->get_brightness() == 77);
  assert(g_display_controller->score(true) == 0 && g_display_controller->score(false) == 0);
  assert(g_display_controller->score_color(true) == 0x0000FF);
  delete g_command_handler;
  delete g_ble_manager;
  delete g_display_controller;
}
