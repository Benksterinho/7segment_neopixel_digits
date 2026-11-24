#ifndef TIMER_MANAGER_H
#define TIMER_MANAGER_H

#include <stddef.h>
#include <stdint.h>

enum timer_state_t { TIMER_STOPPED, TIMER_RUNNING, TIMER_PAUSED, TIMER_FINISHED };
enum timer_direction_t { TIMER_DOWN, TIMER_UP };

class TimerManager {
public:
    static constexpr uint32_t MAX_SECONDS = 5999;

    TimerManager();
    void init();
    bool start(timer_direction_t direction, uint32_t seconds);
    bool pause();
    bool resume();
    void stop();
    bool update();
    timer_state_t get_state() const;
    timer_direction_t get_direction() const;
    uint32_t get_seconds() const;
    uint32_t get_generation() const;
    void get_time_string(char* buffer, size_t size) const;
    void get_status_string(char* buffer, size_t size) const;

private:
    uint32_t elapsed_ms() const;
    timer_state_t _state;
    timer_direction_t _direction;
    uint32_t _limit_ms;
    uint32_t _elapsed_ms;
    uint32_t _started_ms;
    uint32_t _generation;
};

#endif
