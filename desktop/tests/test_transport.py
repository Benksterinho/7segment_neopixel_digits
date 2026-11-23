import asyncio
import unittest
from unittest.mock import patch

from bleak.backends.device import BLEDevice

from ble_transport import BleTransport, ConnectionLost, Device, DeviceError, RX_UUID


STATUS = (
    "INFO:Device=BLE_7SEG_C3|Mode=TIME|Color=FF00FF|Bright=150|Counter=0|"
    "Power=on|TIMER:STOPPED:DOWN:00:00|CounterDirection=UP|"
    "CounterTarget=9999|TimerSetting=DOWN:0"
)


class FakeClient:
    def __init__(self, _device, disconnected_callback):
        self.disconnected_callback = disconnected_callback
        self.is_connected = False
        self.callback = None
        self.data = bytearray()
        self.commands = []
        self.responses = {"PING": "PONG", "STATUS": STATUS}
        self.write_sizes = []
        self.delay = 0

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
        if not self.data.endswith(b"\n"):
            return
        command = self.data.decode().strip()
        self.data.clear()
        self.commands.append(command)
        reply = self.responses.get(command)
        if reply is not None:
            await asyncio.sleep(self.delay)
            encoded = (reply + "\n").encode()
            for index in range(0, len(encoded), 7):
                self.callback(None, bytearray(encoded[index:index + 7]))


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

    async def test_fragmented_status_and_serialized_commands(self):
        self.client.delay = 0.01
        first, second = await asyncio.gather(
            self.transport.request("STATUS"), self.transport.request("PING")
        )
        self.assertEqual(first, STATUS)
        self.assertEqual(second, "PONG")
        self.assertEqual(self.client.commands, ["STATUS", "PING"])

    async def test_long_command_is_sent_in_ordered_chunks(self):
        command = "SYNC_TIME:1700000000"
        self.client.responses[command] = "OK:SYNC_TIME:1700000000"
        await self.transport.request(command)
        self.assertEqual(self.client.commands, [command])
        self.assertEqual(self.client.write_sizes, [20, 1])

    async def test_device_error_is_reported_without_disconnect(self):
        self.client.responses["TIMER:PAUSE"] = "ERROR:TIMER:Not running"
        with self.assertRaisesRegex(DeviceError, "Not running"):
            await self.transport.request("TIMER:PAUSE")
        self.assertTrue(self.transport.connected)
        self.assertEqual(await self.transport.request("PING"), "PONG")

    async def test_timeout_disconnects_to_prevent_stale_response(self):
        with self.assertRaisesRegex(ConnectionLost, "outcome is unknown"):
            await self.transport.request("COUNTER:NEXT", timeout=0.01)
        self.assertFalse(self.transport.connected)
        with self.assertRaises(ConnectionLost):
            await self.transport.request("PING")

    async def test_cancelled_request_disconnects_to_prevent_stale_response(self):
        task = asyncio.create_task(self.transport.request("COUNTER:NEXT"))
        await asyncio.sleep(0)
        task.cancel()
        with self.assertRaises(asyncio.CancelledError):
            await task
        self.assertFalse(self.transport.connected)

    async def test_unexpected_and_unsolicited_responses_disconnect(self):
        self.client.responses["PING"] = "OK:OTHER:wrong"
        with self.assertRaisesRegex(ConnectionLost, "Unexpected"):
            await self.transport.request("PING")
        self.assertFalse(self.transport.connected)

    async def test_remote_disconnect_fails_pending_request(self):
        task = asyncio.create_task(self.transport.request("COUNTER:NEXT"))
        await asyncio.sleep(0)
        self.client.is_connected = False
        self.client.disconnected_callback(self.client)
        with self.assertRaisesRegex(ConnectionLost, "connection lost"):
            await task
        self.assertFalse(self.transport.connected)
        self.assertEqual(self.disconnect_messages, ["Bluetooth connection lost."])


if __name__ == "__main__":
    unittest.main()
