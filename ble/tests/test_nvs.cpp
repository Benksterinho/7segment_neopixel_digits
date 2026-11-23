#include "nvs_storage.h"
#include <nvs.h>
#include <nvs_flash.h>
#include <cassert>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using Bytes = std::vector<uint8_t>;
static std::map<std::string, Bytes> stored;
static Bytes pending;
static bool exists;
static bool fail_open;
static bool fail_read;
static bool fail_commit;

esp_err_t nvs_flash_init() { return ESP_OK; }
esp_err_t nvs_open(const char* name, int mode, nvs_handle_t* handle) {
  assert(std::strcmp(name, "ble_display") == 0);
  if (fail_open) return ESP_ERR_NVS_OTHER;
  if (mode == NVS_READONLY && !exists) return ESP_ERR_NVS_NOT_FOUND;
  exists = true;
  *handle = 1;
  return ESP_OK;
}
void nvs_close(nvs_handle_t) {}
esp_err_t nvs_get_blob(nvs_handle_t, const char* key, void* value, size_t* size) {
  if (fail_read) return ESP_ERR_NVS_OTHER;
  const auto found = stored.find(key);
  if (found == stored.end()) return ESP_ERR_NVS_NOT_FOUND;
  if (*size < found->second.size()) return ESP_ERR_NVS_INVALID_LENGTH;
  *size = found->second.size();
  std::memcpy(value, found->second.data(), *size);
  return ESP_OK;
}
esp_err_t nvs_get_u8(nvs_handle_t, const char* key, uint8_t* value) {
  if (fail_read) return ESP_ERR_NVS_OTHER;
  const auto found = stored.find(key);
  if (found == stored.end()) return ESP_ERR_NVS_NOT_FOUND;
  if (found->second.size() != 1) return ESP_ERR_NVS_OTHER;
  *value = found->second[0];
  return ESP_OK;
}
esp_err_t nvs_get_u16(nvs_handle_t, const char* key, uint16_t* value) {
  if (fail_read) return ESP_ERR_NVS_OTHER;
  const auto found = stored.find(key);
  if (found == stored.end()) return ESP_ERR_NVS_NOT_FOUND;
  if (found->second.size() != 2) return ESP_ERR_NVS_OTHER;
  *value = static_cast<uint16_t>((found->second[0] << 8) | found->second[1]);
  return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t, const char* key, const void* value, size_t size) {
  assert(std::strcmp(key, "state_v1") == 0);
  const auto* bytes = static_cast<const uint8_t*>(value);
  pending.assign(bytes, bytes + size);
  return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t) {
  if (fail_commit) return ESP_ERR_NVS_OTHER;
  if (!pending.empty()) stored["state_v1"] = pending;
  pending.clear();
  return ESP_OK;
}
esp_err_t nvs_erase_all(nvs_handle_t) {
  stored.clear();
  pending.clear();
  return ESP_OK;
}

int main() {
  const SavedDisplayState defaults = {MODE_TIME, 0, 9999, true, 255, 0, 255,
                                      150, TIMER_DOWN, 0};
  SavedDisplayState state = defaults;
  assert(NVSStorage::init());
  assert(NVSStorage::load(state) == StorageLoadResult::NOT_FOUND);

  const SavedDisplayState saved = {MODE_COUNTER, 42, 0, false, 1, 2, 3,
                                   99, TIMER_UP, 5999};
  assert(NVSStorage::save(saved));
  assert(NVSStorage::load(state) == StorageLoadResult::OK);
  assert(state.mode == MODE_COUNTER && state.counter == 42);
  assert(!state.counter_up && state.counter_target == 0);
  assert(state.r == 1 && state.g == 2 && state.b == 3 && state.brightness == 99);
  assert(state.timer_direction == TIMER_UP && state.timer_seconds == 5999);

  SavedDisplayState invalid = saved;
  invalid.timer_seconds = 6000;
  assert(!NVSStorage::save(invalid));
  invalid = saved;
  invalid.counter_target = 2;
  assert(!NVSStorage::save(invalid));
  fail_commit = true;
  assert(!NVSStorage::save(saved));
  fail_commit = false;
  pending.clear();
  fail_open = true;
  assert(NVSStorage::load(state) == StorageLoadResult::ERROR);
  fail_open = false;
  fail_read = true;
  assert(NVSStorage::load(state) == StorageLoadResult::ERROR);
  fail_read = false;

  stored["state_v1"][0] = 2;
  state = defaults;
  assert(NVSStorage::load(state) == StorageLoadResult::ERROR);
  assert(state.mode == MODE_TIME && state.counter == 0);
  stored["state_v1"] = Bytes(3, 0);
  assert(NVSStorage::load(state) == StorageLoadResult::ERROR);
  assert(NVSStorage::save(saved));
  stored["state_v1"][6] |= 0x80;
  assert(NVSStorage::load(state) == StorageLoadResult::ERROR);

  stored.clear();
  stored["mode"] = Bytes{MODE_COUNTER};
  stored["counter"] = Bytes{0, 17};
  stored["brightness"] = Bytes{88};
  assert(NVSStorage::load(state) == StorageLoadResult::OK);
  assert(state.mode == MODE_COUNTER && state.counter == 17 && state.brightness == 88);
  assert(state.counter_up && state.counter_target == 9999);
  assert(NVSStorage::clear_all());
  assert(NVSStorage::load(state) == StorageLoadResult::NOT_FOUND);
}
