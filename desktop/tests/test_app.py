import unittest
from unittest.mock import AsyncMock, MagicMock, patch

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
        self.app.busy = False
        self.app.controls = [MagicMock()]
        for name in (
            "connection", "message", "summary", "timer_status", "counter_status",
            "display_status", "scan_button", "device_select", "connect_button",
            "disconnect_button", "timer_direction", "minutes", "seconds",
            "counter_direction", "endpoint", "color", "brightness",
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
