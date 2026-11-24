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
#include <atomic>
#include <mutex>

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
    uint32_t boot_id() const;
    uint32_t state_revision() const;
    uint32_t advance_state_revision();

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
    std::atomic<bool> _connected;

    class ServerCallbacks;
    class RxCallbacks;

    NimBLEServer* _server;
    NimBLECharacteristic* _uart_rx;
    NimBLECharacteristic* _uart_tx;
    CommandHandler* _handler;
    char _line[192];
    size_t _line_length;
    bool _line_overflow;
    static constexpr size_t COMMAND_QUEUE_SIZE = 8;
    char _commands[COMMAND_QUEUE_SIZE][192];
    size_t _command_head;
    size_t _command_tail;
    size_t _command_count;
    uint32_t _rejected_command_count;
    std::mutex _command_mutex;
    uint32_t _boot_id;
    uint32_t _state_revision;

    static void _on_connect();
    static void _on_disconnect();
    static void _on_rx_written(const uint8_t* value, size_t length);
    bool _enqueue_command(const char* command);
    bool _dequeue_command(char* command, size_t size);
    bool _dequeue_rejected_command();
};

#endif // BLE_MANAGER_H
