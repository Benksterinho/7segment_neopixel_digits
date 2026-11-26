#include "command_handler.h"
#include "display_controller.h"
#include "ble_manager.h"
#include "ble_commands.h"
#include "ble_config.h"
#include "timer_manager.h"
#include "nvs_storage.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cctype>

CommandHandler::CommandHandler(DisplayController* display, BLEManager* ble)
    : _display(display), _ble(ble), _timer_direction(TIMER_DOWN), _timer_seconds(0),
      _transaction_id(0), _ota_state(OTA_OFF) {
  _ota_ip[0] = '\0';
  _ota_error[0] = '\0';
}

timer_direction_t CommandHandler::timer_direction() const { return _timer_direction; }
uint32_t CommandHandler::timer_seconds() const { return _timer_seconds; }
ble_ota_state_t CommandHandler::ota_state() const { return _ota_state; }
const char* CommandHandler::ota_ip() const { return _ota_ip; }
const char* CommandHandler::ota_error() const { return _ota_error; }

void CommandHandler::set_ota_state(ble_ota_state_t state, const char* ip,
                                  const char* error, bool publish) {
  _ota_state = state;
  snprintf(_ota_ip, sizeof(_ota_ip), "%s",
           ip && ip[0] ? ip : "none");
  snprintf(_ota_error, sizeof(_ota_error), "%s",
           error && error[0] ? error : "none");
  if (publish) publish_state_event();
}

bool CommandHandler::restore_timer_settings(timer_direction_t direction, uint32_t seconds) {
  if ((direction != TIMER_DOWN && direction != TIMER_UP) ||
      seconds > TimerManager::MAX_SECONDS) return false;
  _timer_direction = direction;
  _timer_seconds = seconds;
  return true;
}

static bool parse_unsigned(const char* text, unsigned long max, unsigned long& value) {
  if (!text || !*text) return false;
  value = 0;
  for (const char* p = text; *p; ++p) {
    if (*p < '0' || *p > '9') return false;
    const unsigned int digit = *p - '0';
    if (value > (max - digit) / 10) return false;
    value = value * 10 + digit;
  }
  return value <= max;
}

static uint8_t hex_value(char c) {
  return static_cast<uint8_t>(c <= '9' ? c - '0' : c - 'A' + 10);
}

static bool parse_rgb(const char* data, uint32_t& rgb) {
  if (!data || strlen(data) != 6 || strspn(data, "0123456789ABCDEF") != 6)
    return false;
  rgb = 0;
  for (const char* p = data; *p; ++p) rgb = (rgb << 4) | hex_value(*p);
  return true;
}

static bool parse_transaction(const char*& line, uint32_t& id) {
  id = 0;
  if (*line != '@') return true;
  const char* p = line + 1;
  if (*p < '1' || *p > '9') return false;
  uint32_t value = 0;
  while (*p >= '0' && *p <= '9') {
    const uint32_t digit = *p++ - '0';
    if (value > (UINT32_MAX - digit) / 10) return false;
    value = value * 10 + digit;
  }
  if (*p != ':') return false;
  id = value;
  line = p + 1;
  return true;
}

bool CommandHandler::process_command(const char* line) {
  if (!line || strlen(line) == 0) {
    return false;
  }
  if (!parse_transaction(line, _transaction_id)) {
    respond_error("COMMAND", "Invalid transaction");
    return false;
  }
  const bool result = _process_command(line);
  _transaction_id = 0;
  return result;
}

void CommandHandler::respond_busy(const char* line) {
  if (!parse_transaction(line, _transaction_id)) _transaction_id = 0;
  respond_error("COMMAND", "BUSY");
  _transaction_id = 0;
}

void CommandHandler::client_disconnected() {
  _display->stop_led_test();
}

bool CommandHandler::_process_command(const char* line) {

  // Parse command format: COMMAND:DATA
  char command[32] = {0};
  char data[224] = {0};

  const char* colon = strchr(line, ':');
  if (colon) {
    size_t cmd_len = colon - line;
    if (cmd_len >= sizeof(command)) cmd_len = sizeof(command) - 1;
    strncpy(command, line, cmd_len);
    command[cmd_len] = '\0';

    const char* data_start = colon + 1;
    strncpy(data, data_start, sizeof(data) - 1);
    data[sizeof(data) - 1] = '\0';
  } else {
    strncpy(command, line, sizeof(command) - 1);
    command[sizeof(command) - 1] = '\0';
  }

  for (char* p = command; *p; ++p) *p = static_cast<char>(toupper(static_cast<unsigned char>(*p)));
  for (char* p = data; *p; ++p) *p = static_cast<char>(toupper(static_cast<unsigned char>(*p)));

  if (strcmp(command, "DIAG") != 0 && strcmp(command, "STATUS") != 0 &&
      strcmp(command, "INFO") != 0 && strcmp(command, "MODES") != 0 &&
      strcmp(command, "PING") != 0 && strcmp(command, "DIAGLOG") != 0 &&
      strcmp(command, "SCORE") != 0 &&
      !(strcmp(command, "TIMER") == 0 && strcmp(data, "STATUS") == 0)) {
    _display->stop_led_test();
  }

  const bool show_active = _display->get_show_mode() != SHOW_OFF;
  bool handled;
  if (strcmp(command, "COLOR") == 0) {
    handled = _handle_color(data);
  } else if (strcmp(command, "BRIGHT") == 0) {
    handled = _handle_brightness(data);
  } else if (strcmp(command, "MODE") == 0) {
    handled = _handle_mode(data);
  } else if (strcmp(command, "COUNTER") == 0) {
    handled = _handle_counter(data);
  } else if (strcmp(command, "SCORE") == 0) {
    handled = _handle_score(data);
  } else if (strcmp(command, "POWER") == 0) {
    handled = _handle_power(data);
  } else if (strcmp(command, "SHOW") == 0) {
    handled = _handle_show(data);
  } else if (strcmp(command, "INFO") == 0) {
    handled = _handle_info(data);
  } else if (strcmp(command, "MODES") == 0) {
    handled = _handle_modes(data);
  } else if (strcmp(command, "STATUS") == 0) {
    handled = _handle_status(data);
  } else if (strcmp(command, "SYNC_TIME") == 0) {
    handled = _handle_sync_time(data);
  } else if (strcmp(command, "RESET") == 0) {
    handled = _handle_reset(data);
  } else if (strcmp(command, "DIAGLOG") == 0) {
    handled = _handle_diaglog(data);
  } else if (strcmp(command, "PING") == 0) {
    handled = _handle_ping(data);
  } else if (strcmp(command, "TIMER") == 0) {
    handled = _handle_timer(data);
  } else if (strcmp(command, "DIAG") == 0) {
    handled = _handle_diagnostic(data);
  } else if (strcmp(command, "OTA") == 0) {
    handled = _handle_ota(data);
  } else {
    respond_error(command, "Unknown command");
    return false;
  }

  if (handled && strcmp(command, "COUNTER") == 0) {
    _display->set_mode(MODE_COUNTER);
  }
  if (handled && show_active) {
    const bool normal_mutation =
        strcmp(command, "COLOR") == 0 || strcmp(command, "BRIGHT") == 0 ||
        strcmp(command, "MODE") == 0 || strcmp(command, "COUNTER") == 0 ||
        (strcmp(command, "SCORE") == 0 && strncmp(data, "COLOR:", 6) != 0) ||
        strcmp(command, "POWER") == 0 ||
        (strcmp(command, "TIMER") == 0 && strcmp(data, "STATUS") != 0) ||
        strcmp(command, "SYNC_TIME") == 0 || strcmp(command, "RESET") == 0 ||
        (strcmp(command, "DIAG") == 0 && strcmp(data, "START") == 0);
    if (normal_mutation) {
      _display->set_show_mode(SHOW_OFF);
    }
  }
  return handled;
}

void CommandHandler::publish_state_event() {
  if (!_ble) return;
  _ble->advance_state_revision();
  if (_ble->is_connected()) _send_snapshot("EVENT");
}

bool CommandHandler::_handle_diagnostic(const char* data) {
  if (strcmp(data, "STOP") == 0) {
    _display->stop_led_test();
    respond_ok("DIAG", "STOPPED");
    return true;
  }
  if (strcmp(data, "START") != 0) {
    respond_error("DIAG", "Use START or STOP");
    return false;
  }
  if (!_display->start_led_test()) {
    respond_error("DIAG", "Requires display on, brightness above zero, and stopped timer");
    return false;
  }
  respond_ok("DIAG", "STARTED");
  return true;
}

void CommandHandler::respond(const char* response) {
  if (_ble) {
    char framed[512];
    if (_transaction_id) {
      snprintf(framed, sizeof(framed), "@%lu:%s",
               static_cast<unsigned long>(_transaction_id), response);
      response = framed;
    }
    if (_ble->send_message(response) < 0) {
      Serial.println("ERROR: Failed to send BLE response");
    }
  }
}

void CommandHandler::respond_ok(const char* command, const char* data) {
  char response[256];
  if (data && strlen(data) > 0) {
    snprintf(response, sizeof(response), "OK:%s:%s", command, data);
  } else {
    snprintf(response, sizeof(response), "OK:%s", command);
  }
  respond(response);
}

void CommandHandler::respond_error(const char* command, const char* reason) {
  char response[256];
  if (reason && strlen(reason) > 0) {
    snprintf(response, sizeof(response), "ERROR:%s:%s", command, reason);
  } else {
    snprintf(response, sizeof(response), "ERROR:%s", command);
  }
  respond(response);
}

bool CommandHandler::_handle_color(const char* data) {
  if (!data || strlen(data) == 0) {
    respond_error("COLOR", "Missing RGB value");
    return false;
  }

  uint32_t rgb;
  if (!parse_rgb(data, rgb)) {
    respond_error("COLOR", "Invalid format (use RRGGBB hex)");
    return false;
  }

  const uint8_t r = static_cast<uint8_t>(rgb >> 16);
  const uint8_t g = static_cast<uint8_t>(rgb >> 8);
  const uint8_t b = static_cast<uint8_t>(rgb);
  _display->set_color(r, g, b);
  respond_ok("COLOR", data);
  return true;
}

bool CommandHandler::_handle_brightness(const char* data) {
  if (!data || strlen(data) == 0) {
    respond_error("BRIGHT", "Missing value");
    return false;
  }

  unsigned long brightness;
  if (!parse_unsigned(data, 255, brightness)) {
    respond_error("BRIGHT", "Value must be 0-255");
    return false;
  }

  _display->set_brightness(static_cast<uint8_t>(brightness));
  char response[32];
  snprintf(response, sizeof(response), "%lu", brightness);
  respond_ok("BRIGHT", response);
  return true;
}

bool CommandHandler::_handle_mode(const char* data) {
  if (!data || strlen(data) == 0) {
    respond_error("MODE", "Missing mode");
    return false;
  }

  if (strcmp(data, "TIME") == 0) {
    _display->set_mode(MODE_TIME);
    respond_ok("MODE", "TIME");
    return true;
  } else if (strcmp(data, "COUNTER") == 0) {
    _display->set_mode(MODE_COUNTER);
    respond_ok("MODE", "COUNTER");
    return true;
  } else if (strcmp(data, "SCOREBOARD") == 0) {
    _display->set_mode(MODE_SCOREBOARD);
    respond_ok("MODE", "SCOREBOARD");
    return true;
  } else if (strcmp(data, "TIMER") == 0) {
    _display->set_mode(MODE_TIMER);
    respond_ok("MODE", "TIMER");
    return true;
  } else if (strcmp(data, "OFF") == 0) {
    _display->set_mode(MODE_OFF);
    respond_ok("MODE", "OFF");
    return true;
  } else {
    respond_error("MODE", "Unknown (TIME, COUNTER, SCOREBOARD, TIMER, OFF)");
    return false;
  }
}

bool CommandHandler::_handle_score(const char* data) {
  if (strcmp(data, "SHOW") == 0 || strcmp(data, "RESET") == 0) {
    if (strcmp(data, "RESET") == 0) _display->set_scores(0, 0);
    _display->set_mode(MODE_SCOREBOARD);
  } else if (strncmp(data, "SET:", 4) == 0) {
    const char* separator = strchr(data + 4, ':');
    char left_text[4];
    if (!separator || separator == data + 4 ||
        static_cast<size_t>(separator - (data + 4)) >= sizeof(left_text)) {
      respond_error("SCORE", "Scores must be 0-99");
      return false;
    }
    const size_t length = separator - (data + 4);
    memcpy(left_text, data + 4, length);
    left_text[length] = '\0';
    unsigned long left, right;
    if (!parse_unsigned(left_text, 99, left) ||
        !parse_unsigned(separator + 1, 99, right)) {
      respond_error("SCORE", "Scores must be 0-99");
      return false;
    }
    _display->set_scores(static_cast<uint8_t>(left), static_cast<uint8_t>(right));
    _display->set_mode(MODE_SCOREBOARD);
  } else if (strncmp(data, "COLOR:", 6) == 0) {
    const char* color = nullptr;
    bool left;
    if (strncmp(data + 6, "LEFT:", 5) == 0) {
      left = true;
      color = data + 11;
    } else if (strncmp(data + 6, "RIGHT:", 6) == 0) {
      left = false;
      color = data + 12;
    } else {
      respond_error("SCORE", "Invalid side");
      return false;
    }
    uint32_t rgb;
    if (!parse_rgb(color, rgb)) {
      respond_error("SCORE", "Invalid RGB");
      return false;
    }
    _display->set_score_color(left, rgb);
  } else {
    bool left;
    const char* action;
    if (strncmp(data, "LEFT:", 5) == 0) {
      left = true;
      action = data + 5;
    } else if (strncmp(data, "RIGHT:", 6) == 0) {
      left = false;
      action = data + 6;
    } else {
      respond_error("SCORE", "Invalid command or side");
      return false;
    }
    const bool increment = strcmp(action, "INC") == 0;
    if (!increment && strcmp(action, "DEC") != 0) {
      respond_error("SCORE", "Invalid action");
      return false;
    }
    if (!_display->step_score(left, increment)) {
      respond_error("SCORE", "Score limit reached");
      return false;
    }
    _display->set_mode(MODE_SCOREBOARD);
  }
  _display->stop_led_test();
  char result[24];
  snprintf(result, sizeof(result), "%u:%u", _display->score(true),
           _display->score(false));
  respond_ok("SCORE", result);
  return true;
}

bool CommandHandler::_handle_counter(const char* data) {
  if (!data || strlen(data) == 0) {
    respond_error("COUNTER", "Missing value");
    return false;
  }
  if (strcmp(data, "NEXT") == 0) {
    if (!_display->step_counter()) {
      respond_error("COUNTER", "End count reached");
      return false;
    }
  } else if (strncmp(data, "UP:", 3) == 0 || strncmp(data, "DOWN:", 5) == 0) {
    const bool up = data[0] == 'U';
    unsigned long endpoint;
    if (!parse_unsigned(data + (up ? 3 : 5), 9999, endpoint) ||
        !_display->configure_counter(up, static_cast<uint16_t>(endpoint))) {
      respond_error("COUNTER", "End count must be 1-9999");
      return false;
    }
    _display->set_mode(MODE_COUNTER);
  } else if (*data == '+' || *data == '-') {
    unsigned long amount;
    if (!parse_unsigned(data + 1, 9999, amount)) {
      respond_error("COUNTER", "Invalid step");
      return false;
    }
    _display->increment_counter(*data == '+' ? static_cast<int16_t>(amount)
                                               : -static_cast<int16_t>(amount));
  } else {
    unsigned long value;
    if (!parse_unsigned(data, 9999, value)) {
      respond_error("COUNTER", "Value must be 0-9999");
      return false;
    }
    _display->set_counter(static_cast<uint16_t>(value));
  }
  char response[32];
  snprintf(response, sizeof(response), "%u", _display->get_counter());
  respond_ok("COUNTER", response);
  return true;
}

bool CommandHandler::_handle_power(const char* data) {
  if (!data || strlen(data) == 0) {
    respond_error("POWER", "Missing on/off");
    return false;
  }

  if (strcmp(data, "ON") == 0 || strcmp(data, "1") == 0) {
    _display->set_power(true);
    respond_ok("POWER", "on");
    return true;
  } else if (strcmp(data, "OFF") == 0 || strcmp(data, "0") == 0) {
    _display->set_power(false);
    respond_ok("POWER", "off");
    return true;
  } else {
    respond_error("POWER", "Use on/off or 1/0");
    return false;
  }
}

bool CommandHandler::_handle_show(const char* data) {
  ble_show_mode_t mode;
  if (strcmp(data, "STOP") == 0) {
    mode = SHOW_OFF;
  } else if (strcmp(data, "RAINBOW") == 0) {
    mode = SHOW_RAINBOW;
  } else if (strcmp(data, "SNAKE") == 0) {
    mode = SHOW_SNAKE;
  } else if (strcmp(data, "SPINNER") == 0) {
    mode = SHOW_SPINNER;
  } else if (strcmp(data, "SPARK") == 0) {
    mode = SHOW_SPARK;
  } else if (strcmp(data, "RACE") == 0) {
    mode = SHOW_RACE;
  } else if (strcmp(data, "AUTO") == 0) {
    mode = SHOW_AUTO;
  } else {
    respond_error("SHOW", "Use RAINBOW, SNAKE, SPINNER, SPARK, RACE, AUTO, or STOP");
    return false;
  }
  if (!_display->is_power_on() && mode != SHOW_OFF) {
    respond_error("SHOW", "Display power is off");
    return false;
  }
  if (!_display->set_show_mode(mode)) {
    respond_error("SHOW", "Invalid effect");
    return false;
  }
  respond_ok("SHOW", _display->get_show_mode_string());
  return true;
}

bool CommandHandler::_handle_info(const char*) {
  _send_info_string();
  return true;
}

bool CommandHandler::_handle_modes(const char*) {
  respond("MODES:TIME,COUNTER,SCOREBOARD,TIMER,OFF");
  return true;
}

bool CommandHandler::_handle_status(const char*) {
  _send_snapshot("STATUS");
  return true;
}

bool CommandHandler::_handle_sync_time(const char* data) {
  if (!data || strlen(data) == 0) {
    respond_error("SYNC_TIME", "Missing Unix timestamp");
    return false;
  }

  unsigned long timestamp;
  if (!parse_unsigned(data, UINT32_MAX, timestamp) || timestamp == 0) {
    respond_error("SYNC_TIME", "Invalid timestamp");
    return false;
  }

  if (!_display->set_time(static_cast<time_t>(timestamp))) {
    respond_error("SYNC_TIME", "Failed to set clock");
    return false;
  }
  char response[32];
  snprintf(response, sizeof(response), "%lu", static_cast<unsigned long>(timestamp));
  respond_ok("SYNC_TIME", response);
  return true;
}

bool CommandHandler::_handle_reset(const char*) {
  if (USE_NVS_PERSISTENCE && !NVSStorage::clear_all()) {
    respond_error("RESET", "Failed to clear settings");
    return false;
  }
  _display->set_mode(DEFAULT_DISPLAY_MODE);
  _display->set_brightness(DEFAULT_BRIGHTNESS);
  _display->set_color(DEFAULT_COLOR_R, DEFAULT_COLOR_G, DEFAULT_COLOR_B);
  _display->configure_counter(true, 9999);
  _display->reset_scoreboard();
  _display->set_power(true);
  _display->get_timer_manager()->stop();
  _timer_direction = TIMER_DOWN;
  _timer_seconds = 0;
  respond_ok("RESET", "Device reset to defaults");
  return true;
}

bool CommandHandler::_handle_diaglog(const char*) {
  char response[96];
  _ble->diagnostics(response, sizeof(response));
  respond(response);
  return true;
}

bool CommandHandler::_handle_ping(const char*) {
  respond("PONG");
  return true;
}

void CommandHandler::_send_info_string() {
  char response[128];
  snprintf(response, sizeof(response),
           "INFO:Device=%s|Protocol=2|Capabilities=EVENT,REVISION,TXID,OTA,SHOW,SCOREBOARD|Boot=%08lX",
           BLE_DEVICE_NAME, static_cast<unsigned long>(_ble->boot_id()));
  respond(response);
}

void CommandHandler::_send_snapshot(const char* message_type) {
  char display[128];
  char timer[48];
  char body[420];
  char response[484];
  _display->get_status_string(display, sizeof(display));
  _display->get_timer_manager()->get_status_string(timer, sizeof(timer));
  const char* display_fields = strncmp(display, "INFO:", 5) == 0
      ? display + 5 : display;
  const int body_length = snprintf(
      body, sizeof(body),
      "%s|%s|CounterDirection=%s|CounterTarget=%u|TimerSetting=%s:%lu"
      "|Clock=%s|Diagnostic=%s|OTA=%s|OTA_IP=%s|OTA_ERROR=%s|Show=%s"
      "|ScoreLeft=%u|ScoreRight=%u|ScoreColorLeft=%06lX|ScoreColorRight=%06lX",
      display_fields, timer, _display->counter_counts_up() ? "UP" : "DOWN",
      _display->counter_target(), _timer_direction == TIMER_UP ? "UP" : "DOWN",
      static_cast<unsigned long>(_timer_seconds),
      _display->is_clock_set() ? "set" : "unset",
      _display->is_led_test_active() ? "on" : "off",
      _ota_state == OTA_CONNECTING ? "CONNECTING" :
      _ota_state == OTA_READY ? "READY" :
      _ota_state == OTA_UPDATING ? "UPDATING" :
      _ota_state == OTA_ERROR ? "ERROR" : "OFF",
      _ota_ip[0] ? _ota_ip : "none",
      _ota_error[0] ? _ota_error : "none",
      _display->get_show_mode_string(), _display->score(true),
      _display->score(false),
      static_cast<unsigned long>(_display->score_color(true)),
      static_cast<unsigned long>(_display->score_color(false)));
  if (body_length < 0 || static_cast<size_t>(body_length) >= sizeof(body)) {
    Serial.println("ERROR: Snapshot body too long");
    return;
  }
  const int response_length = snprintf(response, sizeof(response), "%s:%08lX:%lu|%s", message_type,
           static_cast<unsigned long>(_ble->boot_id()),
           static_cast<unsigned long>(_ble->state_revision()), body);
  if (response_length < 0 || static_cast<size_t>(response_length) >= sizeof(response)) {
    Serial.println("ERROR: Snapshot too long");
    return;
  }
  respond(response);
}

// ============================================================================
// PHASE 2: TIMER HANDLER
// ============================================================================

bool CommandHandler::_handle_timer(const char* data) {
  TimerManager* timer = _display->get_timer_manager();
  if (!timer) {
    respond_error("TIMER", "Timer not available");
    return false;
  }

  if (strcmp(data, "STATUS") == 0) {
    char status[48];
    timer->get_status_string(status, sizeof(status));
    respond_ok("TIMER", status);
    return true;
  }
  if (strcmp(data, "PAUSE") == 0) {
    if (!timer->pause()) {
      respond_error("TIMER", "Not running");
      return false;
    }
  } else if (strcmp(data, "RESUME") == 0) {
    if (!timer->resume()) {
      respond_error("TIMER", "Not paused");
      return false;
    }
  } else if (strcmp(data, "STOP") == 0) {
    timer->update();
    const bool finished = timer->get_state() == TIMER_FINISHED;
    timer->stop();
    if (finished) _display->set_mode(MODE_TIME);
  } else if (strcmp(data, "START") == 0 || strncmp(data, "START:", 6) == 0 ||
             strncmp(data, "SET:", 4) == 0) {
    const bool set_only = strncmp(data, "SET:", 4) == 0;
    const char* args = set_only ? data + 4 : (data[5] == ':' ? data + 6 : "");
    const bool clear_countdown = set_only && strcmp(args, "DOWN:0") == 0;
    timer_direction_t direction = _timer_direction;
    uint32_t seconds = _timer_seconds;
    if (*args) {
      if (strcmp(args, "UP") == 0) {
        direction = TIMER_UP;
        seconds = 0;
      } else {
        if (strncmp(args, "UP:", 3) == 0) {
          direction = TIMER_UP;
          args += 3;
        } else if (strncmp(args, "DOWN:", 5) == 0) {
          direction = TIMER_DOWN;
          args += 5;
        } else {
          direction = TIMER_DOWN;
        }
        unsigned long value;
        if (!parse_unsigned(args, TimerManager::MAX_SECONDS, value) ||
            (direction == TIMER_DOWN && value == 0 && !clear_countdown)) {
          respond_error("TIMER", "Duration must be 1-5999 seconds");
          return false;
        }
        seconds = static_cast<uint32_t>(value);
      }
    } else if (set_only || (direction == TIMER_DOWN && seconds == 0)) {
      respond_error("TIMER", "Missing duration");
      return false;
    }
    if (!set_only && !timer->start(direction, seconds)) {
      respond_error("TIMER", "Invalid duration");
      return false;
    }
    if (set_only) timer->stop();
    _timer_direction = direction;
    _timer_seconds = seconds;
    if (!set_only) _display->set_mode(MODE_TIMER);
  } else {
    respond_error("TIMER", "Unknown action");
    return false;
  }
  char status[48];
  timer->get_status_string(status, sizeof(status));
  respond_ok("TIMER", status);
  return true;
}

// ============================================================================
// PHASE 2: OTA HANDLER
// ============================================================================

bool CommandHandler::_handle_ota(const char* data) {
  if (strcmp(data, "ENABLE") == 0) {
    if (_ota_state == OTA_UPDATING) {
      respond_error("OTA", "Already updating");
      return false;
    }
    set_ota_state(OTA_CONNECTING, nullptr, nullptr, false);
    respond_ok("OTA", "enabling");
    publish_state_event();
    return true;
  }
  if (strcmp(data, "DISABLE") == 0) {
    if (_ota_state == OTA_UPDATING) {
      respond_error("OTA", "Already updating");
      return false;
    }
    set_ota_state(OTA_OFF, nullptr, nullptr, false);
    respond_ok("OTA", "off");
    publish_state_event();
    return true;
  }
  if (strcmp(data, "STATUS") == 0) {
    const char* state =
        _ota_state == OTA_CONNECTING ? "CONNECTING" :
        _ota_state == OTA_READY ? "READY" :
        _ota_state == OTA_UPDATING ? "UPDATING" :
        _ota_state == OTA_ERROR ? "ERROR" : "OFF";
    respond_ok("OTA", state);
    return true;
  }
  respond_error("OTA", "Use ENABLE or DISABLE");
  return false;
}
