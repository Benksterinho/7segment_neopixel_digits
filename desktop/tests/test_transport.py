import asyncio
import unittest
from unittest.mock import patch

from bleak.backends.device import BLEDevice

from ble_transport import BleTransport, ConnectionLost, Device, RX_UUID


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
        self.client.callback(None, bytearray(b"\nOK:POWER:off\nSTATUS:2\n"))
        self.assertEqual(await self.transport.next_message(), "EVENT:1")
        self.assertEqual(await self.transport.next_message(), "OK:POWER:off")
        self.assertEqual(await self.transport.next_message(), "STATUS:2")

    async def test_invalid_utf8_and_oversized_buffer_are_reported(self):
        self.client.callback(None, bytearray(b"\xff\n"))
        with self.assertRaisesRegex(ValueError, "UTF-8"):
            await self.transport.next_message()

        self.client.callback(None, bytearray(b"x" * 1025))
        with self.assertRaisesRegex(ValueError, "too long"):
            await self.transport.next_message()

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


if __name__ == "__main__":
    unittest.main()
