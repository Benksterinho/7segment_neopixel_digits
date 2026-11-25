import asyncio
import logging
import unittest
from unittest.mock import AsyncMock, MagicMock

from app import Facilitator
from ble_transport import DeviceError
from command_queue import CommandTimeout
from device_state import DeviceState
from protocol import parse_message, parse_snapshot, show_command


STATUS = (
    "STATUS:4A92C013:1|Device=BLE_7SEG_C3|Mode=TIMER|Color=FF00FF|Bright=150|"
    "Counter=3|Power=on|TIMER:RUNNING:DOWN:05:00|CounterDirection=UP|"
    "CounterTarget=10|TimerSetting=DOWN:300|Clock=set|Diagnostic=off"
)


class AppTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.app = Facilitator.__new__(Facilitator)
        self.app.log = logging.getLogger("test_app")
        self.app.transport = MagicMock()
        self.app.transport.connected = True
        self.app.worker = MagicMock()
        self.app.worker.execute = AsyncMock(return_value=parse_message("OK:POWER:off"))
        self.app.worker.request_reconciliation = MagicMock()
        self.app.worker.idle = True
        self.app.worker.queue_depth = 0
        self.app.worker.in_flight_command = "POWER:OFF"
        self.app.worker.diagnostic_context = "session=test operation=- command=-"
        self.app.state = DeviceState()
        self.app.state.begin_connection()
        self.app.state.accept_snapshot(
            parse_snapshot(STATUS), "STATUS", received_at=100.0
        )
        self.app.busy = False
        self.app.pending_commands = 0
        self.app.pending_power = None
        self.app.pending_ota = None
        self.app.power_response_received = False
        self.app.power_state_confirmed = False
        self.app.power_reconciling = False
        self.app.connected_label = "Connected: test display"
        self.app.devices = []
        self.app.controls = [MagicMock()]
        self.app.show_controls = [MagicMock()]
        self.app.show_supported = True
        for name in (
            "connection", "connection_dot", "power_button", "power_tooltip",
            "message", "summary", "preview_value", "preview_label",
            "brightness_label", "color_hex", "timer_status", "counter_status",
            "display_status", "show_status", "scan_button", "device_select", "connect_button",
            "disconnect_button", "timer_direction", "minutes", "seconds",
            "counter_direction", "endpoint", "color", "brightness",
        ):
            setattr(self.app, name, MagicMock())

    async def test_ui_actions_submit_to_worker_without_transport_writes(self):
        await self.app.command("COUNTER:NEXT")
        self.app.worker.execute.assert_awaited_once_with("COUNTER:NEXT")
        self.app.transport.send.assert_not_called()
        self.assertEqual(self.app.pending_commands, 0)

    async def test_show_command_uses_worker_and_preview_uses_authoritative_effect(self):
        self.app.worker.execute.return_value = parse_message("OK:SHOW:RAINBOW")
        await self.app.command(show_command("RAINBOW"))
        self.app.worker.execute.assert_awaited_once_with("SHOW:RAINBOW")

        event = (
            STATUS.replace("STATUS:", "EVENT:").replace(":1|", ":2|")
            + "|OTA=OFF|OTA_IP=none|OTA_ERROR=none|Show=SNAKE"
        )
        self.app.handle_message(parse_message(event))
        self.app.update_preview()
        self.app.preview_value.set_text.assert_called_with("SHOW")
        self.app.preview_label.set_text.assert_called_with("SHOW MODE · SNAKE")
        self.app.show_status.set_text.assert_called_with("Show mode: SNAKE")

    async def test_show_controls_require_firmware_capability(self):
        self.app.show_supported = False
        self.app.update_controls()
        self.app.show_controls[0].set_enabled.assert_called_with(False)
        self.app.show_status.set_text.assert_called_with(
            "Show Mode unavailable on this firmware"
        )

    async def test_ota_control_uses_normal_worker_and_waits_for_state(self):
        await self.app.toggle_ota()
        self.assertEqual(self.app.worker.execute.await_args.args[0], "OTA:ENABLE")
        self.assertTrue(self.app.pending_ota)
        self.app.handle_message(parse_message(
            STATUS.replace("STATUS:", "EVENT:").replace(":1|", ":2|").replace(
                "|Diagnostic=off",
                "|Diagnostic=off|OTA=CONNECTING|OTA_IP=none|OTA_ERROR=none",
            )
        ))
        self.assertIsNone(self.app.pending_ota)

    async def test_events_render_central_state_and_ignore_stale_snapshot(self):
        event = (
            STATUS.replace(":1|", ":2|")
            .replace("Power=on", "Power=off")
            .replace("TIMER:RUNNING:DOWN:05:00", "TIMER:PAUSED:DOWN:04:59")
        )
        self.app.handle_message(parse_message(event.replace("STATUS:", "EVENT:")))
        self.assertFalse(self.app.status.power)
        self.app.summary.set_text.assert_called_with("Mode: TIMER · Power: off")

        stale = event.replace("EVENT:4A92C013:2", "EVENT:4A92C013:1").replace(
            "Power=off", "Power=on"
        )
        self.app.handle_message(parse_message(stale))
        self.assertFalse(self.app.status.power)

    async def test_timeout_marks_state_uncertain_and_requests_reconciliation(self):
        async def timeout(_command):
            error = CommandTimeout("Response timed out; command outcome is unknown.")
            self.app.handle_worker_error(error)
            raise error
        self.app.worker.execute.side_effect = timeout
        await self.app.command("COUNTER:NEXT")
        self.assertTrue(self.app.state.degraded)
        self.assertIn("unknown", self.app.state.error)
        self.app.message.set_text.assert_called()

    async def test_power_actions_wait_for_response_and_state(self):
        await self.app.toggle_power()
        self.assertEqual(self.app.worker.execute.await_args.args[0], "POWER:OFF")
        await self.app.toggle_power()
        self.assertEqual(self.app.worker.execute.await_count, 1)
        self.app.power_button.set_enabled.assert_called_with(False)
        self.app.handle_message(parse_message(
            STATUS.replace("STATUS:", "EVENT:").replace(":1|", ":2|")
            .replace("Power=on", "Power=off")
        ))
        self.assertIsNone(self.app.pending_power)
        self.app.power_button.set_enabled.assert_called_with(True)

    async def test_power_event_before_response_still_blocks_second_click(self):
        release = asyncio.Event()
        async def execute(_command):
            await release.wait()
            return parse_message("OK:POWER:off")
        self.app.worker.execute.side_effect = execute
        task = asyncio.create_task(self.app.toggle_power())
        await asyncio.sleep(0)
        self.app.handle_message(parse_message(
            STATUS.replace("STATUS:", "EVENT:").replace(":1|", ":2|")
            .replace("Power=on", "Power=off")
        ))
        await self.app.toggle_power()
        self.assertEqual(self.app.worker.execute.await_count, 1)
        self.assertIsNotNone(self.app.pending_power)
        release.set()
        await task
        self.assertIsNone(self.app.pending_power)

    async def test_power_timeout_waits_for_status_even_if_unchanged(self):
        async def timeout(_command):
            error = CommandTimeout("uncertain")
            self.app.handle_worker_error(error)
            raise error
        self.app.worker.execute.side_effect = timeout
        await self.app.toggle_power()
        self.assertIsNotNone(self.app.pending_power)
        self.app.power_button.set_enabled.assert_called_with(False)
        self.app.handle_message(parse_message(STATUS))
        self.assertIsNone(self.app.pending_power)
        self.app.power_button.set_enabled.assert_called_with(True)

    async def test_newer_opposite_event_invalidates_power_confirmation(self):
        release = asyncio.Event()
        async def execute(_command):
            await release.wait()
            return parse_message("OK:POWER:off")
        self.app.worker.execute.side_effect = execute
        task = asyncio.create_task(self.app.toggle_power())
        await asyncio.sleep(0)
        event = STATUS.replace("STATUS:", "EVENT:").replace(":1|", ":2|")
        self.app.handle_message(parse_message(event.replace("Power=on", "Power=off")))
        self.app.handle_message(parse_message(event.replace(":2|", ":3|")))
        release.set()
        await task
        self.assertIsNotNone(self.app.pending_power)
        self.app.worker.request_reconciliation.assert_called()

    async def test_power_error_requires_authoritative_status(self):
        async def fail(_command):
            error = DeviceError("Rejected")
            self.app.handle_worker_error(error)
            raise error
        self.app.worker.execute.side_effect = fail
        await self.app.toggle_power()
        self.assertTrue(self.app.state.degraded)
        self.assertIsNotNone(self.app.pending_power)
        self.app.handle_message(parse_message(STATUS))
        self.assertFalse(self.app.state.degraded)
        self.assertIsNone(self.app.pending_power)

    async def test_unrelated_failure_cannot_clear_queued_power_pending(self):
        self.app.pending_power = False
        self.app.worker.in_flight_command = "COUNTER:NEXT"
        self.app.handle_worker_error(CommandTimeout("uncertain counter"))
        self.app.handle_message(parse_message(STATUS))
        self.assertIsNot(self.app.pending_power, None)
        self.app.power_button.set_enabled.assert_called_with(False)

    async def test_periodic_reconciliation_is_skipped_when_worker_is_busy(self):
        self.app.worker.idle = False
        await self.app.poll()
        self.app.worker.request_reconciliation.assert_not_called()
        self.app.worker.idle = True
        await self.app.poll()
        self.app.worker.request_reconciliation.assert_called_once_with()

    async def test_disconnect_clears_state_and_displayed_controls(self):
        self.app.transport.connected = False
        self.app.worker.stop = AsyncMock()
        self.app.disconnected("Bluetooth connection lost.")
        await asyncio.sleep(0)
        self.assertIsNone(self.app.status)
        self.app.timer_status.set_text.assert_called_with("Not connected")
        self.app.display_status.set_text.assert_called_with("Not connected")
        self.app.connection.set_text.assert_called_with("Disconnected")


if __name__ == "__main__":
    unittest.main()
