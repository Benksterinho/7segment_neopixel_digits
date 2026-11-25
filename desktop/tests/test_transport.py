import asyncio
import unittest
from unittest.mock import patch

from bleak.backends.device import BLEDevice

from ble_transport import BleTransport, ConnectionLost, Device, DeviceError, RX_UUID


class FakeClient:
    def __init__(self, _device, disconnected_callback):
        self.disconnected_callback = disconnected_callback
        self.is_connected = False
        self.callback = None
        self.data = bytearray()
        self.commands = []
        self.write_sizes = []

    async def connect(self):
        self.is_connected = True

    async def start_notify(self, _uuid, callback):
        self.callback = callback

    async def disconnect(self):
        self.is_connected = False
        self.disconnected_callback(self)

    async def write_gatt_char(self, uuid, data, response):
        assert uuid == RX_UUID and response
        self.write_sizes.append(len(data))
        self.data.extend(data)
        if self.data.endswith(b"\n"):
            self.commands.append(self.data.decode("ascii").strip())
            self.data.clear()


class TransportTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.patch = patch("ble_transport.BleakClient", FakeClient)
        self.patch.start()
        self.addCleanup(self.patch.stop)
        self.disconnect_messages = []
        self.transport = BleTransport(self.disconnect_messages.append)
        await self.transport.connect(Device("test", BLEDevice("test", "test", {})))
        self.client = self.transport._client

    async def asyncTearDown(self):
        await self.transport.disconnect()

    async def test_send_uses_ordered_gatt_chunks(self):
        await self.transport.send("SYNC_TIME:1700000000")
        self.assertEqual(self.client.commands, ["SYNC_TIME:1700000000"])
        self.assertEqual(self.client.write_sizes, [20, 1])

    async def test_fragmented_and_multiple_newline_messages_are_buffered(self):
        self.client.callback(None, bytearray(b"EVENT:1"))
        self.client.callback(None, bytearray(b"\r\n@17:OK:POWER:off\nSTATUS:2\n"))
        self.assertEqual(await self.transport.next_message(), "EVENT:1")
        self.assertEqual(await self.transport.next_message(), "@17:OK:POWER:off")
        self.assertEqual(await self.transport.next_message(), "STATUS:2")

    async def test_multiple_large_complete_lines_in_one_notification(self):
        line = "x" * 600
        self.client.callback(None, bytearray(f"{line}\n{line}\n", "ascii"))
        self.assertEqual(await self.transport.next_message(), line)
        self.assertEqual(await self.transport.next_message(), line)

    async def test_invalid_utf8_and_oversized_buffer_are_reported(self):
        self.client.callback(None, bytearray(b"\xff\n"))
        with self.assertRaisesRegex(ValueError, "UTF-8"):
            await self.transport.next_message()

        self.client.callback(None, bytearray(b"x" * 1025))
        with self.assertRaisesRegex(ValueError, "too long"):
            await self.transport.next_message()

    async def test_notification_callback_failure_is_reported(self):
        with patch.object(self.transport, "_process_notification", side_effect=RuntimeError("boom")):
            with self.assertLogs("ble_transport", level="ERROR") as logs:
                self.client.callback(None, bytearray(b"data"))
            self.assertIn("ble_notification_callback_failure", " ".join(logs.output))
        with self.assertRaisesRegex(ValueError, "notification callback failed"):
            await self.transport.next_message()

    async def test_stale_client_notifications_are_ignored(self):
        stale_callback = self.client.callback
        self.client.is_connected = False
        self.client.disconnected_callback(self.client)
        with self.assertRaises(ConnectionLost):
            await self.transport.next_message()
        await self.transport.connect(Device("test", BLEDevice("test", "test", {})))
        stale_callback(None, bytearray(b"PONG\n"))
        self.transport._client.callback(None, bytearray(b"PONG\n"))
        self.assertEqual(await self.transport.next_message(), "PONG")
        self.assertTrue(self.transport._messages.empty())

    async def test_remote_disconnect_is_reported_and_clears_connection(self):
        self.client.is_connected = False
        self.client.disconnected_callback(self.client)
        with self.assertRaisesRegex(ConnectionLost, "connection lost"):
            await self.transport.next_message()
        self.assertFalse(self.transport.connected)
        self.assertEqual(self.disconnect_messages, ["Bluetooth connection lost."])

    async def test_cancelled_write_lock_does_not_create_response_owner(self):
        await self.transport._write_lock.acquire()
        task = asyncio.create_task(self.transport.send("POWER:OFF"))
        await asyncio.sleep(0)
        task.cancel()
        with self.assertRaises(asyncio.CancelledError):
            await task
        self.transport._write_lock.release()
        self.assertEqual(self.client.commands, [])
        self.assertTrue(self.transport.connected)

    async def test_another_tab_cannot_connect_to_same_display(self):
        other = BleTransport(lambda _message: None)
        device = Device("test", BLEDevice("TEST", "test", {}))
        with self.assertRaisesRegex(DeviceError, "another.*tab"):
            await other.connect(device)
        self.assertTrue(self.transport.connected)

        await self.transport.disconnect()
        await other.connect(device)
        self.assertTrue(other.connected)
        await other.disconnect()

    async def test_failed_connection_releases_display_for_another_tab(self):
        await self.transport.disconnect()
        device = Device("test", BLEDevice("test", "test", {}))
        with patch.object(FakeClient, "start_notify", side_effect=RuntimeError("failed")):
            with self.assertRaisesRegex(RuntimeError, "failed"):
                await self.transport.connect(device)
        other = BleTransport(lambda _message: None)
        await other.connect(device)
        self.assertTrue(other.connected)
        await other.disconnect()

    async def test_remote_disconnect_releases_display_for_another_tab(self):
        self.client.is_connected = False
        self.client.disconnected_callback(self.client)
        other = BleTransport(lambda _message: None)
        await other.connect(Device("test", BLEDevice("test", "test", {})))
        self.assertTrue(other.connected)
        await other.disconnect()

    async def test_connection_in_progress_is_reserved_and_cancel_releases_it(self):
        await self.transport.disconnect()
        started = asyncio.Event()
        device = Device("test", BLEDevice("test", "test", {}))
        other = BleTransport(lambda _message: None)

        async def delayed_connect(_client):
            started.set()
            await asyncio.Event().wait()

        with patch.object(FakeClient, "connect", delayed_connect):
            task = asyncio.create_task(self.transport.connect(device))
            await started.wait()
            with self.assertRaisesRegex(DeviceError, "another.*tab"):
                await other.connect(device)
            task.cancel()
            with self.assertRaises(asyncio.CancelledError):
                await task

        await other.connect(device)
        self.assertTrue(other.connected)
        await other.disconnect()

    async def test_other_displays_can_connect_independently(self):
        other = BleTransport(lambda _message: None)
        await other.connect(Device("other", BLEDevice("other", "other", {})))
        self.assertTrue(self.transport.connected)
        self.assertTrue(other.connected)
        await other.disconnect()

    async def test_display_remains_reserved_until_disconnect_finishes(self):
        started = asyncio.Event()
        finish = asyncio.Event()

        async def delayed_disconnect():
            self.client.is_connected = False
            self.client.disconnected_callback(self.client)
            started.set()
            await finish.wait()

        self.client.disconnect = delayed_disconnect
        closing = asyncio.create_task(self.transport.disconnect())
        await started.wait()
        other = BleTransport(lambda _message: None)
        device = Device("test", BLEDevice("test", "test", {}))
        with self.assertRaisesRegex(DeviceError, "another.*tab"):
            await other.connect(device)
        finish.set()
        await closing
        await other.connect(device)
        await other.disconnect()


if __name__ == "__main__":
    unittest.main()
