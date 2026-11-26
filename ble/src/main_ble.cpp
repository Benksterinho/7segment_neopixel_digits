/**
 * BLE 7-Segment NeoPixel Display Firmware
 *
 * Low Energy Bluetooth control via iPhone Adafruit Bluefruit Connect app
 * Text-based UART protocol for color, brightness, mode, and counter control
 *
 * This is a separate implementation from the main MQTT firmware.
 * See ble/README.md for complete documentation.
 */

#include "ble_config.h"
#include "ble_commands.h"
#include "ble_manager.h"
#include "command_handler.h"
#include "display_controller.h"
#include "nvs_storage.h"
#include "timer_manager.h"
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <WiFi.h>
#include <stdlib.h>

// Global instances
static DisplayController* g_display_controller = nullptr;
static BLEManager* g_ble_manager = nullptr;
static CommandHandler* g_command_handler = nullptr;
static bool g_ota_initialized = false;
static bool g_ota_wifi_started = false;
static bool g_ota_ntp_started = false;
static uint32_t g_ota_connect_started_ms = 0;
static uint32_t g_ota_ready_started_ms = 0;
static SavedDisplayState g_saved_state;
static uint32_t g_state_changed_ms;
static bool g_state_dirty = false;

struct StateMarker {
    uint32_t display_generation;
    uint32_t timer_generation;
    uint32_t timer_seconds;
    timer_direction_t timer_direction;
    bool clock_set;
    bool diagnostic;
};

static StateMarker g_last_state_marker;

static StateMarker read_state_marker() {
    TimerManager* timer = g_display_controller->get_timer_manager();
    return {
        g_display_controller->get_state_generation(),
        timer->get_generation(),
        g_command_handler->timer_seconds(),
        g_command_handler->timer_direction(),
        g_display_controller->is_clock_set(),
        g_display_controller->is_led_test_active(),
    };
}

static bool same_state_marker(const StateMarker& a, const StateMarker& b) {
    return a.display_generation == b.display_generation &&
           a.timer_generation == b.timer_generation &&
           a.timer_seconds == b.timer_seconds &&
           a.timer_direction == b.timer_direction &&
           a.clock_set == b.clock_set && a.diagnostic == b.diagnostic;
}

static SavedDisplayState read_display_state() {
    SavedDisplayState state;
    state.mode = g_display_controller->get_persisted_mode();
    state.counter = g_display_controller->get_counter();
    state.counter_target = g_display_controller->counter_target();
    state.counter_up = g_display_controller->counter_counts_up();
    state.brightness = g_display_controller->get_brightness();
    g_display_controller->get_color(&state.r, &state.g, &state.b);
    state.timer_direction = g_command_handler->timer_direction();
    state.timer_seconds = static_cast<uint16_t>(g_command_handler->timer_seconds());
    return state;
}

static bool same_state(const SavedDisplayState& a, const SavedDisplayState& b) {
    return a.mode == b.mode && a.counter == b.counter &&
           a.counter_target == b.counter_target && a.counter_up == b.counter_up &&
           a.r == b.r && a.g == b.g && a.b == b.b &&
           a.brightness == b.brightness && a.timer_direction == b.timer_direction &&
           a.timer_seconds == b.timer_seconds;
}

static void persist_display_state() {
    if (!USE_NVS_PERSISTENCE) return;
    const uint32_t now = millis();
    const SavedDisplayState state = read_display_state();
    if (!same_state(state, g_saved_state)) {
        g_saved_state = state;
        g_state_changed_ms = now;
        g_state_dirty = true;
    }
    if (!g_state_dirty || now - g_state_changed_ms < 2000) return;
    if (!NVSStorage::save(state)) {
        Serial.println("ERROR: Failed to save display settings to NVS");
        g_state_changed_ms = now;
        return;
    }
    g_state_dirty = false;
}

// Timing
static uint32_t last_status_ms = 0;
static const uint32_t STATUS_INTERVAL_MS = 10000;  // Print status every 10 sec

// ============================================================================
// SETUP
// ============================================================================

void setup() {
    // Serial for debugging
    Serial.begin(SERIAL_BAUD);
    delay(100);

    if (BLE_DEBUG) {
        Serial.println("\n=====================================");
        Serial.println("BLE 7-Segment NeoPixel Display v1.0");
        Serial.println("Phase 2: work in progress");
        Serial.println("=====================================\n");
    }

    // Keep the shared NVS partition intact; it may contain HA settings.
    if (!NVSStorage::init()) {
        Serial.println("ERROR: NVS initialization failed; refusing to erase shared data");
        while (1) {
            delay(1000);
        }
    }
    setenv("TZ", TIMEZONE_STRING, 1);
    tzset();

    // Initialize display (LEDs)
    g_display_controller = new DisplayController();
    if (!g_display_controller || !g_display_controller->begin()) {
        Serial.println("ERROR: Failed to initialize display!");
        while (1) {
            delay(1000);  // Halt
        }
    }
    if (BLE_DEBUG) {
        Serial.println("✓ Display initialized");
    }

    g_ble_manager = new BLEManager();
    if (!g_ble_manager) {
        Serial.println("ERROR: Failed to allocate BLE manager");
        while (1) delay(1000);
    }
    g_command_handler = new CommandHandler(g_display_controller, g_ble_manager);
    if (!g_command_handler) {
        Serial.println("ERROR: Failed to allocate command handler");
        while (1) delay(1000);
    }

    SavedDisplayState state = read_display_state();
    if (USE_NVS_PERSISTENCE) {
        const StorageLoadResult result = NVSStorage::load(state);
        if (result == StorageLoadResult::ERROR) {
            Serial.println("ERROR: Failed to restore display settings; using defaults");
        } else if (result == StorageLoadResult::OK) {
            g_display_controller->set_color(state.r, state.g, state.b);
            g_display_controller->set_brightness(state.brightness);
            g_display_controller->set_mode(state.mode);
            if (!g_display_controller->restore_counter(state.counter, state.counter_up,
                                                        state.counter_target) ||
                !g_command_handler->restore_timer_settings(state.timer_direction,
                                                          state.timer_seconds)) {
                Serial.println("ERROR: Invalid restored display settings");
            }
        }
    }
    g_saved_state = read_display_state();

    // Initialize BLE after restoring state.
    g_ble_manager->set_command_handler(g_command_handler);
    if (!g_ble_manager || !g_ble_manager->begin()) {
        Serial.println("ERROR: Failed to initialize BLE!");
        while (1) {
            delay(1000);  // Halt
        }
    }
    g_last_state_marker = read_state_marker();

    if (BLE_DEBUG) {
        Serial.println("✓ BLE initialized and advertising");
        Serial.printf("  Device Name: %s\n", BLE_DEVICE_NAME);
        Serial.println("\nWaiting for connection...\n");
    }

}

// ============================================================================
// LOOP
// ============================================================================

void loop() {
    const ble_ota_state_t ota_state = g_command_handler->ota_state();

    if (ota_state == OTA_CONNECTING) {
        if (!g_ota_wifi_started) {
            if (WIFI_SSID[0] == '\0') {
                g_command_handler->set_ota_state(
                    OTA_ERROR, nullptr, "NO_CREDENTIALS");
            } else {
                WiFi.mode(WIFI_STA);
                WiFi.setAutoReconnect(false);
                WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
                g_ota_wifi_started = true;
                g_ota_connect_started_ms = millis();
                Serial.println("WiFi connecting for OTA");
            }
        } else if (WiFi.status() == WL_CONNECTED) {
            if (!g_ota_initialized) {
                ArduinoOTA.setHostname(BLE_DEVICE_NAME);
#ifdef OTA_PASSWORD
                if (OTA_PASSWORD[0] != '\0') {
                    ArduinoOTA.setPassword(OTA_PASSWORD);
                }
#endif
                ArduinoOTA.onStart([]() {
                    const IPAddress ip = WiFi.localIP();
                    char ip_text[16];
                    snprintf(ip_text, sizeof(ip_text), "%u.%u.%u.%u",
                             static_cast<unsigned>(ip[0]),
                             static_cast<unsigned>(ip[1]),
                             static_cast<unsigned>(ip[2]),
                             static_cast<unsigned>(ip[3]));
                    g_command_handler->set_ota_state(
                        OTA_UPDATING, ip_text, nullptr);
                    Serial.println("OTA update started");
                });
                ArduinoOTA.onEnd([]() {
                    Serial.println("OTA update complete; rebooting");
                });
                ArduinoOTA.onError([](ota_error_t error) {
                    Serial.printf("OTA error: %u\n", error);
                    g_command_handler->set_ota_state(
                        OTA_ERROR, nullptr, "OTA_UPLOAD_FAILED");
                });
                ArduinoOTA.begin();
                g_ota_initialized = true;
                if (USE_NTP_SYNC && !g_ota_ntp_started) {
                    configTzTime(TIMEZONE_STRING, NTP_SERVER);
                    g_ota_ntp_started = true;
                }
            }
            if (g_ota_initialized &&
                g_command_handler->ota_state() == OTA_CONNECTING) {
                const IPAddress ip = WiFi.localIP();
                char ip_text[16];
                snprintf(ip_text, sizeof(ip_text), "%u.%u.%u.%u",
                         static_cast<unsigned>(ip[0]),
                         static_cast<unsigned>(ip[1]),
                         static_cast<unsigned>(ip[2]),
                         static_cast<unsigned>(ip[3]));
                g_command_handler->set_ota_state(
                    OTA_READY, ip_text, nullptr);
                g_ota_ready_started_ms = millis();
                Serial.print("OTA ready at ");
                Serial.println(ip_text);
            }
        } else if (g_ota_connect_started_ms != 0 &&
                   millis() - g_ota_connect_started_ms >= 30000) {
            g_command_handler->set_ota_state(
                OTA_ERROR, nullptr, "ASSOCIATION_FAILED");
        }
    } else if (ota_state == OTA_READY) {
        if (WiFi.status() != WL_CONNECTED) {
            g_command_handler->set_ota_state(
                OTA_ERROR, nullptr, "WIFI_DISCONNECTED");
        } else {
            ArduinoOTA.handle();
            if (g_ota_ready_started_ms != 0 &&
                millis() - g_ota_ready_started_ms >= 600000) {
                g_command_handler->set_ota_state(
                    OTA_OFF, nullptr, nullptr);
            }
        }
    } else if (ota_state == OTA_UPDATING) {
        if (WiFi.status() == WL_CONNECTED) {
            ArduinoOTA.handle();
        }
    }

    const ble_ota_state_t current_ota_state = g_command_handler->ota_state();
    if (current_ota_state == OTA_UPDATING && g_display_controller &&
        g_display_controller->get_show_mode() != SHOW_OFF) {
        g_display_controller->set_show_mode(SHOW_OFF);
    }
    if (current_ota_state == OTA_OFF ||
        current_ota_state == OTA_ERROR) {
        if (g_ota_initialized) {
            ArduinoOTA.end();
            g_ota_initialized = false;
        }
        if (g_ota_wifi_started || WiFi.status() == WL_CONNECTED) {
            WiFi.setAutoReconnect(false);
            WiFi.disconnect(true);
            WiFi.mode(WIFI_OFF);
            g_ota_wifi_started = false;
            g_ota_connect_started_ms = 0;
            g_ota_ready_started_ms = 0;
        }
    }
    // Update BLE (handle connections)
    if (g_ble_manager) {
        g_ble_manager->update();
    }

    // Update display (render current mode)
    if (g_display_controller) {
        g_display_controller->update();
        const StateMarker marker = read_state_marker();
        if (!same_state_marker(marker, g_last_state_marker)) {
            g_command_handler->publish_state_event();
            g_last_state_marker = marker;
        }
        persist_display_state();
    }

    // Periodic status logging
    uint32_t now = millis();
    if (BLE_DEBUG && (now - last_status_ms) >= STATUS_INTERVAL_MS) {
        last_status_ms = now;

        if (g_ble_manager && g_ble_manager->is_connected()) {
            Serial.printf("[%06lu] Connected\n", millis() / 1000);
        } else {
            Serial.printf("[%06lu] Advertising (waiting for connection)\n", millis() / 1000);
        }
    }

    // Small delay to prevent watchdog timeout
    delay(1);
}
