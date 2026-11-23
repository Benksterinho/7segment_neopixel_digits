"""Local browser interface for the BLE facilitator display."""

import asyncio
import time

from nicegui import ui

from ble_transport import BleTransport, DeviceError
from protocol import Status, brightness_command, brightness_percent, color_command, counter_start
from protocol import parse_status, timer_start


class Facilitator:
    def __init__(self) -> None:
        self.transport = BleTransport(self.disconnected)
        self.devices = []
        self.status: Status | None = None
        self.busy = False
        self.controls = []
        self.build()
        ui.context.client.on_delete(self.close)
        ui.timer(2, self.poll, immediate=False)

    def build(self) -> None:
        ui.label("Facilitator display").classes("text-h4")
        ui.label("Bluetooth control · this computer only").classes("text-subtitle1")
        self.connection = ui.label("Disconnected").classes("text-weight-medium")
        self.message = ui.label("").classes("text-negative")
        with ui.row().classes("items-end"):
            self.scan_button = ui.button("Scan", on_click=self.scan)
            self.device_select = ui.select(
                {}, label="Display", on_change=self.update_controls
            ).classes("min-w-64")
            self.connect_button = ui.button("Connect", on_click=self.connect)
            self.disconnect_button = ui.button("Disconnect", on_click=self.disconnect)

        self.summary = ui.label("Connect to a display to see its status.")
        with ui.row().classes("w-full items-start"):
            with ui.card().classes("min-w-72"):
                ui.label("Timer").classes("text-h6")
                self.timer_status = ui.label("Not connected")
                self.timer_direction = ui.select(
                    {"DOWN": "Count down", "UP": "Count up"},
                    label="Direction", value="DOWN",
                )
                with ui.row():
                    self.minutes = ui.number(
                        "Minutes", value=5, min=0, max=99, precision=0
                    ).classes("w-24")
                    self.seconds = ui.number(
                        "Seconds", value=0, min=0, max=59, precision=0
                    ).classes("w-24")
                ui.label("Count up with 00:00 for no chosen target.").classes("text-caption")
                with ui.row():
                    self.add_button("Start", self.start_timer)
                    self.add_button("Pause", lambda: self.command("TIMER:PAUSE"))
                    self.add_button("Resume", lambda: self.command("TIMER:RESUME"))
                    self.add_button("Stop / acknowledge", lambda: self.command("TIMER:STOP"))
            with ui.card().classes("min-w-72"):
                ui.label("Counter").classes("text-h6")
                self.counter_status = ui.label("Not connected")
                self.counter_direction = ui.select(
                    {"UP": "Count up", "DOWN": "Count down"},
                    label="Direction", value="UP",
                )
                self.endpoint = ui.number(
                    "Endpoint", value=10, min=1, max=9999, precision=0
                )
                with ui.row():
                    self.add_button("Set up counter", self.start_counter)
                    self.add_button("Next", lambda: self.command("COUNTER:NEXT"))
            with ui.card().classes("min-w-72"):
                ui.label("Clock and display").classes("text-h6")
                self.display_status = ui.label("Not connected")
                with ui.row():
                    self.add_button("Show clock", lambda: self.command("MODE:TIME"))
                    self.add_button("Sync clock", self.sync_clock)
                self.color = ui.color_input("Color", value="#FF00FF", preview=True)
                self.add_button("Apply color", self.apply_color)
                ui.label("Brightness (%)")
                self.brightness = ui.slider(
                    min=0, max=100, step=1, value=70
                ).props("label label-always").classes("w-full")
                self.add_button("Apply brightness", self.apply_brightness)
                with ui.row():
                    self.add_button("Test LEDs", lambda: self.command("DIAG:START"))
                    self.add_button("Stop LED test", lambda: self.command("DIAG:STOP"))
                ui.label("LED test shows dim red for 30 seconds.").classes("text-caption")
                with ui.row():
                    self.add_button("Power on", lambda: self.command("POWER:ON"))
                    self.add_button("Power off", lambda: self.command("POWER:OFF"))
                ui.label("Power off does not stop a timer.").classes("text-caption")
        self.update_controls()

    def add_button(self, label: str, action) -> None:
        self.controls.append(ui.button(label, on_click=action))

    def update_controls(self) -> None:
        connected = self.transport.connected
        for control in self.controls:
            control.set_enabled(connected and not self.busy and self.status is not None)
        for control in (
            self.timer_direction, self.minutes, self.seconds, self.counter_direction,
            self.endpoint, self.color, self.brightness,
        ):
            control.set_enabled(connected and not self.busy and self.status is not None)
        self.scan_button.set_enabled(not connected and not self.busy)
        self.device_select.set_enabled(not connected and not self.busy)
        self.connect_button.set_enabled(
            not connected and not self.busy and self.device_select.value is not None
        )
        self.disconnect_button.set_enabled(connected and not self.busy)

    def set_error(self, error: Exception) -> None:
        self.message.set_text(str(error) or type(error).__name__)

    def clear_status(self) -> None:
        self.status = None
        self.summary.set_text("Connect to a display to see its status.")
        self.timer_status.set_text("Not connected")
        self.counter_status.set_text("Not connected")
        self.display_status.set_text("Not connected")

    def disconnected(self, message: str) -> None:
        self.clear_status()
        self.connection.set_text("Disconnected")
        self.message.set_text(message)
        self.update_controls()

    async def scan(self) -> None:
        if self.busy:
            return
        self.busy = True
        self.message.set_text("")
        self.connection.set_text("Scanning…")
        self.devices = []
        self.device_select.set_options({}, value=None)
        self.update_controls()
        try:
            self.devices = await self.transport.scan()
            self.device_select.set_options(
                {str(index): device.label for index, device in enumerate(self.devices)},
                value=None,
            )
            self.connection.set_text("Choose a display" if self.devices else "No displays found")
        except Exception as error:
            self.connection.set_text("Scan failed")
            self.set_error(error)
        finally:
            self.busy = False
            self.update_controls()

    async def connect(self) -> None:
        if self.busy or self.device_select.value is None:
            return
        self.busy = True
        self.message.set_text("")
        self.connection.set_text("Connecting…")
        self.update_controls()
        try:
            device = self.devices[int(self.device_select.value)]
            await self.transport.connect(device)
            await self.transport.request("PING")
            await self.refresh()
            self.color.set_value(f"#{self.status.color}")
            self.brightness.set_value(brightness_percent(self.status.brightness))
            self.connection.set_text(f"Connected: {device.label}")
        except Exception as error:
            await self.transport.disconnect()
            self.clear_status()
            self.connection.set_text("Connection failed")
            self.set_error(error)
        finally:
            self.busy = False
            self.update_controls()

    async def disconnect(self) -> None:
        if self.busy:
            return
        self.busy = True
        self.update_controls()
        try:
            await self.transport.disconnect()
            self.clear_status()
            self.connection.set_text("Disconnected")
            self.message.set_text("")
        except Exception as error:
            self.set_error(error)
        finally:
            self.busy = False
            self.update_controls()

    async def close(self) -> None:
        await self.transport.disconnect()

    async def refresh(self) -> None:
        self.status = parse_status(await self.transport.request("STATUS"))
        status = self.status
        self.summary.set_text(
            f"Mode: {status.mode} · Power: {'on' if status.power else 'off'}"
        )
        self.timer_status.set_text(
            f"{status.timer_state} · {status.timer_direction} · {status.timer_time}"
        )
        self.counter_status.set_text(
            f"Value: {status.counter} · Direction: {status.counter_direction}"
            f" · Target: {status.counter_target}"
        )
        self.display_status.set_text(
            f"Color: #{status.color} · Brightness: {brightness_percent(status.brightness)}%"
        )

    async def poll(self) -> None:
        if not self.transport.connected or self.busy:
            return
        self.busy = True
        try:
            await self.refresh()
        except Exception as error:
            self.status = None
            if not self.transport.connected:
                self.clear_status()
                self.connection.set_text("Disconnected")
            self.set_error(error)
        finally:
            self.busy = False
            self.update_controls()

    async def command(self, command: str) -> None:
        if self.busy or not self.transport.connected or self.status is None:
            return
        self.busy = True
        self.message.set_text("")
        self.update_controls()
        sent = False
        try:
            await self.transport.request(command)
            sent = True
            await self.refresh()
        except Exception as error:
            if sent:
                self.status = None
                self.message.set_text(
                    f"Command accepted, but status refresh failed: {error}"
                )
            else:
                self.set_error(error)
            if not self.transport.connected:
                self.clear_status()
                self.connection.set_text("Disconnected")
            elif isinstance(error, DeviceError):
                await self.refresh_after_error()
        finally:
            self.busy = False
            self.update_controls()

    async def refresh_after_error(self) -> None:
        try:
            await self.refresh()
        except Exception as error:
            self.status = None
            self.message.set_text(f"Could not refresh device status: {error}")

    @staticmethod
    def whole_number(value: float | None) -> str:
        if value is None or value != int(value):
            raise ValueError("Enter a whole number.")
        return str(int(value))

    async def start_timer(self) -> None:
        try:
            command = timer_start(
                self.timer_direction.value,
                self.whole_number(self.minutes.value),
                self.whole_number(self.seconds.value),
            )
        except ValueError as error:
            self.set_error(error)
            return
        if self.status and self.status.timer_state != "STOPPED":
            with ui.dialog() as dialog, ui.card():
                ui.label("Starting a new timer replaces or acknowledges the current timer.")
                with ui.row():
                    ui.button("Cancel", on_click=lambda: dialog.submit(False))
                    ui.button("Start new timer", on_click=lambda: dialog.submit(True))
            if not await dialog:
                return
        await self.command(command)

    async def start_counter(self) -> None:
        try:
            command = counter_start(
                self.counter_direction.value, self.whole_number(self.endpoint.value)
            )
        except ValueError as error:
            self.set_error(error)
            return
        await self.command(command)

    async def sync_clock(self) -> None:
        await self.command(f"SYNC_TIME:{int(time.time())}")

    async def apply_color(self) -> None:
        try:
            command = color_command(self.color.value or "")
        except ValueError as error:
            self.set_error(error)
            return
        await self.command(command)

    async def apply_brightness(self) -> None:
        try:
            command = brightness_command(self.whole_number(self.brightness.value))
        except ValueError as error:
            self.set_error(error)
            return
        await self.command(command)


@ui.page("/")
def index() -> None:
    Facilitator()


if __name__ in {"__main__", "__mp_main__"}:
    ui.run(
        host="127.0.0.1", port=8080, title="Facilitator display",
        reload=False, show=True,
    )
