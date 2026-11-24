/**
 * BLE Configuration Template
 *
 * Copy this file to ble_config.h and edit with your settings.
 * Local ble_config.h is git-ignored (like net_config.h).
 */

#ifndef BLE_CONFIG_H
#define BLE_CONFIG_H

// Shared display hardware in include/display_hardware.h:
// DD:D.D = 4 digits x 7 segments x 4 LEDs + 2 colon LEDs + 1 decimal LED
//        = 115 LEDs. D, colon, and decimal-point order is DIN-to-DOUT.
// The data-pin fallback is GPIO 27; C3 PlatformIO environments override it
// with GPIO 4. Edit the shared header to change geometry or pixel counts.

// ============================================================================
// BLUETOOTH LE CONFIGURATION
// ============================================================================

// BLE device name (max 29 characters for advertisement)
// This is what appears in iPhone Bluetooth settings and Adafruit app
#define BLE_DEVICE_NAME "BLE_7SEG_C3"

// ============================================================================
// DISPLAY DEFAULTS
// ============================================================================

// Initial display brightness (0-255; 179 is approximately 70%)
#define DEFAULT_BRIGHTNESS 179

// Initial display color: RGB(r, g, b) where 0-255 each
#define DEFAULT_COLOR_R 255
#define DEFAULT_COLOR_G 0
#define DEFAULT_COLOR_B 255

// Initial display mode
// Options: MODE_TIME, MODE_COUNTER, MODE_TIMER, MODE_OFF
#define DEFAULT_DISPLAY_MODE MODE_TIME

// ============================================================================
// TIME SYNCHRONIZATION
// ============================================================================

// Use NTP to sync time (requires WiFi)
// 0 = disabled (use app-provided time only)
// 1 = enabled (requires SSID/password below)
#define USE_NTP_SYNC 0

// WiFi credentials are required for OTA, even when NTP is disabled.
#define WIFI_SSID ""
#define WIFI_PASSWORD ""
// Optional OTA upload password. Leave empty to disable OTA authentication.
#define OTA_PASSWORD ""

// NTP Server
#define NTP_SERVER "pool.ntp.org"

// Timezone string (POSIX format)
// Examples:
//   "UTC0" = UTC
//   "CET-1CEST,M3.5.0,M10.5.0" = Central European Time
//   "EST5EDT,M3.2.0,M11.1.0" = Eastern Time (USA)
#define TIMEZONE_STRING "UTC0"

// ============================================================================
// OPTIONAL FEATURES
// ============================================================================

// Enable NVS Flash persistence (settings survive reboot) (Phase 2)
// 0 = disabled (session-only, Phase 1)
// 1 = enabled (persist display, counter configuration, and timer settings)
#define USE_NVS_PERSISTENCE 1

// ============================================================================
// DEBUGGING
// ============================================================================

// Enable serial debug output
// 0 = disabled (quieter, faster)
// 1 = enabled (verbose, useful for troubleshooting)
#define BLE_DEBUG 1

// Serial baud rate for debug output
#define SERIAL_BAUD 115200

#endif // BLE_CONFIG_H
