"""Commands and status parsing for the facilitator's BLE UART protocol."""

from dataclasses import dataclass
import re


@dataclass(frozen=True)
class Status:
    device: str
    mode: str
    color: str
    brightness: int
    counter: int
    power: bool
    timer_state: str
    timer_direction: str
    timer_time: str
    counter_direction: str
    counter_target: int
    timer_setting_direction: str
    timer_setting_seconds: int


def parse_status(line: str) -> Status:
    match = re.fullmatch(
        r"INFO:Device=([^|]+)\|Mode=(TIME|COUNTER|TIMER|OFF)"
        r"\|Color=([0-9A-Fa-f]{6})\|Bright=(\d+)\|Counter=(\d+)"
        r"\|Power=(on|off)\|TIMER:(STOPPED|RUNNING|PAUSED|FINISHED)"
        r":(UP|DOWN):(\d{2}:\d{2})\|CounterDirection=(UP|DOWN)"
        r"\|CounterTarget=(\d+)\|TimerSetting=(UP|DOWN):(\d+)",
        line,
    )
    if not match:
        raise ValueError(f"Unrecognized device status: {line}")
    (
        device, mode, color, brightness, counter, power, timer_state,
        timer_direction, timer_time, counter_direction, counter_target,
        setting_direction, setting_seconds,
    ) = match.groups()
    if (
        int(brightness) > 255 or int(counter) > 9999
        or int(counter_target) > 9999 or int(setting_seconds) > 5999
        or int(timer_time[:2]) > 99 or int(timer_time[3:]) > 59
    ):
        raise ValueError(f"Invalid device status values: {line}")
    return Status(
        device, mode, color.upper(), int(brightness), int(counter),
        power == "on", timer_state, timer_direction, timer_time,
        counter_direction, int(counter_target), setting_direction,
        int(setting_seconds),
    )


def timer_start(direction: str, minutes: str, seconds: str) -> str:
    if direction not in ("UP", "DOWN"):
        raise ValueError("Choose count up or countdown.")
    if not minutes.isascii() or not minutes.isdigit():
        raise ValueError("Minutes must be a whole number from 0 to 99.")
    if not seconds.isascii() or not seconds.isdigit():
        raise ValueError("Seconds must be a whole number from 0 to 59.")
    minutes_value, seconds_value = int(minutes), int(seconds)
    if minutes_value > 99 or seconds_value > 59:
        raise ValueError("Timer duration must be between 00:00 and 99:59.")
    duration = minutes_value * 60 + seconds_value
    if direction == "DOWN" and duration == 0:
        raise ValueError("Countdown duration must be at least one second.")
    if direction == "UP" and duration == 0:
        return "TIMER:START:UP"
    return f"TIMER:START:{direction}:{duration}"


def counter_start(direction: str, endpoint: str) -> str:
    if direction not in ("UP", "DOWN"):
        raise ValueError("Choose a counter direction.")
    if not endpoint.isascii() or not endpoint.isdigit():
        raise ValueError("Counter endpoint must be a whole number from 1 to 9999.")
    value = int(endpoint)
    if not 1 <= value <= 9999:
        raise ValueError("Counter endpoint must be between 1 and 9999.")
    return f"COUNTER:{direction}:{value}"


def brightness_command(value: str) -> str:
    if not value.isascii() or not value.isdigit() or not 0 <= int(value) <= 100:
        raise ValueError("Brightness must be a whole percentage from 0 to 100.")
    return f"BRIGHT:{(int(value) * 255 + 50) // 100}"


def brightness_percent(value: int) -> int:
    if not 0 <= value <= 255:
        raise ValueError("Device brightness must be from 0 to 255.")
    return (value * 100 + 127) // 255


def color_command(color: str) -> str:
    if not re.fullmatch(r"#[0-9A-Fa-f]{6}", color):
        raise ValueError("Choose a valid RGB color.")
    return f"COLOR:{color[1:].upper()}"
