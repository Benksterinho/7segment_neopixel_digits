#include "ble_manager.h"
#include "ble_config.h"
#include "command_handler.h"
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <cstring>

#define UART_SERVICE_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define UART_RX_CHARACTERISTIC_UUID "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define UART_TX_CHARACTERISTIC_UUID "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

static BLEManager* g_ble_manager = nullptr;

class BLEManager::ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*, NimBLEConnInfo&) override {
    BLEManager::_on_connect();
  }

  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) override {
    BLEManager::_on_disconnect();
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
    : _initialized(false), _connected(false), _server(nullptr),
      _uart_rx(nullptr), _uart_tx(nullptr), _handler(nullptr),
      _line_length(0), _line_overflow(false) {}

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
  if (_server) {
    _connected = _server->getConnectedCount() > 0;
  }
}

bool BLEManager::is_connected() const {
  return _connected;
}

int BLEManager::send_message(const char* message) {
  if (!_initialized || !_connected || !_uart_tx || !message) {
    return -1;
  }

  const size_t length = strlen(message);
  size_t sent = 0;
  while (sent < length) {
    const size_t chunk_size = length - sent > 20 ? 20 : length - sent;
    const auto* chunk =
        reinterpret_cast<const uint8_t*>(message + sent);
    if (!_uart_tx->notify(chunk, chunk_size)) {
      return -1;
    }
    sent += chunk_size;
  }
  return static_cast<int>(sent);
}

int8_t BLEManager::get_rssi() const {
  return _connected ? -50 : 0;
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

void BLEManager::restart_advertising() {
  if (_initialized && !_connected) {
    NimBLEDevice::startAdvertising();
  }
}

void BLEManager::_on_connect() {
  if (g_ble_manager) {
    g_ble_manager->_connected = true;
    if (BLE_DEBUG) {
      Serial.println("BLE client connected");
    }
  }
}

void BLEManager::_on_disconnect() {
  if (g_ble_manager) {
    g_ble_manager->_connected = false;
    g_ble_manager->_line_length = 0;
    g_ble_manager->_line_overflow = false;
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
        g_ble_manager->_handler->respond_error("COMMAND", "Line too long");
      } else if (g_ble_manager->_line_length) {
        g_ble_manager->_line[g_ble_manager->_line_length] = '\0';
        g_ble_manager->_handler->process_command(g_ble_manager->_line);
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
