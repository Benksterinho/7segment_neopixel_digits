#ifndef BLE_COMMANDS_H
#define BLE_COMMANDS_H

typedef enum {
    MODE_TIME = 0,
    MODE_COUNTER = 1,
    MODE_OFF = 2,
    MODE_TIMER = 3,
    MODE_TEMP = 4,
    MODE_CO2 = 5,
    MODE_MAX
} ble_display_mode_t;

#endif
