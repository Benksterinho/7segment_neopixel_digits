import unittest

from device_state import DeviceState
from protocol import parse_snapshot


def snapshot(kind="STATUS", boot="4A92C013", revision=1, timer="RUNNING:DOWN:05:00"):
    return parse_snapshot(
        f"{kind}:{boot}:{revision}|Device=BLE_7SEG_C3|Mode=TIMER|"
        "Color=FF00FF|Bright=150|Counter=3|Power=on|"
        f"TIMER:{timer}|CounterDirection=UP|CounterTarget=10|"
        "TimerSetting=DOWN:300|Clock=set|Diagnostic=off"
    )


class DeviceStateTests(unittest.TestCase):
    def setUp(self):
        self.state = DeviceState()
        self.state.begin_connection()
        self.state.accept_snapshot(snapshot(), "STATUS", received_at=10.0)

    def test_timer_projection_is_local_and_status_resynchronizes_without_jitter(self):
        self.assertEqual(self.state.projected_timer_seconds(12.0), 298)
        tick = snapshot(timer="RUNNING:DOWN:04:58")
        self.assertTrue(self.state.accept_snapshot(tick, "STATUS", received_at=12.0))
        self.assertEqual(self.state.projected_timer_seconds(13.0), 297)

        paused = snapshot("EVENT", revision=2, timer="PAUSED:DOWN:04:57")
        self.assertTrue(self.state.accept_snapshot(paused, "EVENT", received_at=13.0))
        self.assertIsNone(self.state.projected_timer_seconds(20.0))

    def test_duplicate_stale_and_revision_gap_handling(self):
        duplicate = snapshot()
        self.assertFalse(self.state.accept_snapshot(duplicate, "EVENT", 11.0))

        stale = snapshot(revision=0, timer="PAUSED:DOWN:04:00")
        self.assertFalse(self.state.accept_snapshot(stale, "EVENT", 12.0))
        self.assertEqual(self.state.snapshot.revision, 1)

        gap = snapshot("EVENT", revision=3, timer="PAUSED:DOWN:04:00")
        self.assertTrue(self.state.accept_snapshot(gap, "EVENT", 13.0))
        self.assertTrue(self.state.reconciliation_required)

        reconciled = snapshot(revision=3, timer="PAUSED:DOWN:04:00")
        self.assertFalse(self.state.accept_snapshot(reconciled, "STATUS", 14.0))
        self.assertFalse(self.state.degraded)
        self.assertFalse(self.state.reconciliation_required)

    def test_boot_change_requires_status_baseline(self):
        reboot_event = snapshot("EVENT", boot="01020304", revision=1)
        self.assertFalse(self.state.accept_snapshot(reboot_event, "EVENT", 11.0))
        self.assertTrue(self.state.synchronizing)

        reboot_status = snapshot("STATUS", boot="01020304", revision=0)
        self.assertTrue(self.state.accept_snapshot(reboot_status, "STATUS", 12.0))
        self.assertEqual(self.state.snapshot.boot_id, 0x01020304)
        self.assertFalse(self.state.synchronizing)

    def test_revision_wraparound_is_ordered_within_boot(self):
        state = DeviceState()
        state.begin_connection()
        near_wrap = snapshot(revision=0xFFFFFFFE, timer="PAUSED:DOWN:04:00")
        state.accept_snapshot(near_wrap, "STATUS", received_at=11.0)
        wrapped = snapshot("EVENT", revision=1, timer="PAUSED:DOWN:03:59")
        self.assertTrue(state.accept_snapshot(wrapped, "EVENT", 12.0))
        self.assertEqual(state.snapshot.revision, 1)

    def test_scoreboard_reconnect_restores_authoritative_scores_and_colors(self):
        state = DeviceState()
        line = (
            "STATUS:4A92C013:8|Device=BLE_7SEG_C3|Mode=SCOREBOARD|"
            "Color=FF00FF|Bright=150|Counter=3|Power=on|"
            "TIMER:STOPPED:DOWN:00:00|CounterDirection=UP|CounterTarget=10|"
            "TimerSetting=DOWN:300|Clock=set|Diagnostic=off|OTA=OFF|"
            "OTA_IP=none|OTA_ERROR=none|Show=OFF|ScoreLeft=12|ScoreRight=7|"
            "ScoreColorLeft=123456|ScoreColorRight=ABCDEF"
        )
        state.begin_connection()
        state.accept_snapshot(parse_snapshot(line), "STATUS")
        state.disconnect()
        state.begin_connection()
        self.assertTrue(state.accept_snapshot(parse_snapshot(line), "STATUS"))
        self.assertEqual((state.status.score_left, state.status.score_right), (12, 7))
        self.assertEqual(state.status.score_color_right, "ABCDEF")


if __name__ == "__main__":
    unittest.main()
