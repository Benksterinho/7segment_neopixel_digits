"""Serialized BLE request worker and asynchronous response dispatcher."""

import asyncio
from dataclasses import dataclass
import itertools
import logging
import time
from collections.abc import Callable

from ble_transport import BleTransport, ConnectionLost, DeviceError
from protocol import ProtocolMessage, parse_message


class CommandTimeout(ConnectionLost):
    """A command may have executed, but its response was not received."""


class ProtocolIncompatible(ConnectionLost):
    """The connected device does not advertise the required protocol."""


@dataclass
class _WorkItem:
    operation_id: int
    command: str
    expected_kind: str
    future: asyncio.Future[ProtocolMessage] | None
    enqueued_at: float
    timeout: float
    reconciliation: bool = False
    retry_safe: bool = False
    reconcile_on_failure: bool = True
    response: asyncio.Future[ProtocolMessage] | None = None


class CommandWorker:
    _process_operation_ids = itertools.count(1)

    def __init__(
        self,
        transport: BleTransport,
        on_message: Callable[[ProtocolMessage], None],
        on_error: Callable[[Exception], None],
        timeout: float = 5.0,
    ) -> None:
        self._transport = transport
        self._on_message = on_message
        self._on_error = on_error
        self._timeout = timeout
        self._queue: asyncio.PriorityQueue[
            tuple[int, int, _WorkItem]
        ] = asyncio.PriorityQueue()
        self._sequence = itertools.count()
        self._operation_ids = self._process_operation_ids
        self._reader_task: asyncio.Task | None = None
        self._worker_task: asyncio.Task | None = None
        self._inflight: _WorkItem | None = None
        self._started = False
        self._stopping = False
        self._reconciliation_required = False
        self._reconciliation_queued = False
        self._session_id = f"{time.monotonic_ns():x}"
        self._log = logging.getLogger(__name__)

    @property
    def in_flight(self) -> bool:
        return self._inflight is not None

    @property
    def in_flight_command(self) -> str | None:
        return self._inflight.command if self._inflight is not None else None

    @property
    def queue_depth(self) -> int:
        return self._queue.qsize()

    @property
    def idle(self) -> bool:
        return not self.in_flight and self.queue_depth == 0

    @property
    def diagnostic_context(self) -> str:
        item = self._inflight
        return (
            f"session={self._session_id} operation={item.operation_id} "
            f"transaction={item.operation_id} command={item.command}"
            if item is not None
            else f"session={self._session_id} operation=- transaction=- command=-"
        )

    @property
    def reconciliation_pending(self) -> bool:
        return (
            self._reconciliation_required or self._reconciliation_queued
            or (self._inflight is not None and self._inflight.reconciliation)
        )

    def _next_operation_id(self) -> int:
        operation_id = next(self._operation_ids)
        if operation_id > 0xFFFFFFFF:
            raise ConnectionLost("BLE transaction IDs exhausted; restart the desktop app.")
        return operation_id

    def start(self) -> None:
        if self._started:
            return
        self._started = True
        self._stopping = False
        self._reader_task = asyncio.create_task(self._read_messages())
        self._worker_task = asyncio.create_task(self._run())

    async def execute(
        self,
        command: str,
        timeout: float | None = None,
        priority: int = 10,
    ) -> ProtocolMessage:
        if not self._started or self._stopping:
            raise ConnectionLost("BLE command worker is not running.")
        if not command or "\n" in command or "\r" in command:
            raise ValueError("Invalid UART command.")
        loop = asyncio.get_running_loop()
        future: asyncio.Future[ProtocolMessage] = loop.create_future()
        item = _WorkItem(
            operation_id=self._next_operation_id(),
            command=command,
            expected_kind=self._expected_kind(command),
            future=future,
            enqueued_at=time.monotonic(),
            timeout=self._timeout if timeout is None else timeout,
            retry_safe=self._retry_safe(command),
            reconcile_on_failure=command != "STATUS",
        )
        await self._queue.put((priority, next(self._sequence), item))
        return await future

    def request_reconciliation(self, priority: int = 100) -> None:
        if (
            not self._started
            or self._stopping
            or self._reconciliation_queued
        ):
            return
        try:
            operation_id = self._next_operation_id()
        except ConnectionLost as error:
            self._on_error(error)
            self._fail_inflight(error)
            return
        self._reconciliation_queued = True
        item = _WorkItem(
            operation_id=operation_id,
            command="STATUS",
            expected_kind="STATUS",
            future=None,
            enqueued_at=time.monotonic(),
            timeout=self._timeout,
            reconciliation=True,
            retry_safe=True,
            reconcile_on_failure=False,
        )
        self._queue.put_nowait((priority, next(self._sequence), item))

    async def stop(self) -> None:
        self._stopping = True
        self._fail_inflight(ConnectionLost("Disconnected."))
        for task in (self._reader_task, self._worker_task):
            if task is not None:
                task.cancel()
        tasks = [task for task in (self._reader_task, self._worker_task) if task]
        if tasks:
            await asyncio.gather(*tasks, return_exceptions=True)
        self._reader_task = None
        self._worker_task = None
        self._started = False
        self._inflight = None
        while not self._queue.empty():
            _, _, item = self._queue.get_nowait()
            if item.future is not None and not item.future.done():
                item.future.set_exception(ConnectionLost("Disconnected."))
        self._reconciliation_queued = False

    async def _read_messages(self) -> None:
        try:
            while not self._stopping:
                try:
                    line = await self._transport.next_message()
                    message = parse_message(line)
                except ValueError as error:
                    self._reconciliation_required = True
                    self._on_error(error)
                    if self._inflight is None or self._inflight.command != "STATUS":
                        self.request_reconciliation(priority=0)
                    continue
                except ConnectionLost as error:
                    self._on_error(error)
                    self._fail_inflight(error)
                    return

                self._log.info(
                    "ble_rx session=%s at=%.6f kind=%s transaction=%s revision=%s",
                    self._session_id,
                    time.monotonic(),
                    message.kind,
                    message.transaction_id,
                    message.snapshot.revision if message.snapshot else "-",
                )
                if message.kind == "EVENT":
                    self._on_message(message)
                    if self._reconciliation_required:
                        self.request_reconciliation(priority=0)
                    continue
                item = self._inflight
                if message.transaction_id is None:
                    error = ProtocolIncompatible(
                        "This display firmware is incompatible. Install TXID-capable protocol v2 firmware."
                    )
                    self._log.warning("ble_protocol_mismatch session=%s message=%s",
                                      self._session_id, message.raw)
                    self._on_error(error)
                    self._fail_inflight(error)
                    continue
                if (
                    item is not None and message.transaction_id == item.operation_id
                    and (item.response is None or item.response.done())
                ):
                    self._log.warning(
                        "ble_late_or_unmatched session=%s operation=%s transaction=%s message=%s",
                        self._session_id, item.operation_id,
                        message.transaction_id, message.raw,
                    )
                    continue
                if item is None or not self._matches(item, message):
                    if item is not None and message.transaction_id == item.operation_id:
                        error = ValueError(f"Unexpected response for transaction {item.operation_id}: {message.raw}")
                        self._log.warning("ble_protocol_error %s error=%s",
                                          self.diagnostic_context, error)
                        self._reconciliation_required = True
                        self._on_error(error)
                        if item.response is not None and not item.response.done():
                            item.response.set_exception(error)
                        continue
                    self._log.warning(
                        "ble_late_or_unmatched session=%s operation=%s transaction=%s message=%s",
                        self._session_id,
                        item.operation_id if item else "-",
                        message.transaction_id,
                        message.raw,
                    )
                    continue
                if item.response is None or item.response.done():
                    self._log.warning(
                        "ble_late_or_unmatched session=%s operation=%s transaction=%s message=%s",
                        self._session_id, item.operation_id,
                        message.transaction_id, message.raw,
                    )
                    continue
                self._on_message(message)
                if message.kind == "STATUS":
                    self._reconciliation_required = False
                if message.kind == "ERROR":
                    item.response.set_exception(DeviceError(message.data))
                else:
                    item.response.set_result(message)
        except asyncio.CancelledError:
            raise

    async def _run(self) -> None:
        while not self._stopping:
            _, _, item = await self._queue.get()
            if item.reconciliation:
                self._reconciliation_queued = False
            if self._reconciliation_required and item.command != "STATUS":
                try:
                    await self._transact(
                        _WorkItem(
                            operation_id=self._next_operation_id(),
                            command="STATUS",
                            expected_kind="STATUS",
                            future=None,
                            enqueued_at=time.monotonic(),
                            timeout=self._timeout,
                            reconciliation=True,
                            retry_safe=True,
                            reconcile_on_failure=False,
                        )
                    )
                    self._reconciliation_required = False
                except Exception as error:
                    self._log.warning(
                        "ble_failed session=%s operation=%d command=%s error=%s:%s "
                        "queue_depth=%d reconciliation=%s",
                        self._session_id,
                        item.operation_id,
                        item.command.split(":", 1)[0],
                        type(error).__name__,
                        error,
                        self.queue_depth,
                        item.reconciliation,
                    )
                    if item.future is not None and not item.future.done():
                        item.future.set_exception(error)
                    self._on_error(error)
                    continue
            try:
                result = await self._transact(item)
                if item.future is not None and not item.future.done():
                    item.future.set_result(result)
            except asyncio.CancelledError:
                if item.future is not None and not item.future.done():
                    item.future.cancel()
                raise
            except Exception as error:
                self._inflight = item
                self._log.warning(
                    "ble_transaction_failed %s queue_depth=%d reconciliation=%s error=%s:%s",
                    self.diagnostic_context, self.queue_depth,
                    self.reconciliation_pending, type(error).__name__, error,
                )
                if item.future is not None and not item.future.done():
                    item.future.set_exception(error)
                self._on_error(error)
                if item.reconcile_on_failure and not isinstance(error, DeviceError):
                    self._reconciliation_required = True
                    self.request_reconciliation(priority=0)
            finally:
                self._inflight = None

    async def _transact(self, item: _WorkItem) -> ProtocolMessage:
        name = item.command.split(":", 1)[0]
        loop = asyncio.get_running_loop()
        response: asyncio.Future[ProtocolMessage] = loop.create_future()
        item.response = response
        self._inflight = item
        sent_at = time.monotonic()
        self._log.info(
            "ble_tx session=%s operation=%d transaction=%d command=%s queued_at=%.6f sent_at=%.6f "
            "queue_depth=%d retry_safe=%s",
            self._session_id,
            item.operation_id,
            item.operation_id,
            name,
            item.enqueued_at,
            sent_at,
            self.queue_depth,
            item.retry_safe,
        )
        try:
            await self._transport.send(f"@{item.operation_id}:{item.command}")
            result = await asyncio.wait_for(response, item.timeout)
            self._log.info(
                "ble_done session=%s operation=%d command=%s completed_at=%.6f",
                self._session_id,
                item.operation_id,
                name,
                time.monotonic(),
            )
            return result
        except TimeoutError as error:
            self._reconciliation_required = True
            self._log.warning(
                "ble_timeout session=%s operation=%d transaction=%d command=%s queue_depth=%d",
                self._session_id, item.operation_id, item.operation_id,
                item.command, self.queue_depth,
            )
            raise CommandTimeout(
                f"Response timed out for {name}; command outcome is unknown."
            ) from error
        except Exception as error:
            self._log.warning(
                "ble_transaction_exception session=%s operation=%d transaction=%d "
                "command=%s error=%s:%s",
                self._session_id, item.operation_id, item.operation_id,
                item.command, type(error).__name__, error,
            )
            raise
        finally:
            self._inflight = None
            item.response = None
            if not response.done():
                response.cancel()
            elif not response.cancelled():
                response.exception()

    def _fail_inflight(self, error: Exception) -> None:
        item = self._inflight
        if item is not None:
            for future in (item.future, item.response):
                if future is not None and not future.done():
                    future.set_exception(error)

    @staticmethod
    def _matches(item: _WorkItem, message: ProtocolMessage) -> bool:
        if message.transaction_id != item.operation_id:
            return False
        name = item.command.split(":", 1)[0].upper()
        if message.kind == "ERROR" and message.command == "COMMAND":
            return True
        if message.kind == "ERROR" and message.command == name:
            return True
        if item.expected_kind != "OK/ERROR":
            return message.kind == item.expected_kind
        return message.kind in ("OK", "ERROR") and message.command == name

    @staticmethod
    def _expected_kind(command: str) -> str:
        command = command.upper()
        if command in ("STATUS", "INFO", "PING", "MODES", "DIAGLOG"):
            return {
                "STATUS": "STATUS",
                "INFO": "INFO",
                "PING": "PONG",
                "MODES": "MODES",
                "DIAGLOG": "DIAGLOG",
            }[command]
        return "OK/ERROR"

    @staticmethod
    def _retry_safe(command: str) -> bool:
        name, _, data = command.partition(":")
        if name in ("STATUS", "INFO", "PING", "MODES", "DIAGLOG"):
            return True
        if command == "TIMER:STATUS":
            return True
        if name in ("COLOR", "BRIGHT"):
            return True
        if name == "POWER" and data in ("ON", "OFF", "1", "0"):
            return True
        if name == "MODE" and data in ("TIME", "COUNTER", "TIMER", "OFF"):
            return True
        if name == "COUNTER" and data.isascii() and data.isdigit():
            return True
        if command in ("TIMER:STOP", "DIAG:STOP"):
            return True
        return False
