#include "ble_manager.h"
#include "ble_config.h"
#include "command_handler.h"
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <esp_attr.h>
#include <esp_system.h>
#include <cstring>
#include <mutex>

#define UART_SERVICE_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define UART_RX_CHARACTERISTIC_UUID "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define UART_TX_CHARACTERISTIC_UUID "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

static BLEManager* g_ble_manager = nullptr;

namespace {
constexpr uint32_t DIAG_MAGIC = 0xD1A60001;
// Survives software, watchdog and brownout resets; cleared on power-on.
struct Diagnostics {
  uint32_t magic;
  uint32_t last_uptime_s;
  int32_t last_reason;
  uint16_t disconnects;
  uint16_t notify_failures;
};
RTC_NOINIT_ATTR Diagnostics g_diag;
const char* g_reset_name = "OTHER";

const char* resetName(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON: return "POWERON";
    case ESP_RST_SW: return "SW";
    case ESP_RST_PANIC: return "PANIC";
    case ESP_RST_INT_WDT: return "INT_WDT";
    case ESP_RST_TASK_WDT: return "TASK_WDT";
    case ESP_RST_WDT: return "WDT";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    default: return "OTHER";
  }
}
}

class BLEManager::ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*, NimBLEConnInfo& info) override {
    BLEManager::_on_connect(info.getConnHandle());
  }

  void onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int reason) override {
    BLEManager::_on_disconnect(info.getConnHandle(), reason);
  }
};

class BLEManager::RxCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* characteristic, NimBLEConnInfo&) override {
    const std::string value = characteristic->getValue();
    BLEManager::_on_rx_written(reinterpret_cast<const uint8_t*>(value.data()),
                               value.size());
  }
};

BLEManager::BLEManager()
    : _initialized(false), _connected(false), _conn_handle(0xFFFF), _send_failed(false),
      _disconnect_pending(false), _transmitting(false), _connection_generation(0),
      _command_generation(0), _command_active(false), _server(nullptr),
      _uart_rx(nullptr), _uart_tx(nullptr), _handler(nullptr),
      _line_length(0), _line_overflow(false), _command_head(0),
      _command_tail(0), _command_count(0), _rejected_head(0), _rejected_tail(0),
      _rejected_command_count(0), _rejection_overflow(false),
      _boot_id(0), _state_revision(0) {}

void BLEManager::set_command_handler(CommandHandler* handler) {
  _handler = handler;
}

BLEManager::~BLEManager() {
  if (_initialized) {
    stop();
  }
}

bool BLEManager::begin() {
  if (_initialized) {
    return true;
  }
  if (!NimBLEDevice::init(BLE_DEVICE_NAME)) {
    return false;
  }
  _boot_id = esp_random();
  const esp_reset_reason_t reset = esp_reset_reason();
  g_reset_name = resetName(reset);
  if (reset == ESP_RST_POWERON || g_diag.magic != DIAG_MAGIC) {
    g_diag = Diagnostics{DIAG_MAGIC, 0, 0, 0, 0};
  }
  _state_revision = 0;

  _server = NimBLEDevice::createServer();
  if (!_server) {
    NimBLEDevice::deinit();
    return false;
  }

  static ServerCallbacks server_callbacks;
  static RxCallbacks rx_callbacks;
  _server->setCallbacks(&server_callbacks, false);

  NimBLEService* service = _server->createService(UART_SERVICE_UUID);
  if (!service) {
    NimBLEDevice::deinit();
    _server = nullptr;
    return false;
  }

  _uart_rx = service->createCharacteristic(
      UART_RX_CHARACTERISTIC_UUID,
      NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  _uart_tx = service->createCharacteristic(
      UART_TX_CHARACTERISTIC_UUID,
      NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  if (!_uart_rx || !_uart_tx) {
    NimBLEDevice::deinit();
    _server = nullptr;
    _uart_rx = nullptr;
    _uart_tx = nullptr;
    return false;
  }

  _uart_rx->setCallbacks(&rx_callbacks);

  NimBLEAdvertising* advertising = NimBLEDevice::getAdvertising();
  if (!advertising) {
    NimBLEDevice::deinit();
    _server = nullptr;
    _uart_rx = nullptr;
    _uart_tx = nullptr;
    return false;
  }
  advertising->enableScanResponse(true);
  if (!advertising->setName(BLE_DEVICE_NAME) ||
      !advertising->addServiceUUID(UART_SERVICE_UUID) ||
      !advertising->start()) {
    NimBLEDevice::deinit();
    _server = nullptr;
    _uart_rx = nullptr;
    _uart_tx = nullptr;
    return false;
  }

  g_ble_manager = this;
  _initialized = true;
  return true;
}

void BLEManager::update() {
  if (_disconnect_pending.exchange(false)) {
    if (_handler) _handler->client_disconnected();
    return;
  }
  if (_server) {
    _connected = _server->getConnectedCount() > 0;
  }
  if (_send_failed) return;
  if (_rejection_overflow.exchange(false)) {
    Serial.println("ERROR: BLE rejection queue overflow; disconnecting client");
    if (_server) {
      for (const auto peer : _server->getPeerDevices()) _server->disconnect(peer);
    }
    return;
  }
  char rejected[13];
  if (_handler && _dequeue_rejected_command(rejected, sizeof(rejected))) {
    _command_active = true;
    _handler->respond_busy(rejected);
    _command_active = false;
    return;
  }
  char command[192];
  if (_handler && _dequeue_command(command, sizeof(command))) {
    _command_active = true;
    _handler->process_command(command);
    _command_active = false;
  }
}

bool BLEManager::is_connected() const {
  return _connected.load() && !_send_failed.load();
}

void BLEManager::diagnostics(char* out, size_t size) const {
  snprintf(out, size,
           "DIAGLOG:Reset=%s|Disc=%u|LastReason=%ld|NotifyFail=%u|Uptime=%lu|Peers=%u",
           g_reset_name, static_cast<unsigned>(g_diag.disconnects),
           static_cast<long>(g_diag.last_reason),
           static_cast<unsigned>(g_diag.notify_failures),
           static_cast<unsigned long>(g_diag.last_uptime_s),
           static_cast<unsigned>(_server ? _server->getPeerDevices().size() : 0));
}

uint32_t BLEManager::boot_id() const {
  return _boot_id;
}

uint32_t BLEManager::state_revision() const {
  return _state_revision;
}

uint32_t BLEManager::advance_state_revision() {
  return ++_state_revision;
}

bool BLEManager::_enqueue_command(const char* command) {
  std::lock_guard<std::mutex> lock(_command_mutex);
  if (_command_count == COMMAND_QUEUE_SIZE) {
    _enqueue_rejected_command(command);
    return false;
  }
  snprintf(_commands[_command_tail], sizeof(_commands[_command_tail]), "%s", command);
  _command_tail = (_command_tail + 1) % COMMAND_QUEUE_SIZE;
  ++_command_count;
  return true;
}

void BLEManager::_enqueue_rejected_command(const char* command) {
  // Caller holds _command_mutex.
  if (_rejected_command_count == COMMAND_QUEUE_SIZE) {
    _rejection_overflow = true;
    return;
  }
  snprintf(_rejected_commands[_rejected_tail], sizeof(_rejected_commands[0]),
           "%.12s", command);
  _rejected_tail = (_rejected_tail + 1) % COMMAND_QUEUE_SIZE;
  ++_rejected_command_count;
}

bool BLEManager::_dequeue_rejected_command(char* command, size_t size) {
  std::lock_guard<std::mutex> lock(_command_mutex);
  if (_rejected_command_count == 0) return false;
  _command_generation = _connection_generation.load();
  snprintf(command, size, "%s", _rejected_commands[_rejected_head]);
  _rejected_head = (_rejected_head + 1) % COMMAND_QUEUE_SIZE;
  --_rejected_command_count;
  return true;
}

bool BLEManager::_dequeue_command(char* command, size_t size) {
  std::lock_guard<std::mutex> lock(_command_mutex);
  if (_command_count == 0 || !command || size == 0) return false;
  _command_generation = _connection_generation.load();
  snprintf(command, size, "%s", _commands[_command_head]);
  _command_head = (_command_head + 1) % COMMAND_QUEUE_SIZE;
  --_command_count;
  return true;
}

int BLEManager::send_message(const char* message) {
  if (!_initialized || !_connected || _send_failed || !_uart_tx || !message) {
    return -1;
  }

  struct Sending {
    std::atomic<bool>& active;
    explicit Sending(std::atomic<bool>& value) : active(value) { active = true; }
    ~Sending() { active = false; }
  } sending(_transmitting);
  const uint32_t generation = _command_active ? _command_generation : _connection_generation.load();
  const uint16_t handle = _conn_handle;
  const size_t length = strlen(message);
  const size_t frame_length = length + 1;
  size_t sent = 0;
  while (sent < frame_length) {
    const size_t chunk_size = frame_length - sent > 20 ? 20 : frame_length - sent;
    uint8_t chunk[20];
    for (size_t i = 0; i < chunk_size; ++i) {
      const size_t index = sent + i;
      chunk[i] = index == length ? '\n' : static_cast<uint8_t>(message[index]);
    }

    const uint32_t started = millis();
    while (true) {
      if (!_connected || _connection_generation.load() != generation) return -1;
      if (_uart_tx->notify(chunk, chunk_size, handle)) break;
      if (millis() - started >= 100) {
        Serial.println("ERROR: BLE notification timed out; disconnecting client");
        _send_failed = true;
        ++g_diag.notify_failures;
        if (_server) {
          for (const auto peer : _server->getPeerDevices()) {
            if (!_server->disconnect(peer)) {
              Serial.println("ERROR: Failed to disconnect BLE client");
            }
          }
        }
        return -1;
      }
      delay(2);
    }
    sent += chunk_size;
  }
  return static_cast<int>(sent);
}

void BLEManager::stop() {
  if (_initialized) {
    NimBLEDevice::deinit();
    _initialized = false;
    _connected = false;
    _server = nullptr;
    _uart_rx = nullptr;
    _uart_tx = nullptr;
  }
}

void BLEManager::_on_connect(uint16_t handle) {
  if (g_ble_manager) {
    g_ble_manager->_conn_handle = handle;
    // Notifications go to every connected peer, so drop stale connections.
    if (g_ble_manager->_server) {
      for (const auto peer : g_ble_manager->_server->getPeerDevices()) {
        if (peer != handle) g_ble_manager->_server->disconnect(peer);
      }
    }
    g_ble_manager->_send_failed = false;
    g_ble_manager->_line_length = 0;
    g_ble_manager->_line_overflow = false;
    {
      std::lock_guard<std::mutex> lock(g_ble_manager->_command_mutex);
      ++g_ble_manager->_connection_generation;
      g_ble_manager->_command_head = 0;
      g_ble_manager->_command_tail = 0;
      g_ble_manager->_command_count = 0;
      g_ble_manager->_rejected_head = 0;
      g_ble_manager->_rejected_tail = 0;
      g_ble_manager->_rejected_command_count = 0;
      g_ble_manager->_rejection_overflow = false;
    }
    g_ble_manager->_connected = true;
    if (BLE_DEBUG) {
      Serial.println("BLE client connected");
    }
  }
}

void BLEManager::_on_disconnect(uint16_t handle, int reason) {
  if (g_ble_manager) {
    ++g_diag.disconnects;
    g_diag.last_reason = reason;
    g_diag.last_uptime_s = millis() / 1000;
    g_ble_manager->_connected = false;
    g_ble_manager->_disconnect_pending = true;
    g_ble_manager->_line_length = 0;
    g_ble_manager->_line_overflow = false;
    {
      std::lock_guard<std::mutex> lock(g_ble_manager->_command_mutex);
      ++g_ble_manager->_connection_generation;
      Serial.printf("BLE disconnect reason=%d handle=%u boot=%08lX revision=%lu queued=%u transmitting=%u send_failed=%u\n",
                    reason, static_cast<unsigned>(handle),
                    static_cast<unsigned long>(g_ble_manager->_boot_id),
                    static_cast<unsigned long>(g_ble_manager->_state_revision.load()),
                    static_cast<unsigned>(g_ble_manager->_command_count),
                    static_cast<unsigned>(g_ble_manager->_transmitting.load()),
                    static_cast<unsigned>(g_ble_manager->_send_failed.load()));
      g_ble_manager->_command_head = 0;
      g_ble_manager->_command_tail = 0;
      g_ble_manager->_command_count = 0;
      g_ble_manager->_rejected_head = 0;
      g_ble_manager->_rejected_tail = 0;
      g_ble_manager->_rejected_command_count = 0;
      g_ble_manager->_rejection_overflow = false;
    }
    if (BLE_DEBUG) {
      Serial.println("BLE client disconnected");
    }
    if (g_ble_manager->_initialized) {
      NimBLEDevice::startAdvertising();
    }
  }
}

void BLEManager::_on_rx_written(const uint8_t* value, size_t length) {
  if (!g_ble_manager || !g_ble_manager->_handler || !value) {
    return;
  }

  for (size_t i = 0; i < length; ++i) {
    const char c = static_cast<char>(value[i]);
    if (c == '\r') {
      continue;
    }
    if (c == '\n') {
      if (g_ble_manager->_line_overflow) {
        {
          std::lock_guard<std::mutex> lock(g_ble_manager->_command_mutex);
          g_ble_manager->_line[g_ble_manager->_line_length] = '\0';
          g_ble_manager->_enqueue_rejected_command(g_ble_manager->_line);
        }
      } else if (g_ble_manager->_line_length) {
        g_ble_manager->_line[g_ble_manager->_line_length] = '\0';
        g_ble_manager->_enqueue_command(g_ble_manager->_line);
      }
      g_ble_manager->_line_length = 0;
      g_ble_manager->_line_overflow = false;
    } else if (!g_ble_manager->_line_overflow) {
      if (g_ble_manager->_line_length + 1 >=
          sizeof(g_ble_manager->_line)) {
        g_ble_manager->_line_overflow = true;
      } else {
        g_ble_manager->_line[g_ble_manager->_line_length++] = c;
      }
    }
  }
}
