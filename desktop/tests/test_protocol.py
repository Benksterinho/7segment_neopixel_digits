import unittest

from protocol import (
    brightness_command, brightness_percent, color_command, counter_start, parse_status, timer_start,
)


STATUS = (
    "INFO:Device=BLE_7SEG_C3|Mode=TIME|Color=FF00FF|Bright=150|Counter=0|"
    "Power=on|TIMER:STOPPED:DOWN:00:00|CounterDirection=UP|"
    "CounterTarget=9999|TimerSetting=DOWN:0"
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


if __name__ == "__main__":
    unittest.main()
