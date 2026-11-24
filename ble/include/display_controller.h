/**
 * Display Controller for BLE Variant
 *
 * Manages display state and rendering.
 * Reuses Modular7Segment library for LED control.
 * Independent from main firmware's display_mode_controller.cpp
 */

#ifndef BLE_DISPLAY_CONTROLLER_H
#define BLE_DISPLAY_CONTROLLER_H

#include "ble_commands.h"
#include <Adafruit_NeoPixel.h>
#include <atomic>
#include <stdint.h>
#include <time.h>

// Forward declarations
class Modular7Segment;
class TimerManager;

class DisplayController {
public:
    /**
     * Constructor
     */
    DisplayController();

    /**
     * Destructor
     */
    ~DisplayController();

    /**
     * Initialize display controller with NeoPixel configuration
     * Returns: true = success, false = failed
     */
    bool begin();

    /**
     * Update display (call in loop)
     * Handles mode-specific rendering and time updates
     */
    void update();

    /**
     * Set display color (RGB)
     */
    void set_color(uint8_t r, uint8_t g, uint8_t b);

    /**
     * Get current color
     */
    void get_color(uint8_t* r, uint8_t* g, uint8_t* b) const;

    /**
     * Set display brightness (0-255)
     */
    void set_brightness(uint8_t brightness);

    /**
     * Get current brightness
     */
    uint8_t get_brightness() const;

    /**
     * Set display mode
     */
    void set_mode(ble_display_mode_t mode);

    /**
     * Get current mode
     */
    ble_display_mode_t get_mode() const;

    /**
     * Increment counter by specified amount
     */
    void increment_counter(int16_t delta);

    /**
     * Set counter to absolute value
     */
    void set_counter(uint16_t value);

    /**
     * Get counter value
     */
    uint16_t get_counter() const;

    bool configure_counter(bool count_up, uint16_t endpoint);
    bool step_counter();
    bool counter_counts_up() const;
    uint16_t counter_target() const;
    bool restore_counter(uint16_t value, bool count_up, uint16_t target);

    /**
     * Set current time (from NTP or app)
     */
    bool set_time(time_t unix_timestamp);

    /**
     * Power on/off
     */
    void set_power(bool on);

    /**
     * Get power state
     */
    bool is_power_on() const;
    bool is_clock_set() const;
    bool is_led_test_active() const;
    uint32_t get_state_generation() const;

    bool start_led_test();
    void stop_led_test();

    /**
     * Get human-readable mode string
     */
    const char* get_mode_string() const;

    /**
     * Get display info for status query
     * Buffer must be at least 128 bytes
     */
    void get_status_string(char* buffer, size_t size) const;

    /**
     * Get timer manager reference (for timer mode)
     */
    TimerManager* get_timer_manager() const;

private:
    // NeoPixel strip
    Adafruit_NeoPixel* _strip;
    Modular7Segment* _segments;

    // Display state
    uint8_t _color_r, _color_g, _color_b;
    uint8_t _brightness;
    ble_display_mode_t _mode;
    uint16_t _counter;
    uint16_t _counter_target;
    bool _counter_up;
    bool _power_on;
    time_t _current_time;
    uint32_t _last_update_ms;
    TimerManager* _timer;
    std::atomic<bool> _led_test_active;
    std::atomic<uint32_t> _led_test_started_ms;
    char _last_text[7];
    uint32_t _last_color;
    uint32_t _last_show_ms;
    uint8_t _last_brightness;
    bool _last_frame_valid;
    bool _last_frame_off;
    uint32_t _state_generation;

    // Rendering helpers
    void _render_text(const char* text, uint32_t color, uint8_t brightness);
    void _render_time();
    void _render_counter();
    void _render_timer();     // Phase 2
    void _render_off();

    // Update time display (every second)
    void _update_time_display();
};

#endif // BLE_DISPLAY_CONTROLLER_H
