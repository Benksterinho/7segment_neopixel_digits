import unittest

from protocol import (
    brightness_command, brightness_percent, color_command, counter_start, parse_message,
    parse_snapshot, parse_status, score_color_command, score_set, score_step,
    show_command, timer_start,
)


STATUS = (
    "INFO:Device=BLE_7SEG_C3|Mode=TIME|Color=FF00FF|Bright=150|Counter=0|"
    "Power=on|TIMER:STOPPED:DOWN:00:00|CounterDirection=UP|"
    "CounterTarget=9999|TimerSetting=DOWN:0"
)

STATUS_V2 = (
    "STATUS:4A92C013:42|Device=BLE_7SEG_C3|Mode=TIMER|Color=FF00FF|Bright=150|"
    "Counter=3|Power=on|TIMER:RUNNING:DOWN:05:00|CounterDirection=UP|"
    "CounterTarget=10|TimerSetting=DOWN:300|Clock=set|Diagnostic=off"
)


class ProtocolTests(unittest.TestCase):
    def test_device_status_and_malformed_status(self):
        status = parse_status(STATUS)
        self.assertEqual(status.timer_state, "STOPPED")
        self.assertEqual(status.timer_time, "00:00")
        self.assertEqual(status.color, "FF00FF")
        self.assertEqual(status.brightness, 150)
        self.assertEqual(status.counter_target, 9999)
        self.assertTrue(status.power)
        for line in (STATUS.replace("Bright=150", "Bright=256"),
                     STATUS.replace("00:00", "00:60"), "INFO:Device=partial"):
            with self.subTest(line=line), self.assertRaises(ValueError):
                parse_status(line)

    def test_v2_snapshot_and_message_classification(self):
        snapshot = parse_snapshot(STATUS_V2)
        self.assertEqual(snapshot.boot_id, 0x4A92C013)
        self.assertEqual(snapshot.revision, 42)
        self.assertEqual(snapshot.status.timer_state, "RUNNING")
        self.assertTrue(snapshot.clock_set)
        self.assertFalse(snapshot.diagnostic)

        info = parse_message(
            "INFO:Device=BLE_7SEG_C3|Protocol=2|"
            "Capabilities=EVENT,REVISION|Boot=4A92C013"
        )
        self.assertEqual(info.kind, "INFO")
        self.assertEqual(info.protocol_version, 2)
        self.assertEqual(info.capabilities, {"EVENT", "REVISION"})
        self.assertEqual(parse_message(STATUS_V2).kind, "STATUS")
        self.assertEqual(parse_message(STATUS_V2.replace("STATUS:", "EVENT:")).kind, "EVENT")
        self.assertEqual(parse_message("OK:POWER:off").command, "POWER")
        self.assertEqual(parse_message("ERROR:TIMER:Not running").data, "Not running")

    def test_v2_snapshot_parses_authoritative_ota_state(self):
        ota_status = STATUS_V2.replace(
            "|Diagnostic=off",
            "|Diagnostic=off|OTA=READY|OTA_IP=192.168.1.50|OTA_ERROR=none",
        )
        snapshot = parse_snapshot(ota_status)
        self.assertEqual(snapshot.status.ota_state, "READY")
        self.assertEqual(snapshot.status.ota_ip, "192.168.1.50")
        self.assertEqual(snapshot.status.ota_error, "none")

        legacy = parse_snapshot(STATUS_V2)
        self.assertEqual(legacy.status.ota_state, "OFF")
        self.assertEqual(legacy.status.show_mode, "OFF")

    def test_v2_snapshot_parses_show_state_and_rejects_unknown_effect(self):
        show_status = STATUS_V2 + (
            "|OTA=OFF|OTA_IP=none|OTA_ERROR=none|Show=RACE"
        )
        self.assertEqual(parse_snapshot(show_status).status.show_mode, "RACE")
        with self.assertRaises(ValueError):
            parse_snapshot(show_status.replace("Show=RACE", "Show=UNKNOWN"))
        with self.assertRaises(ValueError):
            parse_snapshot(show_status.replace("Show=RACE", "Effect=RACE"))

    def test_v2_snapshot_rejects_bad_ota_state(self):
        ota_status = STATUS_V2.replace(
            "|Diagnostic=off",
            "|Diagnostic=off|OTA=UNKNOWN|OTA_IP=none|OTA_ERROR=none",
        )
        with self.assertRaises(ValueError):
            parse_snapshot(ota_status)

    def test_v2_snapshot_rejects_bad_revision_and_fields(self):
        for line in (
            STATUS_V2.replace(":42|", ":4294967296|"),
            STATUS_V2.replace("Diagnostic=off", "Diagnostic=unknown"),
            STATUS_V2.rsplit("|", 1)[0],
        ):
            with self.subTest(line=line), self.assertRaises(ValueError):
                parse_snapshot(line)

    def test_diaglog_message_is_parsed_with_transaction_id(self):
        message = parse_message("@7:DIAGLOG:Reset=BROWNOUT|Disc=2")
        self.assertEqual(message.kind, "DIAGLOG")
        self.assertEqual(message.transaction_id, 7)
        self.assertEqual(message.data, "Reset=BROWNOUT|Disc=2")

    def test_tagged_response_parsing_and_invalid_ids(self):
        for line in ("OK:POWER:off", "ERROR:POWER:bad", "PONG", STATUS_V2):
            message = parse_message(f"@4294967295:{line}")
            self.assertEqual(message.transaction_id, 0xFFFFFFFF)
            self.assertEqual(message.raw, f"@4294967295:{line}")
        for line in ("@0:PONG", "@01:PONG", "@4294967296:PONG",
                     "@1:@2:PONG", "@1:EVENT:bad", "@x:PONG"):
            with self.subTest(line=line), self.assertRaises(ValueError):
                parse_message(line)

    def test_timer_boundaries(self):
        self.assertEqual(timer_start("DOWN", "5", "0"), "TIMER:START:DOWN:300")
        self.assertEqual(timer_start("UP", "0", "0"), "TIMER:START:UP")
        self.assertEqual(timer_start("UP", "99", "59"), "TIMER:START:UP:5999")
        for direction, minutes, seconds in (
            ("DOWN", "0", "0"), ("UP", "100", "0"), ("UP", "0", "60"),
            ("DOWN", "-1", "0"), ("OTHER", "1", "0"),
        ):
            with self.subTest(direction=direction, minutes=minutes, seconds=seconds):
                with self.assertRaises(ValueError):
                    timer_start(direction, minutes, seconds)

    def test_counter_and_display_validation(self):
        self.assertEqual(counter_start("DOWN", "25"), "COUNTER:DOWN:25")
        self.assertEqual(color_command("#12aB34"), "COLOR:12AB34")
        for call, argument in (
            (lambda value: counter_start("UP", value), "0"),
            (lambda value: counter_start("UP", value), "10000"),
            (color_command, "#ABCDEG"),
        ):
            with self.subTest(argument=argument), self.assertRaises(ValueError):
                call(argument)

    def test_brightness_percentage_conversion_and_validation(self):
        for percent, raw in (("0", 0), ("1", 3), ("70", 179), ("99", 252), ("100", 255)):
            with self.subTest(percent=percent):
                self.assertEqual(brightness_command(percent), f"BRIGHT:{raw}")
        for raw, percent in ((0, 0), (150, 59), (179, 70), (255, 100)):
            with self.subTest(raw=raw):
                self.assertEqual(brightness_percent(raw), percent)
        for value in ("-1", "101", "1.5", "", "１２"):
            with self.subTest(value=value), self.assertRaises(ValueError):
                brightness_command(value)
        for value in (-1, 256):
            with self.subTest(value=value), self.assertRaises(ValueError):
                brightness_percent(value)

    def test_show_command_validation(self):
        for effect in ("RAINBOW", "SNAKE", "SPINNER", "SPARK", "RACE", "AUTO", "STOP"):
            with self.subTest(effect=effect):
                self.assertEqual(show_command(effect), f"SHOW:{effect}")
        with self.assertRaises(ValueError):
            show_command("UNKNOWN")

    def test_scoreboard_snapshot_and_validation(self):
        state = STATUS_V2.replace("Mode=TIMER", "Mode=SCOREBOARD") + (
            "|OTA=OFF|OTA_IP=none|OTA_ERROR=none|Show=OFF"
            "|ScoreLeft=7|ScoreRight=12|ScoreColorLeft=abcdef|ScoreColorRight=00FF00"
        )
        snapshot = parse_snapshot(state)
        self.assertEqual((snapshot.status.score_left, snapshot.status.score_right), (7, 12))
        self.assertEqual(snapshot.status.score_color_left, "ABCDEF")
        self.assertEqual(parse_snapshot(state.replace("STATUS:", "EVENT:")).status, snapshot.status)
        self.assertIsNone(parse_snapshot(STATUS_V2).status.score_left)
        for invalid in (
            state.replace("ScoreLeft=7", "ScoreLeft=100"),
            state.replace("ScoreRight=12", "ScoreRight=-1"),
            state.replace("ScoreColorLeft=abcdef", "ScoreColorLeft=xyzxyz"),
            state.rsplit("|", 1)[0],
            STATUS_V2.replace("Mode=TIMER", "Mode=SCOREBOARD"),
        ):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                parse_snapshot(invalid)

    def test_scoreboard_commands_validate_inputs(self):
        self.assertEqual(score_set("7", "12"), "SCORE:SET:7:12")
        self.assertEqual(score_step("LEFT", True), "SCORE:LEFT:INC")
        self.assertEqual(score_step("RIGHT", False), "SCORE:RIGHT:DEC")
        self.assertEqual(score_color_command("LEFT", "#aabbcc"), "SCORE:COLOR:LEFT:AABBCC")
        for left, right in (("-1", "0"), ("100", "0"), ("0", "x"), ("", "0")):
            with self.subTest(left=left, right=right), self.assertRaises(ValueError):
                score_set(left, right)
        with self.assertRaises(ValueError):
            score_step("MIDDLE", True)
        with self.assertRaises(ValueError):
            score_color_command("RIGHT", "#12345G")


if __name__ == "__main__":
    unittest.main()
