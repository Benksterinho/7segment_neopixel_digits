#include "nvs_storage.h"
#include <nvs.h>
#include <nvs_flash.h>

namespace {
const char* const NAMESPACE = "ble_display";
const char* const STATE_KEY = "state_v1";
const size_t STATE_SIZE = 13;

bool valid(const SavedDisplayState& state) {
    return (state.mode == MODE_TIME || state.mode == MODE_COUNTER ||
            state.mode == MODE_OFF || state.mode == MODE_TIMER) &&
           state.counter <= 9999 && state.counter_target <= 9999 &&
           (state.counter_up ? state.counter_target != 0 : state.counter_target == 0) &&
           (state.timer_direction == TIMER_UP || state.timer_direction == TIMER_DOWN) &&
           state.timer_seconds <= TimerManager::MAX_SECONDS;
}

bool get_u8(nvs_handle_t handle, const char* key, uint8_t& value) {
    const esp_err_t err = nvs_get_u8(handle, key, &value);
    return err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND;
}

bool get_u16(nvs_handle_t handle, const char* key, uint16_t& value) {
    const esp_err_t err = nvs_get_u16(handle, key, &value);
    return err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND;
}
}

bool NVSStorage::init() { return nvs_flash_init() == ESP_OK; }

bool NVSStorage::save(const SavedDisplayState& state) {
    if (!valid(state)) return false;
    const uint8_t bytes[STATE_SIZE] = {
        1, static_cast<uint8_t>(state.mode),
        static_cast<uint8_t>(state.counter >> 8), static_cast<uint8_t>(state.counter),
        static_cast<uint8_t>(state.counter_target >> 8), static_cast<uint8_t>(state.counter_target),
        static_cast<uint8_t>((state.counter_up ? 1 : 0) |
                             (state.timer_direction == TIMER_UP ? 2 : 0)),
        state.r, state.g, state.b, state.brightness,
        static_cast<uint8_t>(state.timer_seconds >> 8), static_cast<uint8_t>(state.timer_seconds)
    };
    nvs_handle_t handle;
    if (nvs_open(NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t err = nvs_set_blob(handle, STATE_KEY, bytes, sizeof(bytes));
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err == ESP_OK;
}

StorageLoadResult NVSStorage::load(SavedDisplayState& state) {
    nvs_handle_t handle;
    const esp_err_t open_err = nvs_open(NAMESPACE, NVS_READONLY, &handle);
    if (open_err == ESP_ERR_NVS_NOT_FOUND) return StorageLoadResult::NOT_FOUND;
    if (open_err != ESP_OK) return StorageLoadResult::ERROR;

    uint8_t bytes[STATE_SIZE];
    size_t size = sizeof(bytes);
    const esp_err_t err = nvs_get_blob(handle, STATE_KEY, bytes, &size);
    SavedDisplayState loaded = state;
    if (err == ESP_OK) {
        if (size != sizeof(bytes) || bytes[0] != 1 || (bytes[6] & ~3U) != 0) {
            nvs_close(handle);
            return StorageLoadResult::ERROR;
        }
        loaded.mode = static_cast<ble_display_mode_t>(bytes[1]);
        loaded.counter = static_cast<uint16_t>((bytes[2] << 8) | bytes[3]);
        loaded.counter_target = static_cast<uint16_t>((bytes[4] << 8) | bytes[5]);
        loaded.counter_up = (bytes[6] & 1) != 0;
        loaded.timer_direction = (bytes[6] & 2) ? TIMER_UP : TIMER_DOWN;
        loaded.r = bytes[7];
        loaded.g = bytes[8];
        loaded.b = bytes[9];
        loaded.brightness = bytes[10];
        loaded.timer_seconds = static_cast<uint16_t>((bytes[11] << 8) | bytes[12]);
    } else if (err == ESP_ERR_NVS_NOT_FOUND) {
        uint8_t mode = 0;
        const esp_err_t mode_err = nvs_get_u8(handle, "mode", &mode);
        if (mode_err == ESP_ERR_NVS_NOT_FOUND) {
            nvs_close(handle);
            return StorageLoadResult::NOT_FOUND;
        }
        if (mode_err != ESP_OK ||
            !get_u16(handle, "counter", loaded.counter) ||
            !get_u8(handle, "color_r", loaded.r) ||
            !get_u8(handle, "color_g", loaded.g) ||
            !get_u8(handle, "color_b", loaded.b) ||
            !get_u8(handle, "brightness", loaded.brightness)) {
            nvs_close(handle);
            return StorageLoadResult::ERROR;
        }
        loaded.mode = static_cast<ble_display_mode_t>(mode);
    } else {
        nvs_close(handle);
        return StorageLoadResult::ERROR;
    }
    nvs_close(handle);
    if (!valid(loaded)) return StorageLoadResult::ERROR;
    state = loaded;
    return StorageLoadResult::OK;
}

bool NVSStorage::clear_all() {
    nvs_handle_t handle;
    if (nvs_open(NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t err = nvs_erase_all(handle);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err == ESP_OK;
}
