#include "ble_manager.h"
#include "command_handler.h"
#include "display_controller.h"
#include "nvs_storage.h"
#include <Arduino.h>
#include <cassert>
#include <string>

FakeSerial Serial;
Adafruit_NeoPixel* Adafruit_NeoPixel::last = nullptr;
static uint32_t now_ms;
uint32_t millis() { return now_ms; }

static std::string response;
static uint32_t fake_revision;
BLEManager::BLEManager() {}
BLEManager::~BLEManager() {}
bool BLEManager::is_connected() const { return true; }
uint32_t BLEManager::boot_id() const { return 0x4A92C013; }
void BLEManager::diagnostics(char* out, size_t size) const {
  snprintf(out, size, "DIAGLOG:Reset=BROWNOUT|Disc=2|LastReason=520|NotifyFail=0|Uptime=9|Peers=1");
}
uint32_t BLEManager::state_revision() const { return fake_revision; }
uint32_t BLEManager::advance_state_revision() { return ++fake_revision; }
int BLEManager::send_message(const char* message) {
  response += message;
  response += '\n';
  return static_cast<int>(response.size());
}
bool NVSStorage::clear_all() { return true; }

int main() {
  DisplayController display;
  assert(display.begin());
  BLEManager ble;
  CommandHandler commands(&display, &ble);
  assert(commands.process_command("counter:up:2"));
  assert(display.get_counter() == 0);
  assert(commands.process_command("COUNTER:NEXT"));
  assert(commands.process_command("COUNTER:NEXT"));
  assert(!commands.process_command("COUNTER:NEXT"));
  assert(display.get_counter() == 2);
  assert(commands.process_command("COUNTER:DOWN:2"));
  assert(commands.process_command("COUNTER:NEXT"));
  assert(display.get_counter() == 1);
  assert(!commands.process_command("COUNTER:UP:10000"));
  assert(!commands.process_command("BRIGHT:abc"));
  assert(!commands.process_command("BRIGHT:256"));
  assert(!commands.process_command("COLOR:FF00AAZ"));
  assert(!commands.process_command("SYNC_TIME:123abc"));

  response.clear();
  assert(commands.process_command("INFO"));
  assert(response.find("Protocol=2|Capabilities=EVENT,REVISION,TXID,OTA,SHOW,SCOREBOARD|Boot=4A92C013\n") !=
         std::string::npos);
  assert(commands.process_command("COLOR:FF00AA"));
  uint8_t red, green, blue;
  display.get_color(&red, &green, &blue);
  assert(red == 255 && green == 0 && blue == 170);
  assert(commands.process_command("color:ff00aa"));
  display.get_color(&red, &green, &blue);
  assert(red == 255 && green == 0 && blue == 170);
  assert(!commands.process_command("COLOR:FF00A"));
  assert(!commands.process_command("COLOR:FF00AG"));
  response.clear();
  assert(commands.process_command("STATUS"));
  assert(response.find("STATUS:4A92C013:0|Device=") == 0);
  assert(response.find("|Clock=") != std::string::npos);
  assert(response.find("|Diagnostic=off|OTA=") != std::string::npos);
  assert(response.find(
      "|OTA=OFF|OTA_IP=none|OTA_ERROR=none|Show=OFF|ScoreLeft=0|ScoreRight=0"
      "|ScoreColorLeft=0000FF|ScoreColorRight=00FF00\n") != std::string::npos);
  response.clear();
  commands.publish_state_event();
  assert(response.find("EVENT:4A92C013:1|Device=") == 0);

  response.clear();
  assert(commands.process_command("@4294967295:power:off"));
  assert(response == "@4294967295:OK:POWER:off\n");
  response.clear();
  assert(!commands.process_command("@17:power:invalid"));
  assert(response == "@17:ERROR:POWER:Use on/off or 1/0\n");
  response.clear();
  assert(commands.process_command("@18:INFO"));
  assert(response.find("@18:INFO:Device=") == 0);
  response.clear();
  assert(commands.process_command("@19:STATUS"));
  assert(response.find("@19:STATUS:4A92C013:1|") == 0);
  response.clear();
  assert(commands.process_command("@20:PING"));
  assert(response == "@20:PONG\n");
  response.clear();
  assert(commands.process_command("@21:DIAGLOG"));
  assert(response == "@21:DIAGLOG:Reset=BROWNOUT|Disc=2|LastReason=520|NotifyFail=0|Uptime=9|Peers=1\n");
  response.clear();
  assert(!commands.process_command("@4294967296:POWER:ON"));
  assert(response == "ERROR:COMMAND:Invalid transaction\n");
  response.clear();
  commands.respond_busy("@4294967295:POWER:ON");
  assert(response == "@4294967295:ERROR:COMMAND:BUSY\n");
  assert(commands.process_command("POWER:ON"));

  response.clear();
  const uint32_t generation_before_show = display.get_state_generation();
  assert(commands.process_command("@25:SHOW:SNAKE"));
  assert(response == "@25:OK:SHOW:SNAKE\n");
  assert(display.get_show_mode() == SHOW_SNAKE);
  assert(display.get_state_generation() == generation_before_show + 1);
  response.clear();
  assert(!commands.process_command("@26:SHOW:WIDGET"));
  assert(response.find("@26:ERROR:SHOW:") == 0);
  assert(display.get_show_mode() == SHOW_SNAKE);
  const uint32_t generation_during_show = display.get_state_generation();
  assert(!commands.process_command("BRIGHT:256"));
  assert(display.get_show_mode() == SHOW_SNAKE);
  assert(display.get_state_generation() == generation_during_show);
  response.clear();
  assert(commands.process_command("STATUS"));
  assert(response.find("|Show=SNAKE|") != std::string::npos);
  response.clear();
  commands.publish_state_event();
  assert(response.find("|Show=SNAKE|") != std::string::npos);
  assert(commands.process_command("SHOW:STOP"));
  assert(display.get_show_mode() == SHOW_OFF);

  response.clear();
  assert(commands.process_command("@101:SCORE:SET:7:12"));
  assert(response == "@101:OK:SCORE:7:12\n");
  assert(display.get_mode() == MODE_SCOREBOARD);
  assert(commands.process_command("SCORE:LEFT:INC"));
  assert(commands.process_command("SCORE:LEFT:DEC"));
  assert(commands.process_command("SCORE:RIGHT:INC"));
  assert(commands.process_command("SCORE:RIGHT:DEC"));
  assert(display.score(true) == 7 && display.score(false) == 12);
  assert(commands.process_command("SCORE:COLOR:LEFT:123456"));
  assert(commands.process_command("SCORE:COLOR:RIGHT:abcdef"));
  assert(display.score_color(true) == 0x123456 && display.score_color(false) == 0xABCDEF);
  assert(commands.process_command("SCORE:RESET"));
  assert(display.score(true) == 0 && display.score(false) == 0);
  assert(display.score_color(true) == 0x123456 && display.score_color(false) == 0xABCDEF);
  display.get_color(&red, &green, &blue);
  assert(red == 255 && green == 0 && blue == 170);
  const uint32_t score_generation = display.get_state_generation();
  assert(commands.process_command("SCORE:RESET"));
  assert(display.get_state_generation() == score_generation);
  const char* invalid_score[] = {
      "SCORE:SET:-1:0", "SCORE:SET:100:0", "SCORE:SET:0:100",
      "SCORE:SET:X:1", "SCORE:SET:1:1:1", "SCORE:MIDDLE:INC",
      "SCORE:LEFT:DEC", "SCORE:COLOR:MIDDLE:123456",
      "SCORE:COLOR:LEFT:12345G"
  };
  for (const char* command : invalid_score) {
    assert(!commands.process_command(command));
    assert(display.get_state_generation() == score_generation);
  }
  assert(commands.process_command("SCORE:SET:99:99"));
  assert(!commands.process_command("SCORE:RIGHT:INC"));
  response.clear();
  assert(commands.process_command("@102:STATUS"));
  assert(response.find("@102:STATUS:") == 0);
  assert(response.find("|Mode=SCOREBOARD|") != std::string::npos);
  assert(response.find("|ScoreLeft=99|ScoreRight=99|ScoreColorLeft=123456|ScoreColorRight=ABCDEF") != std::string::npos);
  response.clear();
  commands.publish_state_event();
  assert(response.find("EVENT:") == 0);
  assert(response.find("|ScoreLeft=99|ScoreRight=99|") != std::string::npos);
  commands.client_disconnected();
  assert(display.score(true) == 99 && display.score(false) == 99);
  assert(commands.process_command("MODE:TIME"));
  assert(commands.process_command("SCORE:COLOR:LEFT:000001"));
  assert(display.get_mode() == MODE_TIME);
  assert(commands.process_command("SCORE:LEFT:DEC"));
  assert(display.get_mode() == MODE_SCOREBOARD);
  assert(commands.process_command("COUNTER:5"));
  assert(display.get_mode() == MODE_COUNTER);
  assert(display.score(true) == 98 && display.score(false) == 99);

  assert(commands.process_command("SHOW:RAINBOW"));
  assert(commands.process_command("TIMER:STATUS"));
  assert(display.get_show_mode() == SHOW_RAINBOW);
  assert(!commands.process_command("TIMER:PAUSE"));
  assert(display.get_show_mode() == SHOW_RAINBOW);
  assert(commands.process_command("SHOW:STOP"));

  assert(commands.process_command("SHOW:SPINNER"));
  assert(commands.process_command("COUNTER:NEXT"));
  assert(display.get_show_mode() == SHOW_OFF);
  assert(display.get_mode() == MODE_COUNTER);

  response.clear();
  assert(commands.process_command("@21:OTA:ENABLE"));
  assert(response.find("@21:OK:OTA:enabling\n") != std::string::npos);
  assert(response.find("EVENT:4A92C013:") != std::string::npos);
  assert(response.find("|OTA=CONNECTING|") != std::string::npos);
  assert(commands.ota_state() == OTA_CONNECTING);
  response.clear();
  assert(commands.process_command("@22:OTA:STATUS"));
  assert(response == "@22:OK:OTA:CONNECTING\n");
  response.clear();
  assert(commands.process_command("@23:OTA:DISABLE"));
  assert(response.find("@23:OK:OTA:off\n") != std::string::npos);
  assert(commands.ota_state() == OTA_OFF);
  assert(!commands.process_command("@24:OTA:INVALID"));

  response.clear();
  assert(commands.process_command("DIAG:START"));
  assert(response == "OK:DIAG:STARTED\n");
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->pixels[0] == 0x640000);
  assert(commands.process_command("STATUS"));
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->pixels[0] == 0x640000);
  assert(commands.process_command("BRIGHT:100"));
  now_ms += 33;
  display.update();
  assert(Adafruit_NeoPixel::last->brightness == 100);
  assert(!commands.process_command("DIAG:INVALID"));
  assert(commands.process_command("DIAG:START"));
  assert(commands.process_command("DIAG:STOP"));
  assert(commands.process_command("POWER:OFF"));
  assert(!commands.process_command("DIAG:START"));
  assert(commands.process_command("POWER:ON"));

  assert(commands.process_command("TIMER:START:UP:2"));
  assert(!commands.process_command("DIAG:START"));
  assert(display.get_mode() == MODE_TIMER);
  assert(display.get_timer_manager()->get_direction() == TIMER_UP);
  now_ms += 1000;
  assert(display.get_timer_manager()->get_seconds() == 1);
  assert(commands.process_command("TIMER:PAUSE"));
  assert(!commands.process_command("TIMER:PAUSE"));
  assert(commands.process_command("TIMER:RESUME"));
  assert(commands.process_command("TIMER:START:DOWN:300"));
  assert(display.get_timer_manager()->get_seconds() == 300);
  assert(!commands.process_command("TIMER:START:DOWN:300X"));
  assert(!commands.process_command("TIMER:START:UP:6000"));
  assert(commands.process_command("TIMER:START:UP"));
  assert(display.get_timer_manager()->get_direction() == TIMER_UP);
  assert(commands.process_command("TIMER:SET:DOWN:15"));
  assert(display.get_timer_manager()->get_state() == TIMER_STOPPED);
  assert(commands.process_command("TIMER:START"));
  assert(display.get_timer_manager()->get_seconds() == 15);
  response.clear();
  assert(commands.process_command("TIMER:SET:DOWN:0"));
  assert(response == "OK:TIMER:TIMER:STOPPED:DOWN:00:00\n");
  assert(display.get_timer_manager()->get_state() == TIMER_STOPPED);
  assert(commands.timer_direction() == TIMER_DOWN && commands.timer_seconds() == 0);
  assert(!commands.process_command("TIMER:START"));
  assert(!commands.process_command("TIMER:START:DOWN:0"));
  assert(!commands.process_command("TIMER:SET:0"));
  assert(commands.timer_direction() == TIMER_DOWN && commands.timer_seconds() == 0);
  assert(commands.restore_timer_settings(TIMER_UP, 40));
  assert(commands.timer_direction() == TIMER_UP);
  assert(commands.timer_seconds() == 40);
  assert(!commands.restore_timer_settings(TIMER_UP, 6000));
  assert(commands.process_command("TIMER:START"));
  assert(display.get_timer_manager()->get_direction() == TIMER_UP);
  assert(display.get_timer_manager()->get_seconds() == 0);
  assert(commands.process_command("TIMER:START:DOWN:1"));
  now_ms += 1000;
  display.update();
  assert(display.get_timer_manager()->get_state() == TIMER_FINISHED);
  assert(commands.process_command("SCORE:RESET"));
  assert(display.get_timer_manager()->get_state() == TIMER_FINISHED);
  now_ms += 33;
  display.update();
  assert(display.get_mode() == MODE_TIMER);
  assert(commands.process_command("STATUS"));
  assert(response.find("TIMER:FINISHED:DOWN:00:00") != std::string::npos);
  assert(commands.process_command("TIMER:STOP"));
  assert(display.get_mode() == MODE_TIME);
  assert(display.get_timer_manager()->get_state() == TIMER_STOPPED);
  assert(commands.process_command("RESET"));
  assert(display.counter_counts_up());
  assert(display.counter_target() == 9999);
  assert(display.get_counter() == 0);
  assert(display.score(true) == 0 && display.score(false) == 0);
  assert(display.score_color(true) == 0x0000FF && display.score_color(false) == 0x00FF00);
  assert(!response.empty());

  assert(commands.process_command("TIMER:START:DOWN:1"));
  assert(commands.process_command("SHOW:SPARK"));
  assert(display.get_show_mode() == SHOW_SPARK);
  assert(display.get_timer_manager()->get_state() == TIMER_RUNNING);
  now_ms += 1000;
  display.update();
  assert(display.get_timer_manager()->get_state() == TIMER_FINISHED);
  assert(display.get_show_mode() == SHOW_SPARK);
  assert(commands.process_command("SHOW:STOP"));
  assert(display.get_mode() == MODE_TIMER);
  assert(display.get_timer_manager()->get_state() == TIMER_FINISHED);
}
