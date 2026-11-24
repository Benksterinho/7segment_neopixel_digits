import asyncio
import unittest
from unittest.mock import AsyncMock, MagicMock, patch

from nicegui import ui
from nicegui.elements.tabs import TabPanels

from app import Facilitator
from ble_transport import DeviceError
from protocol import parse_status
from test_protocol import STATUS


class Dialog:
    def __init__(self, answer):
        self.answer = answer

    def __enter__(self):
        return self

    def __exit__(self, *_args):
        return False

    def __await__(self):
        async def result():
            return self.answer
        return result().__await__()


class AppTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.app = Facilitator.__new__(Facilitator)
        self.app.transport = MagicMock()
        self.app.transport.connected = True
        self.app.transport.request = AsyncMock()
        self.app.transport.disconnect = AsyncMock()
        self.app.transport.scan = AsyncMock()
        self.app.devices = []
        self.app.status = parse_status(STATUS)
        self.app.status_received_at = None
        self.app.timer_anchor_at = None
        self.app.busy = False
        self.app.poll_finished = None
        self.app.power_pending = False
        self.app.controls = [MagicMock()]
        for name in (
            "connection", "connection_dot", "power_button", "power_tooltip",
            "message", "summary", "preview_value",
            "preview_label", "brightness_label", "color_hex", "timer_status",
            "counter_status", "display_status", "scan_button", "device_select",
            "connect_button", "disconnect_button", "timer_direction", "minutes",
            "seconds", "counter_direction", "endpoint", "color", "brightness",
        ):
            setattr(self.app, name, MagicMock())

    async def test_connect_only_reads_device_and_updates_status(self):
        self.app.transport.connected = False
        self.app.transport.connect = AsyncMock()
        self.app.transport.request.side_effect = ["PONG", STATUS]
        device = MagicMock(label="display")
        self.app.devices = [device]
        self.app.device_select.value = "0"
        await self.app.connect()
        self.assertEqual(
            [call.args[0] for call in self.app.transport.request.await_args_list],
            ["PING", "STATUS"],
        )
        self.assertEqual(self.app.status.brightness, 150)
        self.app.color.set_value.assert_called_once_with("#FF00FF")
        self.app.brightness.set_value.assert_called_once_with(59)
        self.app.display_status.set_text.assert_called_with(
            "Color: #FF00FF · Brightness: 59%"
        )

    async def test_percentage_brightness_only_changes_device_when_applied(self):
        self.app.transport.request.return_value = STATUS
        await self.app.refresh()
        self.app.brightness.set_value.assert_not_called()
        self.app.transport.request.assert_awaited_once_with("STATUS")
        self.app.brightness.value = 70
        self.app.command = AsyncMock()
        await self.app.apply_brightness()
        self.app.command.assert_awaited_once_with("BRIGHT:179")
        self.app.brightness.value = 101
        await self.app.apply_brightness()
        self.app.command.assert_awaited_once()
        self.app.message.set_text.assert_called_with(
            "Brightness must be a whole percentage from 0 to 100."
        )

    async def test_failed_scan_clears_previous_selection(self):
        self.app.transport.connected = False
        self.app.devices = [MagicMock()]
        self.app.transport.scan.side_effect = RuntimeError("Bluetooth unavailable")
        await self.app.scan()
        self.assertEqual(self.app.devices, [])
        self.app.device_select.set_options.assert_called_once_with({}, value=None)
        self.app.message.set_text.assert_called_with("Bluetooth unavailable")

    async def test_device_error_refreshes_status(self):
        self.app.transport.request.side_effect = [
            DeviceError("Not running"), STATUS,
        ]
        await self.app.command("TIMER:PAUSE")
        self.app.message.set_text.assert_called_with("Not running")
        self.assertEqual(self.app.status.timer_state, "STOPPED")
        self.assertEqual(self.app.transport.request.await_count, 2)

    async def test_disconnect_clears_all_displayed_status(self):
        self.app.disconnected("Bluetooth connection lost.")
        self.assertIsNone(self.app.status)
        self.app.timer_status.set_text.assert_called_with("Not connected")
        self.app.counter_status.set_text.assert_called_with("Not connected")
        self.app.display_status.set_text.assert_called_with("Not connected")

    async def test_switching_tabs_preserves_drafts_without_sending_commands(self):
        client = ui.context.client
        existing_ids = set(client.elements)
        with patch("app.BleTransport") as transport, patch("app.ui.timer"):
            transport.return_value.connected = True
            app = Facilitator()
            panels = next(
                element for element_id, element in client.elements.items()
                if element_id not in existing_ids and isinstance(element, TabPanels)
            )
            app.minutes.set_value(17)
            app.seconds.set_value(25)
            panels.set_value("Counter")
            app.counter_direction.set_value("DOWN")
            app.endpoint.set_value(42)
            panels.set_value("Display")
            app.color.set_value("#12AB34")
            app.brightness.set_value(60)
            panels.set_value("Timer")
            self.assertEqual((app.minutes.value, app.seconds.value), (17, 25))
            panels.set_value("Counter")
            self.assertEqual((app.counter_direction.value, app.endpoint.value), ("DOWN", 42))
            panels.set_value("Display")
            self.assertEqual((app.color.value, app.brightness.value), ("#12AB34", 60))
            self.assertFalse(app.developer_mode.value)
            self.assertFalse(app.diagnostics_tab.visible)
            app.developer_mode.set_value(True)
            self.assertTrue(app.diagnostics_tab.visible)
            panels.set_value("Diagnostics")
            app.developer_mode.set_value(False)
            self.assertFalse(app.diagnostics_tab.visible)
            self.assertEqual(panels.value, app.timer_tab)
            transport.return_value.request.assert_not_called()

    async def test_power_control_uses_confirmed_state_and_guards(self):
        self.app.update_controls()
        self.app.power_button.classes.assert_called_with(replace="power-button power-on")
        self.app.power_button.props.assert_called_with('aria-label="Turn display off"')
        self.app.power_button.set_enabled.assert_called_with(True)

        self.app.status = parse_status(STATUS.replace("Power=on", "Power=off"))
        self.app.update_controls()
        self.app.power_button.classes.assert_called_with(replace="power-button power-off")
        self.app.power_button.props.assert_called_with('aria-label="Turn display on"')
        self.app.command = AsyncMock()
        await self.app.toggle_power()
        self.app.command.assert_awaited_once_with("POWER:ON")

        self.app.transport.connected = False
        self.app.update_controls()
        self.app.power_button.classes.assert_called_with(replace="power-button power-unknown")
        self.app.power_button.set_enabled.assert_called_with(False)
        await self.app.toggle_power()
        self.app.command.assert_awaited_once()

    async def test_power_command_waits_for_reported_state(self):
        release = asyncio.Event()

        async def request(command):
            if command == "POWER:OFF":
                await release.wait()
                return "OK:POWER:OFF"
            return STATUS.replace("Power=on", "Power=off")

        self.app.transport.request.side_effect = request
        task = asyncio.create_task(self.app.toggle_power())
        await asyncio.sleep(0)
        self.app.power_button.classes.assert_called_with(replace="power-button power-on")
        self.app.power_button.set_enabled.assert_called_with(False)
        await self.app.toggle_power()
        self.app.transport.request.assert_awaited_once_with("POWER:OFF")
        release.set()
        await task
        self.app.power_button.classes.assert_called_with(replace="power-button power-off")
        self.app.power_button.props.assert_called_with('aria-label="Turn display on"')
        self.app.power_button.set_enabled.assert_called_with(True)

    async def test_power_click_during_poll_uses_fresh_status_once(self):
        started = asyncio.Event()
        release = asyncio.Event()

        async def request(command):
            if command == "STATUS" and not release.is_set():
                started.set()
                await release.wait()
                return STATUS.replace("Power=on", "Power=off")
            return STATUS

        self.app.transport.request.side_effect = request
        poll = asyncio.create_task(self.app.poll())
        await started.wait()
        power = asyncio.create_task(self.app.toggle_power())
        await asyncio.sleep(0)
        self.app.power_button.set_enabled.assert_called_with(False)
        await self.app.toggle_power()
        self.app.transport.request.assert_awaited_once_with("STATUS")

        release.set()
        await asyncio.gather(poll, power)
        self.assertEqual(
            [call.args[0] for call in self.app.transport.request.await_args_list],
            ["STATUS", "POWER:ON", "STATUS"],
        )
        self.app.power_button.set_enabled.assert_called_with(True)

    async def test_power_click_during_failed_poll_does_not_send_command(self):
        started = asyncio.Event()
        release = asyncio.Event()

        async def request(command):
            started.set()
            await release.wait()
            raise RuntimeError("Status unavailable")

        self.app.transport.request.side_effect = request
        poll = asyncio.create_task(self.app.poll())
        await started.wait()
        power = asyncio.create_task(self.app.toggle_power())
        await asyncio.sleep(0)
        self.assertFalse(power.done())
        self.app.power_button.set_enabled.assert_called_with(False)
        release.set()
        await asyncio.gather(poll, power)
        self.app.transport.request.assert_awaited_once_with("STATUS")
        self.app.message.set_text.assert_called_with("Status unavailable")
        self.app.power_button.set_enabled.assert_called_with(False)

    async def test_cancelled_power_click_does_not_cancel_poll(self):
        started = asyncio.Event()
        release = asyncio.Event()

        async def request(command):
            started.set()
            await release.wait()
            return STATUS

        self.app.transport.request.side_effect = request
        poll = asyncio.create_task(self.app.poll())
        await started.wait()
        power = asyncio.create_task(self.app.toggle_power())
        await asyncio.sleep(0)
        power.cancel()
        with self.assertRaises(asyncio.CancelledError):
            await power
        release.set()
        await poll
        self.app.transport.request.assert_awaited_once_with("STATUS")
        self.app.power_button.set_enabled.assert_called_with(True)

    async def test_interrupted_poll_does_not_send_queued_power_command(self):
        started = asyncio.Event()

        async def request(command):
            started.set()
            await asyncio.Event().wait()

        self.app.transport.request.side_effect = request
        poll = asyncio.create_task(self.app.poll())
        await started.wait()
        power = asyncio.create_task(self.app.toggle_power())
        await asyncio.sleep(0)
        poll.cancel()
        with self.assertRaises(asyncio.CancelledError):
            await poll
        await power
        self.app.transport.request.assert_awaited_once_with("STATUS")
        self.app.message.set_text.assert_called_with(
            "Could not update power: status poll was interrupted."
        )

    async def test_power_refresh_failure_leaves_power_unknown(self):
        self.app.transport.request.side_effect = [
            "OK:POWER:OFF", RuntimeError("Status unavailable"),
        ]
        await self.app.toggle_power()
        self.assertIsNone(self.app.status)
        self.app.power_button.classes.assert_called_with(replace="power-button power-unknown")
        self.app.power_button.set_enabled.assert_called_with(False)
        self.app.message.set_text.assert_called_with(
            "Command accepted, but status refresh failed: Status unavailable"
        )

    async def test_virtual_display_uses_reported_mode_values(self):
        self.app.status = parse_status(
            STATUS.replace("Mode=TIME", "Mode=TIMER")
            .replace("STOPPED:DOWN:00:00", "RUNNING:DOWN:05:00")
        )
        self.app.update_preview()
        self.app.preview_value.set_text.assert_called_with("05:00")
        self.app.preview_label.set_text.assert_called_with("TIMER · RUNNING")
        self.app.preview_value.style.assert_called_with("color: #FF00FF")

        self.app.status = parse_status(
            STATUS.replace("Mode=TIME", "Mode=COUNTER").replace("Counter=0", "Counter=123")
        )
        self.app.update_preview()
        self.app.preview_value.set_text.assert_called_with("123")
        self.app.preview_label.set_text.assert_called_with("COUNTER · UP")

    async def test_virtual_clock_shows_placeholder_when_value_is_unavailable(self):
        self.app.status = parse_status(STATUS)
        self.app.update_preview()
        self.app.preview_value.set_text.assert_called_with("----")
        self.app.preview_label.set_text.assert_called_with("CLOCK · VALUE UNAVAILABLE")

    async def test_interpolates_countdown_and_stops_when_stale(self):
        self.app.status = parse_status(
            STATUS.replace("Mode=TIME", "Mode=TIMER")
            .replace("STOPPED:DOWN:00:00", "RUNNING:DOWN:00:03")
        )
        self.app.status_received_at = 100.0
        self.app.timer_anchor_at = 100.0
        with patch("app.time.monotonic") as clock:
            for now, expected in (
                (100.9, "00:03"), (101.0, "00:02"),
                (102.0, "00:01"), (103.0, "00:00"), (110.0, "00:00"),
            ):
                clock.return_value = now
                self.app.update_preview()
                self.app.preview_value.set_text.assert_called_with(expected)
            self.app.preview_label.set_text.assert_called_with(
                "TIMER · RUNNING · STATUS STALE"
            )
        self.app.transport.request.assert_not_awaited()

    async def test_interpolates_countup_and_honors_target(self):
        self.app.status = parse_status(
            STATUS.replace("Mode=TIME", "Mode=TIMER")
            .replace("STOPPED:DOWN:00:00", "RUNNING:UP:00:58")
            .replace("TimerSetting=DOWN:0", "TimerSetting=UP:60")
        )
        self.app.status_received_at = 10.0
        self.app.timer_anchor_at = 10.0
        with patch("app.time.monotonic", return_value=11.0):
            self.app.update_preview()
        self.app.preview_value.set_text.assert_called_with("00:59")
        with patch("app.time.monotonic", return_value=13.0):
            self.app.update_preview()
        self.app.preview_value.set_text.assert_called_with("01:00")

    async def test_stale_preview_freezes_until_fresh_status(self):
        response = (
            STATUS.replace("Mode=TIME", "Mode=TIMER")
            .replace("STOPPED:DOWN:00:00", "RUNNING:DOWN:05:00")
        )
        self.app.transport.request.side_effect = [
            response, response.replace("05:00", "04:52")
        ]
        with patch("app.time.monotonic") as clock:
            clock.return_value = 10.0
            await self.app.refresh()
            clock.return_value = 16.0
            self.app.update_preview()
            self.app.preview_value.set_text.assert_called_with("04:56")
            clock.return_value = 100.0
            self.app.update_preview()
            self.app.preview_value.set_text.assert_called_with("04:56")
            await self.app.refresh()
            self.app.preview_value.set_text.assert_called_with("04:52")
            self.app.preview_label.set_text.assert_called_with("TIMER · RUNNING")
            clock.return_value = 101.0
            self.app.update_preview()
            self.app.preview_value.set_text.assert_called_with("04:51")

    async def test_unlimited_countup_caps_at_device_maximum(self):
        self.app.status = parse_status(
            STATUS.replace("Mode=TIME", "Mode=TIMER")
            .replace("STOPPED:DOWN:00:00", "RUNNING:UP:99:58")
            .replace("TimerSetting=DOWN:0", "TimerSetting=UP:0")
        )
        self.app.status_received_at = 10.0
        self.app.timer_anchor_at = 10.0
        with patch("app.time.monotonic", return_value=12.0):
            self.app.update_preview()
        self.app.preview_value.set_text.assert_called_with("99:59")

    async def test_poll_failure_clears_interpolated_preview(self):
        self.app.status = parse_status(
            STATUS.replace("Mode=TIME", "Mode=TIMER")
            .replace("STOPPED:DOWN:00:00", "RUNNING:DOWN:05:00")
        )
        self.app.status_received_at = 10.0
        self.app.timer_anchor_at = 10.0
        self.app.transport.request.side_effect = RuntimeError("Status unavailable")
        await self.app.poll()
        self.assertIsNone(self.app.status)
        self.app.preview_value.set_text.assert_called_with("----")
        self.app.message.set_text.assert_called_with("Status unavailable")

    async def test_preview_freezes_for_nonrunning_or_disconnected_timer(self):
        for state in ("PAUSED", "STOPPED", "FINISHED"):
            with self.subTest(state=state):
                self.app.status = parse_status(
                    STATUS.replace("Mode=TIME", "Mode=TIMER")
                    .replace("STOPPED:DOWN:00:00", f"{state}:DOWN:05:00")
                )
                self.app.status_received_at = 10.0
                with patch("app.time.monotonic", return_value=12.0):
                    self.app.update_preview()
                self.app.preview_value.set_text.assert_called_with("05:00")
        self.app.status = parse_status(
            STATUS.replace("Mode=TIME", "Mode=TIMER")
            .replace("STOPPED:DOWN:00:00", "RUNNING:DOWN:05:00")
        )
        self.app.transport.connected = False
        with patch("app.time.monotonic", return_value=12.0):
            self.app.update_preview()
        self.app.preview_value.set_text.assert_called_with("05:00")
        self.app.disconnected("Bluetooth connection lost.")
        self.assertIsNone(self.app.status_received_at)
        self.assertIsNone(self.app.timer_anchor_at)
        self.app.preview_value.set_text.assert_called_with("----")

    async def test_refresh_reconciles_preview_and_restarts_interpolation(self):
        self.app.transport.request.side_effect = [
            STATUS.replace("Mode=TIME", "Mode=TIMER")
            .replace("STOPPED:DOWN:00:00", "RUNNING:DOWN:05:00"),
            STATUS.replace("Mode=TIME", "Mode=TIMER")
            .replace("STOPPED:DOWN:00:00", "PAUSED:DOWN:04:59"),
        ]
        with patch("app.time.monotonic") as clock:
            clock.return_value = 10.0
            await self.app.refresh()
            clock.return_value = 11.0
            self.app.update_preview()
            self.app.preview_value.set_text.assert_called_with("04:59")
            clock.return_value = 12.0
            await self.app.refresh()
            clock.return_value = 15.0
            self.app.update_preview()
            self.app.preview_value.set_text.assert_called_with("04:59")
            self.app.preview_label.set_text.assert_called_with("TIMER · PAUSED")
        self.assertEqual(self.app.transport.request.await_count, 2)

    async def test_matching_status_preserves_subsecond_phase(self):
        response = (
            STATUS.replace("Mode=TIME", "Mode=TIMER")
            .replace("STOPPED:DOWN:00:00", "RUNNING:DOWN:05:00")
        )
        self.app.transport.request.return_value = response
        with patch("app.time.monotonic") as clock:
            clock.return_value = 10.0
            await self.app.refresh()
            clock.return_value = 10.8
            await self.app.refresh()
            clock.return_value = 11.0
            self.app.update_preview()
            self.app.preview_value.set_text.assert_called_with("04:59")
            self.app.transport.request.return_value = response.replace("05:00", "04:55")
            clock.return_value = 11.2
            await self.app.refresh()
            self.app.preview_value.set_text.assert_called_with("04:55")
            clock.return_value = 12.2
            self.app.update_preview()
            self.app.preview_value.set_text.assert_called_with("04:54")

    async def test_running_timer_requires_confirmation(self):
        self.app.status = parse_status(STATUS.replace("STOPPED", "RUNNING"))
        self.app.timer_direction.value = "DOWN"
        self.app.minutes.value = 1
        self.app.seconds.value = 0
        self.app.command = AsyncMock()
        with patch("app.ui.dialog", return_value=Dialog(False)), \
             patch("app.ui.card"), patch("app.ui.row"), \
             patch("app.ui.label"), patch("app.ui.button"):
            await self.app.start_timer()
        self.app.command.assert_not_awaited()
        with patch("app.ui.dialog", return_value=Dialog(True)), \
             patch("app.ui.card"), patch("app.ui.row"), \
             patch("app.ui.label"), patch("app.ui.button"):
            await self.app.start_timer()
        self.app.command.assert_awaited_once_with("TIMER:START:DOWN:60")


if __name__ == "__main__":
    unittest.main()
