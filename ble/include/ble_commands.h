/**
 * BLE UART Command Protocol Definitions
 *
 * Text-based commands over BLE UART characteristic.
 * All commands are newline-terminated and case-insensitive.
 */

#ifndef BLE_COMMANDS_H
#define BLE_COMMANDS_H

#include <stdint.h>
#include <string.h>
#include <cstdio>

// ============================================================================
// RESPONSE CODES
// ============================================================================

#define BLE_RESPONSE_OK "OK"
#define BLE_RESPONSE_ERROR "ERROR"

// ============================================================================
// COMMAND DEFINITIONS
// ============================================================================

// Control commands
#define CMD_COLOR "COLOR"           // Set RGB color: COLOR:R,G,B
#define CMD_BRIGHTNESS "BRIGHT"     // Set brightness: BRIGHT:0-255
#define CMD_MODE "MODE"             // Set display mode: MODE:TIME|COUNTER|OFF|TIMER
#define CMD_COUNTER "COUNTER"       // Increment counter: COUNTER:+1 or COUNTER:42
#define CMD_POWER "POWER"           // Turn on/off: POWER:ON or POWER:OFF (alias for MODE:OFF)

// Timer commands (Phase 2)
#define CMD_TIMER "TIMER"           // Timer control: TIMER:START:300|PAUSE|RESUME|STOP|SET:600

// Query/Info commands
#define CMD_INFO "INFO"             // Get device info: INFO
#define CMD_MODES "MODES"           // List available modes: MODES
#define CMD_STATUS "STATUS"         // Get current state: STATUS

// System commands
#define CMD_SYNC_TIME "SYNC_TIME"   // Sync time: SYNC_TIME (needs WiFi if NTP enabled)
#define CMD_RESET "RESET"           // Factory reset: RESET (resets after 1 sec)
#define CMD_PING "PING"             // Echo test: PING (responds with PONG)

// OTA commands (Phase 2)
#define CMD_OTA "OTA"               // OTA control: OTA:STATUS|BEGIN|DATA:<base64>|END

// ============================================================================
// DISPLAY MODES
// ============================================================================

typedef enum {
    MODE_TIME = 0,       // Show current time (HH:MM)
    MODE_COUNTER = 1,    // Show counter (0000-9999)
    MODE_OFF = 2,        // Turn off display
    MODE_TIMER = 3,      // Timer/countdown (Phase 2)
    MODE_TEMP = 4,       // Temperature (if sensor available, Phase 2+)
    MODE_CO2 = 5,        // CO2 (if sensor available, Phase 2+)
    MODE_MAX
} ble_display_mode_t;

// ============================================================================
// RESPONSE FORMAT HELPERS
// ============================================================================

/**
 * Format: "OK:<COMMAND>:<DATA>"
 * Example: "OK:COLOR:255,0,128"
 */
#define BLE_RESPONSE_FORMAT_OK(cmd, data) "OK:" cmd ":" data

/**
 * Format: "ERROR:<COMMAND>:<REASON>"
 * Example: "ERROR:COLOR:invalid RGB values"
 */
#define BLE_RESPONSE_FORMAT_ERROR(cmd, reason) "ERROR:" cmd ":" reason

/**
 * Format: "INFO:version|feature1|feature2|..."
 * Example: "INFO:BLE_7SEG v1.0|Battery:85%|RSSI:-45dBm"
 */
#define BLE_RESPONSE_FORMAT_INFO "INFO:BLE_7SEG v1.0|Uptime:%lus|Mode:%s|Color:%d,%d,%d|Brightness:%d"

// ============================================================================
// COMMAND PARSER STRUCTURE
// ============================================================================

typedef struct {
    char command[32];           // Command name (e.g., "COLOR", "BRIGHT")
    char data[128];             // Command data (e.g., "255,0,128")
    char full_line[192];        // Full command line for logging
} ble_command_t;

// ============================================================================
// HELPER FUNCTIONS (Inline implementations)
// ============================================================================

/**
 * Parse incoming BLE UART line into command structure
 * Returns: 0 = success, -1 = parse error
 */
static inline int ble_parse_command(const char* line, ble_command_t* cmd) {
    if (!line || !cmd) return -1;

    // Store full line for debugging
    strncpy(cmd->full_line, line, sizeof(cmd->full_line) - 1);
    cmd->full_line[sizeof(cmd->full_line) - 1] = '\0';

    // Find colon separator
    const char* colon_pos = strchr(line, ':');

    if (colon_pos == NULL) {
        // No colon: command with no data (e.g., "INFO", "PING")
        strncpy(cmd->command, line, sizeof(cmd->command) - 1);
        cmd->command[sizeof(cmd->command) - 1] = '\0';
        cmd->data[0] = '\0';
    } else {
        // Extract command before colon
        int cmd_len = colon_pos - line;
        if (cmd_len >= (int)sizeof(cmd->command)) return -1;
        strncpy(cmd->command, line, cmd_len);
        cmd->command[cmd_len] = '\0';

        // Extract data after colon
        strncpy(cmd->data, colon_pos + 1, sizeof(cmd->data) - 1);
        cmd->data[sizeof(cmd->data) - 1] = '\0';
    }

    // Convert command to uppercase for case-insensitive matching
    for (char* p = cmd->command; *p; p++) {
        if (*p >= 'a' && *p <= 'z') *p = *p - 'a' + 'A';
    }

    return 0;
}

/**
 * Parse RGB color string "R,G,B" into individual values
 * Returns: 0 = success, -1 = parse error
 */
static inline int ble_parse_rgb(const char* data, uint8_t* r, uint8_t* g, uint8_t* b) {
    if (!data || !r || !g || !b) return -1;

    int r_int = 0, g_int = 0, b_int = 0;
    if (sscanf(data, "%d,%d,%d", &r_int, &g_int, &b_int) != 3) {
        return -1;
    }

    if (r_int < 0 || r_int > 255 || g_int < 0 || g_int > 255 || b_int < 0 || b_int > 255) {
        return -1;
    }

    *r = (uint8_t)r_int;
    *g = (uint8_t)g_int;
    *b = (uint8_t)b_int;

    return 0;
}

#endif // BLE_COMMANDS_H
