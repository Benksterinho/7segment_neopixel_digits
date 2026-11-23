/**
 * BLE Peripheral Manager
 *
 * Handles BLE service initialization, advertising, and characteristic callbacks.
 * Uses NimBLE-Arduino and the Nordic UART service.
 */

#ifndef BLE_MANAGER_H
#define BLE_MANAGER_H

#include <stdint.h>
#include <stddef.h>

// Forward declarations
class DisplayController;
class CommandHandler;
class NimBLECharacteristic;
class NimBLEServer;

class BLEManager {
public:
    /**
     * Constructor
     */
    BLEManager();

    /**
     * Destructor
     */
    ~BLEManager();

    /**
     * Initialize BLE peripheral
     * Returns: true = success, false = failed to init BLE
     */
    bool begin();
    void set_command_handler(CommandHandler* handler);

    /**
     * Process BLE events (call in loop)
     */
    void update();

    /**
     * Check if device is currently connected
     */
    bool is_connected() const;

    /**
     * Send message to connected client
     * Returns: number of bytes written, -1 = error
     */
    int send_message(const char* message);

    /**
     * Get RSSI (signal strength) in dBm
     * Returns: RSSI value or 0 if not connected
     */
    int8_t get_rssi() const;

    /**
     * Stop advertising and disconnect
     */
    void stop();

    /**
     * Restart advertising (after disconnect/timeout)
     */
    void restart_advertising();

private:
    bool _initialized;
    bool _connected;

    class ServerCallbacks;
    class RxCallbacks;

    NimBLEServer* _server;
    NimBLECharacteristic* _uart_rx;
    NimBLECharacteristic* _uart_tx;
    CommandHandler* _handler;
    char _line[192];
    size_t _line_length;
    bool _line_overflow;

    static void _on_connect();
    static void _on_disconnect();
    static void _on_rx_written(const uint8_t* value, size_t length);
};

#endif // BLE_MANAGER_H
