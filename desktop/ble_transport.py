"""Nordic UART connection and newline-framed BLE byte transport."""

import asyncio
from collections.abc import Callable
from dataclasses import dataclass
import sys
import logging

from bleak import BleakClient, BleakScanner
from bleak.backends.device import BLEDevice


SERVICE_UUID = "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
RX_UUID = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
TX_UUID = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"


class DeviceError(Exception):
    pass


class ConnectionLost(Exception):
    pass


@dataclass
class Device:
    label: str
    native: BLEDevice


class BleTransport:
    _claimed_devices: dict[str, "BleTransport"] = {}

    def __init__(self, on_disconnect: Callable[[str], None]) -> None:
        self._on_disconnect = on_disconnect
        self._client = None
        self._device_key: str | None = None
        self._buffer = bytearray()
        self._messages: asyncio.Queue[str | Exception] = asyncio.Queue()
        self._write_lock = asyncio.Lock()
        self._closing = False

    @property
    def connected(self) -> bool:
        return self._client is not None and self._client.is_connected

    @staticmethod
    async def scan() -> list[Device]:
        discovered = await BleakScanner.discover(
            timeout=8, return_adv=True, service_uuids=[SERVICE_UUID]
        )
        devices = []
        for device, advertisement in discovered.values():
            uuids = {uuid.lower() for uuid in advertisement.service_uuids}
            if SERVICE_UUID in uuids:
                name = advertisement.local_name or device.name or "Nordic UART device"
                devices.append(Device(f"{name} ({device.address})", device))
        if sys.platform == "linux":
            addresses = {device.native.address.lower() for device in devices}
            for device in await BleTransport._bluez_cached_devices():
                if device.native.address.lower() not in addresses:
                    devices.append(device)
                    addresses.add(device.native.address.lower())
        return sorted(devices, key=lambda device: device.label.casefold())

    @staticmethod
    async def _bluez_cached_devices() -> list[Device]:
        from dbus_fast import BusType, Message, MessageType
        from dbus_fast.aio import MessageBus

        bus = await MessageBus(bus_type=BusType.SYSTEM).connect()
        try:
            reply = await bus.call(Message(
                destination="org.bluez",
                path="/",
                interface="org.freedesktop.DBus.ObjectManager",
                member="GetManagedObjects",
            ))
            if reply.message_type == MessageType.ERROR:
                raise RuntimeError(f"Could not read BlueZ devices: {reply.error_name}")
            devices = []
            for path, interfaces in reply.body[0].items():
                props = interfaces.get("org.bluez.Device1")
                if not props or "Address" not in props or "UUIDs" not in props:
                    continue
                if SERVICE_UUID not in {uuid.lower() for uuid in props["UUIDs"].value}:
                    continue
                address = props["Address"].value
                name = props["Name"].value if "Name" in props else "Nordic UART device"
                native = BLEDevice(address, name, {"path": path})
                devices.append(Device(
                    f"{name} ({address}) — previously seen; availability unknown", native
                ))
            return devices
        finally:
            bus.disconnect()

    async def connect(self, device: Device) -> None:
        if self._client is not None or self._device_key is not None or self._closing:
            raise RuntimeError("Disconnect the current device first.")
        key = device.native.address.casefold()
        if key in self._claimed_devices:
            raise DeviceError("This display is already in use by another app tab.")
        self._claimed_devices[key] = self
        self._device_key = key
        client = None
        try:
            client = BleakClient(device.native, disconnected_callback=self._disconnected)
            self._client = client
            await client.connect()
            self._buffer.clear()
            while not self._messages.empty():
                self._messages.get_nowait()
            # A stale client's subscription can outlive a lost connection and
            # would otherwise feed duplicate chunks into this buffer.
            def notify(sender: object, data: bytearray, owner=client) -> None:
                if owner is self._client:
                    self._notification(sender, data)

            await client.start_notify(TX_UUID, notify)
            if not client.is_connected:
                raise ConnectionLost("Bluetooth connection lost during setup.")
        except (Exception, asyncio.CancelledError):
            self._closing = True
            try:
                if client is not None and client.is_connected:
                    await client.disconnect()
            finally:
                self._closing = False
                self._client = None
                self._release_device()
            raise

    def _release_device(self) -> None:
        key = self._device_key
        if key is not None and self._claimed_devices.get(key) is self:
            del self._claimed_devices[key]
        self._device_key = None

    def _disconnected(self, client: BleakClient) -> None:
        if client is not self._client:
            return
        logging.getLogger(__name__).info(
            "ble_transport_disconnect callback_client=%r closing=%s",
            client, self._closing,
        )
        self._client = None
        self._buffer.clear()
        self._messages.put_nowait(ConnectionLost("Bluetooth connection lost."))
        if not self._closing:
            self._release_device()
            self._on_disconnect("Bluetooth connection lost.")

    def _notification(self, _sender: object, data: bytearray) -> None:
        try:
            self._process_notification(data)
        except Exception as error:
            logging.getLogger(__name__).exception("ble_notification_callback_failure")
            self._messages.put_nowait(ValueError(f"BLE notification callback failed: {error}"))

    def _process_notification(self, data: bytearray) -> None:
        self._buffer.extend(data)
        while b"\n" in self._buffer:
            line, _, rest = self._buffer.partition(b"\n")
            self._buffer[:] = rest
            if len(line) > 1024:
                self._messages.put_nowait(ValueError("Device message is too long."))
                continue
            try:
                self._messages.put_nowait(line.decode("utf-8").rstrip("\r"))
            except UnicodeDecodeError as error:
                self._messages.put_nowait(
                    ValueError(f"Device sent invalid UTF-8: {error}")
                )
        if len(self._buffer) > 1024:
            self._buffer.clear()
            self._messages.put_nowait(ValueError("Device message is too long."))

    async def send(self, command: str) -> None:
        if not command or "\n" in command or "\r" in command:
            raise ValueError("Invalid UART command.")
        payload = (command + "\n").encode("ascii")
        async with self._write_lock:
            client = self._client
            if client is None or not client.is_connected:
                raise ConnectionLost("Not connected.")
            try:
                for start in range(0, len(payload), 20):
                    await client.write_gatt_char(
                        RX_UUID, payload[start:start + 20], response=True
                    )
            except Exception as error:
                logging.getLogger(__name__).exception("ble_transport_write_exception")
                raise ConnectionLost("Bluetooth communication failed.") from error

    async def next_message(self) -> str:
        message = await self._messages.get()
        if isinstance(message, Exception):
            raise message
        return message

    async def disconnect(self) -> None:
        client = self._client
        self._closing = True
        try:
            if client is not None and client.is_connected:
                await client.disconnect()
        finally:
            self._client = None
            self._buffer.clear()
            self._messages.put_nowait(ConnectionLost("Disconnected."))
            self._release_device()
            self._closing = False
