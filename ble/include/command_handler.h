/**
 * BLE Command Handler
 *
 * Parses incoming BLE UART commands and executes corresponding actions.
 * Updates display through DisplayController.
 */

#ifndef COMMAND_HANDLER_H
#define COMMAND_HANDLER_H

#include "ble_commands.h"
#include "timer_manager.h"
#include <stdint.h>

// Forward declaration
class DisplayController;
class BLEManager;

typedef enum {
    OTA_OFF = 0,
    OTA_CONNECTING = 1,
    OTA_READY = 2,
    OTA_UPDATING = 3,
    OTA_ERROR = 4
} ble_ota_state_t;

class CommandHandler {
public:
    /**
     * Initialize command handler with references to controllers
     */
    CommandHandler(DisplayController* display, BLEManager* ble);

    /**
     * Process incoming BLE command line
     * Returns: true = command handled, false = unknown/error
     */
    bool process_command(const char* line);
    void respond_busy(const char* line);
    void client_disconnected();
    void publish_state_event();
    timer_direction_t timer_direction() const;
    uint32_t timer_seconds() const;
    bool restore_timer_settings(timer_direction_t direction, uint32_t seconds);
    ble_ota_state_t ota_state() const;
    const char* ota_ip() const;
    const char* ota_error() const;
    void set_ota_state(ble_ota_state_t state, const char* ip = nullptr,
                       const char* error = nullptr, bool publish = true);

    /**
     * Send message back to app via BLE
     */
    void respond(const char* response);

    /**
     * Send OK response with format: OK:COMMAND:DATA
     */
    void respond_ok(const char* command, const char* data);

    /**
     * Send ERROR response with format: ERROR:COMMAND:REASON
     */
    void respond_error(const char* command, const char* reason);

private:
    DisplayController* _display;
    BLEManager* _ble;
    timer_direction_t _timer_direction;
    uint32_t _timer_seconds;
    uint32_t _transaction_id;
    ble_ota_state_t _ota_state;
    char _ota_ip[16];
    char _ota_error[24];
    bool _process_command(const char* line);

    // Command handlers
    bool _handle_color(const char* data);
    bool _handle_brightness(const char* data);
    bool _handle_mode(const char* data);
    bool _handle_counter(const char* data);
    bool _handle_score(const char* data);
    bool _handle_power(const char* data);
    bool _handle_show(const char* data);
    bool _handle_info(const char* data);
    bool _handle_modes(const char* data);
    bool _handle_status(const char* data);
    bool _handle_sync_time(const char* data);
    bool _handle_reset(const char* data);
    bool _handle_ping(const char* data);
    bool _handle_diaglog(const char* data);
    bool _handle_timer(const char* data);      // Phase 2
    bool _handle_diagnostic(const char* data);
    bool _handle_ota(const char* data);        // Phase 2

    // Helper to send device info
    void _send_info_string();
    void _send_snapshot(const char* message_type);
};

#endif // COMMAND_HANDLER_H
