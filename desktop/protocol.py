"""Commands and status parsing for the facilitator's BLE UART protocol."""

from dataclasses import dataclass, replace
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
    ota_state: str = "OFF"
    ota_ip: str = "none"
    ota_error: str = "none"
    show_mode: str = "OFF"
    score_left: int | None = None
    score_right: int | None = None
    score_color_left: str | None = None
    score_color_right: str | None = None


@dataclass(frozen=True)
class DeviceSnapshot:
    status: Status
    boot_id: int
    revision: int
    clock_set: bool
    diagnostic: bool


@dataclass(frozen=True)
class ProtocolMessage:
    kind: str
    raw: str
    command: str | None = None
    data: str = ""
    snapshot: DeviceSnapshot | None = None
    protocol_version: int | None = None
    capabilities: frozenset[str] = frozenset()
    boot_id: int | None = None
    transaction_id: int | None = None


def parse_status(line: str) -> Status:
    match = re.fullmatch(
        r"INFO:Device=([^|]+)\|Mode=(TIME|COUNTER|TIMER|OFF|SCOREBOARD)"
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


def parse_snapshot(line: str) -> DeviceSnapshot:
    match = re.fullmatch(r"(?:STATUS|EVENT):([0-9A-Fa-f]{8}):(\d+)\|(.*)", line)
    if not match:
        raise ValueError(f"Unrecognized device snapshot: {line}")
    boot_id, revision, body = match.groups()
    if int(revision) > 0xFFFFFFFF:
        raise ValueError(f"Invalid state revision: {line}")

    fields = body.split("|")
    score_values: tuple[int, int, str, str] | None = None
    if len(fields) == 20:
        score_fields = fields[-4:]
        score_match = re.fullmatch(
            r"ScoreLeft=(\d+)\|ScoreRight=(\d+)"
            r"\|ScoreColorLeft=([0-9A-Fa-f]{6})"
            r"\|ScoreColorRight=([0-9A-Fa-f]{6})",
            "|".join(score_fields),
        )
        if not score_match:
            raise ValueError(f"Invalid Scoreboard state: {line}")
        left, right, left_color, right_color = score_match.groups()
        if int(left) > 99 or int(right) > 99:
            raise ValueError(f"Invalid Scoreboard scores: {line}")
        score_values = (int(left), int(right), left_color.upper(), right_color.upper())
        del fields[-4:]
    show_mode = "OFF"
    if len(fields) == 16:
        show_field = fields.pop()
        if not show_field.startswith("Show="):
            raise ValueError(f"Invalid Show mode: {line}")
        show_mode = show_field[5:]
        if show_mode not in (
            "OFF", "RAINBOW", "SNAKE", "SPINNER", "SPARK", "RACE", "AUTO"
        ):
            raise ValueError(f"Invalid Show mode: {line}")
    if len(fields) not in (12, 15):
        raise ValueError(f"Unrecognized device snapshot fields: {line}")
    ota_state = "OFF"
    ota_ip = "none"
    ota_error = "none"
    if len(fields) == 12:
        clock_index = -2
        diagnostic_index = -1
        legacy_fields = fields[:-2]
    else:
        clock_index = -5
        diagnostic_index = -4
        legacy_fields = fields[:-5]
        ota_index = -3
        ip_index = -2
        error_index = -1
        if not fields[ota_index].startswith("OTA="):
            raise ValueError(f"Invalid OTA state: {line}")
        ota_state = fields[ota_index][4:]
        if ota_state not in ("OFF", "CONNECTING", "READY", "UPDATING", "ERROR"):
            raise ValueError(f"Invalid OTA state: {line}")
        if not fields[ip_index].startswith("OTA_IP="):
            raise ValueError(f"Invalid OTA IP: {line}")
        ota_ip = fields[ip_index][7:]
        if not fields[error_index].startswith("OTA_ERROR="):
            raise ValueError(f"Invalid OTA error: {line}")
        ota_error = fields[error_index][10:]

    if not fields[clock_index].startswith("Clock=") or fields[clock_index][6:] not in ("set", "unset"):
        raise ValueError(f"Invalid clock state: {line}")
    if not fields[diagnostic_index].startswith("Diagnostic=") or fields[diagnostic_index][11:] not in ("on", "off"):
        raise ValueError(f"Invalid diagnostic state: {line}")

    legacy_body = "|".join(legacy_fields)
    clock_set = fields[clock_index][6:] == "set"
    diagnostic = fields[diagnostic_index][11:] == "on"
    status = parse_status(f"INFO:{legacy_body}")
    if status.mode == "SCOREBOARD" and score_values is None:
        raise ValueError(f"Missing Scoreboard state: {line}")
    status = replace(
        status, ota_state=ota_state, ota_ip=ota_ip, ota_error=ota_error,
        show_mode=show_mode,
        score_left=score_values[0] if score_values else None,
        score_right=score_values[1] if score_values else None,
        score_color_left=score_values[2] if score_values else None,
        score_color_right=score_values[3] if score_values else None,
    )
    return DeviceSnapshot(
        status=status,
        boot_id=int(boot_id, 16),
        revision=int(revision),
        clock_set=clock_set,
        diagnostic=diagnostic,
    )


def parse_message(line: str) -> ProtocolMessage:
    if line.startswith("@"):
        match = re.fullmatch(r"@([1-9][0-9]{0,9}):(.*)", line)
        if not match or int(match.group(1)) > 0xFFFFFFFF:
            raise ValueError(f"Malformed transaction ID: {line}")
        message = parse_message(match.group(2))
        if message.kind == "EVENT" or message.transaction_id is not None:
            raise ValueError(f"Invalid tagged message: {line}")
        return replace(message, raw=line, transaction_id=int(match.group(1)))
    if line.startswith("EVENT:"):
        return ProtocolMessage("EVENT", line, snapshot=parse_snapshot(line))
    if line.startswith("STATUS:"):
        return ProtocolMessage("STATUS", line, snapshot=parse_snapshot(line))
    if line == "PONG":
        return ProtocolMessage("PONG", line)
    if line.startswith("INFO:"):
        match = re.fullmatch(
            r"INFO:Device=([^|]+)\|Protocol=(\d+)"
            r"\|Capabilities=([A-Z,]*)\|Boot=([0-9A-Fa-f]{8})",
            line,
        )
        if not match:
            raise ValueError(f"Unrecognized device info: {line}")
        device, version, capabilities, boot_id = match.groups()
        if not device:
            raise ValueError(f"Missing device name: {line}")
        return ProtocolMessage(
            "INFO",
            line,
            data=device,
            protocol_version=int(version),
            capabilities=frozenset(filter(None, capabilities.split(","))),
            boot_id=int(boot_id, 16),
        )
    if line.startswith("OK:"):
        parts = line.split(":", 2)
        if len(parts) < 2 or not parts[1]:
            raise ValueError(f"Malformed command response: {line}")
        return ProtocolMessage(
            "OK", line, command=parts[1],
            data=parts[2] if len(parts) == 3 else "",
        )
    if line.startswith("ERROR:"):
        parts = line.split(":", 2)
        if len(parts) < 2 or not parts[1]:
            raise ValueError(f"Malformed command error: {line}")
        return ProtocolMessage(
            "ERROR", line, command=parts[1],
            data=parts[2] if len(parts) == 3 else "",
        )
    if line.startswith("MODES:"):
        return ProtocolMessage("MODES", line, data=line[6:])
    if line.startswith("DIAGLOG:"):
        return ProtocolMessage("DIAGLOG", line, data=line[8:])
    raise ValueError(f"Unrecognized device message: {line}")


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

def score_set(left: str, right: str) -> str:
    if any(not value.isascii() or not value.isdigit() or int(value) > 99
           for value in (left, right)):
        raise ValueError("Scores must be whole numbers from 0 to 99.")
    return f"SCORE:SET:{int(left)}:{int(right)}"


def score_step(side: str, increment: bool) -> str:
    if side not in ("LEFT", "RIGHT"):
        raise ValueError("Choose Left or Right.")
    return f"SCORE:{side}:{'INC' if increment else 'DEC'}"


def score_color_command(side: str, color: str) -> str:
    if side not in ("LEFT", "RIGHT"):
        raise ValueError("Choose Left or Right.")
    return f"SCORE:COLOR:{side}:{color_command(color)[6:]}"


def show_command(effect: str) -> str:
    if effect not in ("RAINBOW", "SNAKE", "SPINNER", "SPARK", "RACE", "AUTO", "STOP"):
        raise ValueError("Choose a supported Show Mode effect.")
    return f"SHOW:{effect}"
