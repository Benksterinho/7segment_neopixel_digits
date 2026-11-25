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
    void diagnostics(char* out, size_t size) const;
    uint32_t state_revision() const;
    uint32_t advance_state_revision();

    /**
     * Send a newline-terminated message to the connected client.
     * Returns: number of bytes written including newline, -1 = error.
     */
    int send_message(const char* message);

    /**
     * Stop advertising and disconnect
     */
    void stop();

private:
    bool _initialized;
    std::atomic<bool> _connected;
    std::atomic<uint16_t> _conn_handle;
    std::atomic<bool> _send_failed;
    std::atomic<bool> _disconnect_pending;
    std::atomic<bool> _transmitting;
    std::atomic<uint32_t> _connection_generation;
    uint32_t _command_generation;
    bool _command_active;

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
    char _rejected_commands[COMMAND_QUEUE_SIZE][13];
    size_t _rejected_head;
    size_t _rejected_tail;
    size_t _rejected_command_count;
    std::atomic<bool> _rejection_overflow;
    std::mutex _command_mutex;
    uint32_t _boot_id;
    std::atomic<uint32_t> _state_revision;

    static void _on_connect(uint16_t handle);
    static void _on_disconnect(uint16_t handle, int reason);
    static void _on_rx_written(const uint8_t* value, size_t length);
    bool _enqueue_command(const char* command);
    bool _dequeue_command(char* command, size_t size);
    void _enqueue_rejected_command(const char* command);
    bool _dequeue_rejected_command(char* command, size_t size);
};

#endif // BLE_MANAGER_H
