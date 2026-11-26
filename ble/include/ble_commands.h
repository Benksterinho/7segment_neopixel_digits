#ifndef BLE_COMMANDS_H
#define BLE_COMMANDS_H

typedef enum {
    MODE_TIME = 0,
    MODE_COUNTER = 1,
    MODE_OFF = 2,
    MODE_TIMER = 3,
    MODE_TEMP = 4,
    MODE_CO2 = 5,
    MODE_SCOREBOARD = 6,
    MODE_MAX
} ble_display_mode_t;

typedef enum {
    SHOW_OFF = 0,
    SHOW_RAINBOW,
    SHOW_SNAKE,
    SHOW_SPINNER,
    SHOW_SPARK,
    SHOW_RACE,
    SHOW_AUTO
} ble_show_mode_t;

#endif
