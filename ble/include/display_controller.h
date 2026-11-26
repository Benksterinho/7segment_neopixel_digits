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
    ble_display_mode_t get_persisted_mode() const;
    bool set_show_mode(ble_show_mode_t mode);
    ble_show_mode_t get_show_mode() const;
    const char* get_show_mode_string() const;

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
    uint8_t score(bool left) const;
    uint32_t score_color(bool left) const;
    void set_scores(uint8_t left, uint8_t right);
    bool step_score(bool left, bool increment);
    void set_score_color(bool left, uint32_t color);
    void reset_scoreboard();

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
    ble_display_mode_t _persisted_mode;
    uint16_t _counter;
    uint16_t _counter_target;
    bool _counter_up;
    uint8_t _score_left, _score_right;
    uint32_t _score_color_left, _score_color_right;
    bool _power_on;
    uint32_t _last_update_ms;
    TimerManager* _timer;
    ble_show_mode_t _show_mode;
    uint32_t _show_started_ms;
    uint32_t _show_next_frame_ms;
    uint32_t _show_prng;
    uint16_t _show_hue;
    uint8_t _show_position;
    uint8_t _show_auto_index;
    uint8_t _show_winner;
    uint8_t _show_winner_flash;
    uint8_t _show_sparks_position[3];
    uint8_t _show_sparks_life[3];
    uint8_t _show_race_progress[4];
    uint32_t _show_race_next_ms[4];
    uint32_t _show_winner_started_ms;
    bool _show_frame_changed;
    std::atomic<bool> _led_test_active;
    std::atomic<uint32_t> _led_test_started_ms;
    char _last_text[7];
    uint32_t _last_color;
    uint32_t _last_show_ms;
    uint8_t _last_brightness;
    bool _last_frame_valid;
    bool _last_frame_off;
    bool _last_frame_scoreboard;
    uint32_t _state_generation;

    // Rendering helpers
    void _render_text(const char* text, uint32_t color, uint8_t brightness);
    void _render_time();
    void _render_counter();
    void _render_scoreboard();
    void _render_timer();     // Phase 2
    void _render_off();
    void _update_show(uint32_t now);
    bool _update_race(uint32_t now);
    void _render_show(uint32_t now);
    void _render_show_rainbow();
    void _render_show_snake();
    void _render_show_spinner();
    void _render_show_spark();
    void _render_show_race(uint32_t now);
    void _reset_show_effect(uint32_t now);
    uint32_t _next_show_random();
    void _clear_show_frame();
    void _set_show_segment(uint8_t digit, uint8_t segment, uint32_t color);
    void _set_show_path_cell(uint8_t position, uint32_t color);
    uint32_t _show_wheel_color(uint16_t hue) const;
    static uint32_t _scale_color(uint32_t color, uint8_t scale);

};

#endif // BLE_DISPLAY_CONTROLLER_H
