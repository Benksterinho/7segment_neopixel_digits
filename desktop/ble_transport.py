"""Serialized Nordic UART requests over BLE."""

import asyncio
from collections.abc import Callable
from dataclasses import dataclass
import sys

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
    def __init__(self, on_disconnect: Callable[[str], None]) -> None:
        self._on_disconnect = on_disconnect
        self._client = None
        self._pending = None
        self._buffer = bytearray()
        self._protocol_error = None
        self._lock = asyncio.Lock()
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
        if self._client is not None:
            raise RuntimeError("Disconnect the current device first.")
        client = BleakClient(device.native, disconnected_callback=self._disconnected)
        self._client = client
        try:
            await client.connect()
            self._protocol_error = None
            self._buffer.clear()
            await client.start_notify(TX_UUID, self._notification)
        except Exception:
            self._closing = True
            try:
                if client.is_connected:
                    await client.disconnect()
            finally:
                self._closing = False
                self._client = None
            raise

    def _disconnected(self, client: BleakClient) -> None:
        if client is not self._client:
            return
        self._client = None
        self._buffer.clear()
        if self._pending is not None and not self._pending.done():
            self._pending.set_exception(ConnectionLost("Bluetooth connection lost."))
        if not self._closing:
            self._on_disconnect("Bluetooth connection lost.")

    def _notification(self, _sender: object, data: bytearray) -> None:
        self._buffer.extend(data)
        if len(self._buffer) > 1024:
            self._protocol_error = "Device response is too long."
            if self._pending is not None and not self._pending.done():
                self._pending.set_exception(ConnectionLost(self._protocol_error))
            return
        while b"\n" in self._buffer:
            line, _, rest = self._buffer.partition(b"\n")
            self._buffer[:] = rest
            if self._pending is not None and not self._pending.done():
                try:
                    self._pending.set_result(line.decode("utf-8").rstrip("\r"))
                except UnicodeDecodeError:
                    self._pending.set_exception(
                        ConnectionLost("Device sent invalid UTF-8.")
                    )
            else:
                self._protocol_error = "Unexpected device response; reconnect."

    async def disconnect(self) -> None:
        client = self._client
        self._closing = True
        try:
            if client is not None and client.is_connected:
                await client.disconnect()
        finally:
            self._client = None
            self._buffer.clear()
            if self._pending is not None and not self._pending.done():
                self._pending.set_exception(ConnectionLost("Disconnected."))
            self._closing = False

    async def request(self, command: str, timeout: float = 5) -> str:
        if not command or "\n" in command or "\r" in command:
            raise ValueError("Invalid UART command.")
        payload = (command + "\n").encode("ascii")
        async with self._lock:
            client = self._client
            if client is None or not client.is_connected:
                raise ConnectionLost("Not connected.")
            if self._buffer or self._protocol_error:
                await self.disconnect()
                raise ConnectionLost("Unexpected device response; reconnect.")
            self._pending = asyncio.get_running_loop().create_future()
            try:
                for start in range(0, len(payload), 20):
                    await client.write_gatt_char(
                        RX_UUID, payload[start:start + 20], response=True
                    )
                line = await asyncio.wait_for(self._pending, timeout)
                name = command.split(":", 1)[0]
                if line.startswith(f"ERROR:{name}:"):
                    raise DeviceError(line.split(":", 2)[2])
                expected = (
                    line == "PONG" if command == "PING"
                    else line.startswith("INFO:Device=") if command == "STATUS"
                    else line.startswith(f"OK:{name}:")
                )
                if not expected or self._buffer or self._protocol_error:
                    raise ConnectionLost("Unexpected device response; reconnect.")
                return line
            except DeviceError:
                raise
            except TimeoutError as error:
                await self.disconnect()
                raise ConnectionLost(
                    "Device response timed out; command outcome is unknown. Reconnect."
                ) from error
            except asyncio.CancelledError:
                if not self._pending.done():
                    self._pending.cancel()
                await self.disconnect()
                raise
            except Exception:
                if not self._pending.done():
                    self._pending.cancel()
                await self.disconnect()
                raise
            finally:
                self._pending = None
