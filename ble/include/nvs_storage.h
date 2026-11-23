#ifndef NVS_STORAGE_H
#define NVS_STORAGE_H

#include "ble_commands.h"
#include "timer_manager.h"
#include <stdint.h>

struct SavedDisplayState {
    ble_display_mode_t mode;
    uint16_t counter;
    uint16_t counter_target;
    bool counter_up;
    uint8_t r, g, b, brightness;
    timer_direction_t timer_direction;
    uint16_t timer_seconds;
};

enum class StorageLoadResult { OK, NOT_FOUND, ERROR };

class NVSStorage {
public:
    static bool init();
    static bool save(const SavedDisplayState& state);
    // Missing legacy keys retain the defaults supplied in state.
    static StorageLoadResult load(SavedDisplayState& state);
    static bool clear_all();
};

#endif
