import asyncio
import gc
import unittest

from ble_transport import ConnectionLost
from command_queue import CommandTimeout, CommandWorker


STATUS = (
    "STATUS:4A92C013:1|Device=BLE_7SEG_C3|Mode=TIME|Color=FF00FF|Bright=150|"
    "Counter=0|Power=on|TIMER:STOPPED:DOWN:00:00|CounterDirection=UP|"
    "CounterTarget=9999|TimerSetting=DOWN:0|Clock=set|Diagnostic=off"
)


class FakeTransport:
    def __init__(self):
        self.messages = asyncio.Queue()
        self.commands = []
        self.in_flight = 0
        self.max_in_flight = 0
        self.hold_command = None

    async def send(self, command):
        self.in_flight += 1
        self.max_in_flight = max(self.max_in_flight, self.in_flight)
        self.commands.append(command)
        if command == self.hold_command:
            self.in_flight -= 1
            return
        if command == "STATUS":
            await self.messages.put(STATUS)
        elif command == "PING":
            await self.messages.put("PONG")
        elif command == "POWER:OFF":
            await self.messages.put(
                "EVENT:4A92C013:2|Device=BLE_7SEG_C3|Mode=TIME|Color=FF00FF|"
                "Bright=150|Counter=0|Power=off|TIMER:STOPPED:DOWN:00:00|"
                "CounterDirection=UP|CounterTarget=9999|TimerSetting=DOWN:0|"
                "Clock=set|Diagnostic=off"
            )
            await self.messages.put("OK:POWER:off")
        elif command == "POWER:ON":
            await self.messages.put("OK:POWER:on")
            await self.messages.put(
                "EVENT:4A92C013:3|Device=BLE_7SEG_C3|Mode=TIME|Color=FF00FF|"
                "Bright=150|Counter=0|Power=on|TIMER:STOPPED:DOWN:00:00|"
                "CounterDirection=UP|CounterTarget=9999|TimerSetting=DOWN:0|"
                "Clock=set|Diagnostic=off"
            )
        elif command == "COUNTER:NEXT":
            return
        self.in_flight -= 1

    async def next_message(self):
        message = await self.messages.get()
        if isinstance(message, Exception):
            raise message
        return message


class CommandQueueTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.transport = FakeTransport()
        self.messages = []
        self.errors = []
        self.worker = CommandWorker(
            self.transport, self.messages.append, self.errors.append, timeout=0.1
        )
        self.worker.start()

    async def asyncTearDown(self):
        await self.worker.stop()

    async def test_commands_are_ordered_and_only_one_is_in_flight(self):
        first = asyncio.create_task(self.worker.execute("STATUS"))
        second = asyncio.create_task(self.worker.execute("PING"))
        await asyncio.gather(first, second)
        self.assertEqual(self.transport.commands, ["STATUS", "PING"])
        self.assertEqual(self.transport.max_in_flight, 1)

    async def test_event_and_command_response_are_dispatched_independently(self):
        result = await self.worker.execute("POWER:OFF")
        self.assertEqual(result.kind, "OK")
        self.assertEqual([message.kind for message in self.messages], ["EVENT", "OK"])

        result = await self.worker.execute("POWER:ON")
        self.assertEqual(result.kind, "OK")
        self.assertEqual(
            [message.kind for message in self.messages],
            ["EVENT", "OK", "OK", "EVENT"],
        )

    async def test_malformed_notification_queues_status_reconciliation(self):
        await self.transport.messages.put("NOT_A_PROTOCOL_MESSAGE")
        for _ in range(10):
            if "STATUS" in self.transport.commands:
                break
            await asyncio.sleep(0.01)
        self.assertIn("STATUS", self.transport.commands)
        self.assertTrue(self.errors)

    async def test_uncertain_timeout_queues_status_without_replaying_mutation(self):
        self.transport.hold_command = "COUNTER:NEXT"
        with self.assertRaises(CommandTimeout):
            await self.worker.execute("COUNTER:NEXT", timeout=0.01)
        for _ in range(10):
            if "STATUS" in self.transport.commands:
                break
            await asyncio.sleep(0.01)
        self.assertEqual(self.transport.commands.count("COUNTER:NEXT"), 1)
        self.assertIn("STATUS", self.transport.commands)

    async def test_disconnect_fails_inflight_and_queued_operations(self):
        self.transport.hold_command = "COUNTER:NEXT"
        active = asyncio.create_task(
            self.worker.execute("COUNTER:NEXT", timeout=5)
        )
        await asyncio.sleep(0)
        queued = asyncio.create_task(self.worker.execute("PING"))
        await asyncio.sleep(0)
        await self.worker.stop()
        with self.assertRaises(ConnectionLost):
            await active
        with self.assertRaises(ConnectionLost):
            await queued

    async def test_disconnect_during_send_does_not_leak_response_exception(self):
        started = asyncio.Event()

        async def blocked_send(_command):
            started.set()
            await asyncio.Event().wait()

        self.transport.send = blocked_send
        loop = asyncio.get_running_loop()
        previous_handler = loop.get_exception_handler()
        unhandled = []
        loop.set_exception_handler(lambda _loop, context: unhandled.append(context))
        try:
            active = asyncio.create_task(self.worker.execute("BRIGHT:100"))
            await started.wait()
            await self.transport.messages.put(ConnectionLost("Bluetooth connection lost."))
            with self.assertRaises(ConnectionLost):
                await active
            await self.worker.stop()
            gc.collect()
            await asyncio.sleep(0)
            self.assertFalse(unhandled, unhandled)
        finally:
            loop.set_exception_handler(previous_handler)


if __name__ == "__main__":
    unittest.main()
