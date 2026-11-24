#include "timer_manager.h"
#include <Arduino.h>
#include <cstdio>

TimerManager::TimerManager() : _generation(0) { init(); }

void TimerManager::init() {
    _state = TIMER_STOPPED;
    _direction = TIMER_DOWN;
    _limit_ms = 0;
    _elapsed_ms = 0;
    _started_ms = 0;
}

bool TimerManager::start(timer_direction_t direction, uint32_t seconds) {
    if (seconds > MAX_SECONDS || (direction == TIMER_DOWN && seconds == 0)) {
        return false;
    }
    _direction = direction;
    _limit_ms = (seconds == 0 ? MAX_SECONDS : seconds) * 1000UL;
    _elapsed_ms = 0;
    _started_ms = millis();
    _state = TIMER_RUNNING;
    ++_generation;
    return true;
}

uint32_t TimerManager::elapsed_ms() const {
    if (_state != TIMER_RUNNING) return _elapsed_ms;
    const uint32_t delta = millis() - _started_ms;
    return delta >= _limit_ms - _elapsed_ms ? _limit_ms : _elapsed_ms + delta;
}

bool TimerManager::update() {
    if (_state != TIMER_RUNNING || elapsed_ms() < _limit_ms) return false;
    _elapsed_ms = _limit_ms;
    _state = TIMER_FINISHED;
    ++_generation;
    return true;
}

bool TimerManager::pause() {
    if (_state != TIMER_RUNNING) return false;
    if (update()) return false;
    _elapsed_ms = elapsed_ms();
    _state = TIMER_PAUSED;
    ++_generation;
    return true;
}

bool TimerManager::resume() {
    if (_state != TIMER_PAUSED) return false;
    _started_ms = millis();
    _state = TIMER_RUNNING;
    ++_generation;
    return true;
}

void TimerManager::stop() {
    const bool changed = _state != TIMER_STOPPED || _elapsed_ms != 0 ||
                         _limit_ms != 0 || _direction != TIMER_DOWN;
    init();
    if (changed) ++_generation;
}

timer_state_t TimerManager::get_state() const { return _state; }
timer_direction_t TimerManager::get_direction() const { return _direction; }

uint32_t TimerManager::get_seconds() const {
    const uint32_t elapsed = elapsed_ms();
    if (_direction == TIMER_UP) return elapsed / 1000UL;
    return (_limit_ms - elapsed + 999UL) / 1000UL;
}

uint32_t TimerManager::get_generation() const { return _generation; }

void TimerManager::get_time_string(char* buffer, size_t size) const {
    if (!buffer || size == 0) return;
    const uint32_t seconds = get_seconds() > MAX_SECONDS ? MAX_SECONDS : get_seconds();
    snprintf(buffer, size, "%02lu:%02lu",
             static_cast<unsigned long>(seconds / 60),
             static_cast<unsigned long>(seconds % 60));
}

void TimerManager::get_status_string(char* buffer, size_t size) const {
    if (!buffer || size == 0) return;
    const char* states[] = {"STOPPED", "RUNNING", "PAUSED", "FINISHED"};
    char time[6];
    get_time_string(time, sizeof(time));
    snprintf(buffer, size, "TIMER:%s:%s:%s", states[_state],
             _direction == TIMER_UP ? "UP" : "DOWN", time);
}
