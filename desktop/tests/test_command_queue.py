import asyncio
import gc
import itertools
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
        self.transactions = []
        self.in_flight = 0
        self.max_in_flight = 0
        self.hold_command = None

    async def send(self, command):
        prefix, command = command.split(":", 1)
        transaction = int(prefix[1:])
        self.transactions.append(transaction)
        self.in_flight += 1
        self.max_in_flight = max(self.max_in_flight, self.in_flight)
        self.commands.append(command)
        if command == self.hold_command:
            self.in_flight -= 1
            return
        if command == "STATUS":
            await self.messages.put(f"@{transaction}:{STATUS}")
        elif command == "PING":
            await self.messages.put(f"@{transaction}:PONG")
        elif command == "INFO":
            await self.messages.put(
                f"@{transaction}:INFO:Device=BLE_7SEG_C3|Protocol=2|"
                "Capabilities=EVENT,REVISION,TXID|Boot=4A92C013"
            )
        elif command == "POWER:OFF":
            await self.messages.put(
                "EVENT:4A92C013:2|Device=BLE_7SEG_C3|Mode=TIME|Color=FF00FF|"
                "Bright=150|Counter=0|Power=off|TIMER:STOPPED:DOWN:00:00|"
                "CounterDirection=UP|CounterTarget=9999|TimerSetting=DOWN:0|"
                "Clock=set|Diagnostic=off"
            )
            await self.messages.put(f"@{transaction}:OK:POWER:off")
        elif command == "POWER:ON":
            await self.messages.put(f"@{transaction}:OK:POWER:on")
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

    async def test_score_step_timeout_reconciles_without_retry(self):
        self.transport.hold_command = "SCORE:LEFT:INC"
        with self.assertRaises(CommandTimeout):
            await self.worker.execute("SCORE:LEFT:INC", timeout=0.01)
        for _ in range(10):
            if "STATUS" in self.transport.commands:
                break
            await asyncio.sleep(0.01)
        self.assertEqual(self.transport.commands.count("SCORE:LEFT:INC"), 1)
        self.assertIn("STATUS", self.transport.commands)
        self.assertGreater(self.transport.transactions[0], 0)
        self.assertNotEqual(self.transport.transactions[0], self.transport.transactions[-1])

    async def test_late_response_cannot_complete_later_same_command(self):
        self.transport.hold_command = "POWER:OFF"
        with self.assertRaises(CommandTimeout):
            await self.worker.execute("POWER:OFF", timeout=0.01)
        old_id = self.transport.transactions[0]
        for _ in range(30):
            if "STATUS" in self.transport.commands and self.worker.idle:
                break
            await asyncio.sleep(0.01)
        later = asyncio.create_task(self.worker.execute("POWER:OFF"))
        for _ in range(30):
            if len(self.transport.transactions) >= 3:
                break
            await asyncio.sleep(0.001)
        new_id = self.transport.transactions[-1]
        self.assertNotEqual(old_id, new_id)
        with self.assertLogs("command_queue", level="WARNING") as logs:
            await self.transport.messages.put(f"@{old_id}:OK:POWER:off")
            await self.transport.messages.put(f"@{old_id}:ERROR:POWER:delayed")
            await asyncio.sleep(0.01)
        self.assertFalse(later.done())
        self.assertIn(f"transaction={old_id}", " ".join(logs.output))
        await self.transport.messages.put(f"@{new_id}:OK:POWER:off")
        self.assertEqual((await later).transaction_id, new_id)
        self.assertNotIn(old_id, [
            message.transaction_id for message in self.messages if message.kind == "OK"
        ])

    async def test_late_status_does_not_replace_authoritative_state(self):
        self.transport.hold_command = "STATUS"
        with self.assertRaises(CommandTimeout):
            await self.worker.execute("STATUS", timeout=0.01)
        old_id = self.transport.transactions[0]
        self.transport.hold_command = "PING"
        later = asyncio.create_task(self.worker.execute("PING"))
        await asyncio.sleep(0.01)
        previous = len(self.messages)
        await self.transport.messages.put(f"@{old_id}:{STATUS}")
        await asyncio.sleep(0.01)
        self.assertFalse(later.done())
        self.assertEqual(len(self.messages), previous)
        await self.transport.messages.put(f"@{self.transport.transactions[-1]}:PONG")
        await later

    async def test_same_id_wrong_response_is_a_protocol_error(self):
        self.transport.hold_command = "PING"
        request = asyncio.create_task(self.worker.execute("PING"))
        await asyncio.sleep(0.01)
        transaction = self.transport.transactions[-1]
        await self.transport.messages.put(f"@{transaction}:OK:POWER:off")
        with self.assertRaisesRegex(ValueError, "Unexpected response"):
            await request
        self.assertTrue(any(isinstance(error, ValueError) for error in self.errors))

    async def test_info_is_correlated_and_advertises_txid(self):
        info = await self.worker.execute("INFO")
        self.assertEqual(info.transaction_id, self.transport.transactions[-1])
        self.assertIn("TXID", info.capabilities)

    async def test_transaction_exhaustion_never_reuses_ids(self):
        self.worker._operation_ids = itertools.count(0xFFFFFFFF)
        result = await self.worker.execute("PING")
        self.assertEqual(result.transaction_id, 0xFFFFFFFF)
        with self.assertRaisesRegex(ConnectionLost, "exhausted"):
            await self.worker.execute("PING")
        self.worker.request_reconciliation()
        self.assertIsInstance(self.errors[-1], ConnectionLost)
        self.assertEqual(self.transport.transactions, [0xFFFFFFFF])

    async def test_transaction_ids_are_not_reused_by_new_worker(self):
        first = await self.worker.execute("PING")
        await self.worker.stop()
        other = CommandWorker(self.transport, self.messages.append, self.errors.append)
        other.start()
        try:
            second = await other.execute("PING")
            self.assertNotEqual(first.transaction_id, second.transaction_id)
        finally:
            await other.stop()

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
