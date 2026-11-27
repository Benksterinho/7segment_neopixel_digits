"""Local browser interface for the BLE facilitator display."""

import asyncio
from collections.abc import Callable
import logging
import time

from nicegui import ui

from ble_transport import BleTransport, ConnectionLost, DeviceError
from command_queue import CommandTimeout, CommandWorker, ProtocolIncompatible
from device_state import DeviceState
from protocol import Status, brightness_command, brightness_percent, color_command, counter_start
from protocol import ProtocolMessage, score_color_command, score_set, score_step, show_command, timer_start


STATUS_POLL_INTERVAL = 20.0
STATUS_STALE_AFTER = 45.0


class Facilitator:
    def __init__(self) -> None:
        self.log = logging.getLogger(__name__)
        self.transport = BleTransport(self.disconnected)
        self.worker: CommandWorker | None = None
        self.devices = []
        self.state = DeviceState()
        self.busy = False
        self.pending_commands = 0
        self.pending_power: bool | None = None
        self.pending_ota: bool | None = None
        self.power_response_received = False
        self.power_state_confirmed = False
        self.power_reconciling = False
        self.connected_label = "Connected"
        self.controls = []
        self.show_controls = []
        self.show_supported = False
        self.score_supported = False
        self.score_pending = False
        self.score_reconciling = False
        self.score_color_pending: str | None = None
        self.score_color_dirty = {"LEFT": False, "RIGHT": False}
        self.syncing_score_colors = False
        self.score_controls = []
        self.build()
        ui.context.client.on_delete(self.close)
        ui.timer(STATUS_POLL_INTERVAL, self.poll, immediate=False)
        ui.timer(0.25, self.update_preview, immediate=False)

    @property
    def status(self) -> Status | None:
        return self.state.status

    @property
    def status_received_at(self) -> float | None:
        return self.state.received_at

    def build(self) -> None:
        ui.add_head_html("""
            <style>
                :root {
                    color-scheme: dark;
                    --panel-bg: #101419;
                    --surface: #171c22;
                    --surface-raised: #20272f;
                    --border: #2b333c;
                    --text: #edf2f6;
                    --muted: #88949f;
                    --blue: #1676d2;
                }

                html, body, .q-page {
                    min-height: 100%;
                    margin: 0;
                    background: var(--panel-bg);
                    color: var(--text);
                    font-family: Inter, "Segoe UI", sans-serif;
                }
                .nicegui-content { padding: 0; }
                .app-shell {
                    box-sizing: border-box;
                    width: min(94vw, 100%, 1080px);
                    max-width: 1080px;
                    min-height: 100vh;
                    margin: 0 auto;
                    padding: 22px 24px 18px;
                }
                .app-header {
                    display: flex;
                    align-items: center;
                    justify-content: space-between;
                    gap: 20px;
                    padding: 2px 2px 18px;
                }
                .brand { display: flex; flex-direction: column; gap: 3px; }
                .app-title { font-size: 23px; line-height: 1.2; font-weight: 700; }
                .app-subtitle, .card-description, .summary-line, .footer-note {
                    color: var(--muted);
                }
                .app-subtitle { font-size: 13px; }
                .connection-state { display: flex; align-items: center; gap: 9px; }
                .connection-label { color: var(--muted); font-size: 13px; }
                .status-dot {
                    width: 9px;
                    height: 9px;
                    flex: 0 0 9px;
                    border-radius: 50%;
                    background: #697782;
                }
                .dot-connected { background: #36b36b; }
                .dot-pending { background: #e4a33a; }
                .dot-error { background: #e25d5d; }
                .q-btn.power-button {
                    width: 36px;
                    height: 36px;
                    min-width: 36px;
                    min-height: 36px;
                    border-radius: 50%;
                    color: #4d5861;
                }
                .q-btn.power-button.power-on { color: #36b36b; }
                .q-btn.power-button.power-off { color: #697782; }
                .q-btn.power-button:hover { background: #29323b; }

                .connection-panel {
                    display: grid;
                    grid-template-columns: 95px minmax(0, 1fr) 110px 110px;
                    align-items: center;
                    gap: 10px;
                    width: 100%;
                    box-sizing: border-box;
                    padding: 12px;
                    border: 1px solid var(--border);
                    border-radius: 12px;
                    background: var(--surface);
                }
                .connection-panel .q-field { min-width: 0; }
                .connection-panel .q-btn,
                .action-button {
                    box-sizing: border-box;
                    width: 100%;
                    min-width: 80px;
                    height: 42px;
                    min-height: 42px;
                    padding: 0 15px;
                    border: 1px solid var(--border);
                    border-radius: 8px;
                    box-shadow: none !important;
                    font-weight: 600;
                    text-transform: none;
                }
                .action-button .q-btn__content,
                .connection-button .q-btn__content {
                    white-space: nowrap;
                    flex-wrap: nowrap;
                }
                .q-btn.connection-button, .q-btn.action-button {
                    background: var(--surface-raised) !important;
                    color: var(--text) !important;
                }
                .q-btn.button-primary, .q-btn.connection-primary {
                    border-color: var(--blue) !important;
                    background: var(--blue) !important;
                    color: #fff !important;
                }
                .q-btn.button-danger {
                    border-color: #56383d !important;
                    background: #302328 !important;
                    color: #ff8a86 !important;
                }
                .q-btn:disabled, .q-btn.disabled {
                    border-color: #252c33 !important;
                    background: #1b2026 !important;
                    color: #65717c !important;
                    opacity: 1 !important;
                }
                .q-btn.power-button:disabled, .q-btn.power-button.disabled {
                    background: transparent !important;
                    color: #4d5861 !important;
                }
                .q-btn.power-button.power-pending.power-on:disabled,
                .q-btn.power-button.power-pending.power-on.disabled { color: #36b36b !important; }
                .q-btn.power-button.power-pending.power-off:disabled,
                .q-btn.power-button.power-pending.power-off.disabled { color: #697782 !important; }
                .q-btn:focus-visible {
                    outline: 2px solid #70baff;
                    outline-offset: 2px;
                }

                .q-field.control-input .q-field__control {
                    min-height: 40px;
                    height: 40px;
                    border-radius: 8px;
                    background: #11161b;
                }
                .q-field.control-input .q-field__native,
                .q-field.control-input .q-field__input,
                .q-field.control-input .q-field__label,
                .q-field.control-input .q-field__marginal {
                    color: var(--text);
                }
                .q-field.control-input .q-field__label { color: var(--muted); }
                .q-field--outlined .q-field__control:before {
                    border-color: var(--border);
                }
                .q-field--outlined.q-field--focused .q-field__control:after {
                    border: 2px solid #70baff;
                }
                .q-field--focused .q-field__control { box-shadow: none; }
                .q-menu {
                    background: var(--surface-raised) !important;
                    color: var(--text) !important;
                    border: 1px solid var(--border);
                    border-radius: 8px;
                }
                .q-menu .q-item { color: var(--text) !important; }
                .q-menu .q-item:hover,
                .q-menu .q-item.q-manual-focusable--focused {
                    background: #29323b !important;
                }
                .q-menu .q-item.q-item--active {
                    color: #70baff !important;
                    background: #203348 !important;
                }
                .form-row { display: flex; gap: 10px; width: 100%; }
                .form-row > .q-field { flex: 1 1 0; min-width: 0; }
                .form-row > .counter-direction { flex: 1.35 1 0; min-width: 120px; }
                .form-row > .counter-endpoint { flex: .65 1 0; min-width: 80px; }
                .action-row { display: flex; gap: 9px; width: 100%; }
                .action-row > .q-btn { flex: 1 1 0; min-width: 0; }

                .virtual-display {
                    display: flex;
                    min-height: 158px;
                    flex-direction: column;
                    align-items: center;
                    justify-content: center;
                    gap: 8px;
                    box-sizing: border-box;
                    margin: 16px 0 18px;
                    padding: 18px;
                    border: 1px solid var(--border);
                    border-radius: 12px;
                    background: #07090b;
                }
                .display-value {
                    color: var(--display-color, var(--text));
                    font-family: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace;
                    font-size: clamp(44px, 6vw, 58px);
                    font-weight: 600;
                    letter-spacing: .12em;
                    line-height: 1.1;
                    font-variant-numeric: tabular-nums;
                }
                .display-mode {
                    color: #77838e;
                    font-size: 11px;
                    font-weight: 700;
                    letter-spacing: .16em;
                    text-align: center;
                }
                .summary-line { font-size: 12px; text-align: center; }
                .control-tabs {
                    width: 100%;
                    color: var(--muted);
                }
                .control-tabs .q-tab { flex: 1 1 0; min-width: 0; }
                .control-tabs .q-tab__label { white-space: nowrap; text-transform: none; }
                .control-tabs .q-tab--active { color: #70baff; }
                .control-tabs .q-tab__indicator { background: var(--blue); }
                .control-tabs .q-tab:focus-visible {
                    outline: 2px solid #70baff;
                    outline-offset: -2px;
                }
                .control-surface {
                    display: flex;
                    width: 100%;
                    flex-direction: column;
                    align-items: stretch;
                    gap: 13px;
                    box-sizing: border-box;
                    padding: 17px;
                    border: 1px solid var(--border);
                    border-radius: 12px;
                    background: var(--surface);
                    box-shadow: none;
                }
                .control-panels {
                    width: 100%;
                    background: transparent;
                }
                .control-card {
                    display: flex;
                    min-width: 0;
                    width: min(100%, 820px);
                    margin-inline: auto;
                    flex-direction: column;
                    align-items: stretch;
                    gap: 13px;
                    box-sizing: border-box;
                    padding: 0;
                }
                .control-card.counter-content { max-width: 600px; }
                .scoreboard-sides { display: flex; flex-wrap: wrap; gap: 16px; width: 100%; }
                .scoreboard-side { flex: 1 1 210px; min-width: 0; gap: 8px; }
                .scoreboard-value { font-size: 30px; font-weight: 700; }
                .scoreboard-actions { display: flex; align-items: center; gap: 10px; }
                .q-btn.score-minus { width: 48px; min-width: 48px; height: 42px; }
                .q-btn.score-plus { width: 64px; min-width: 64px; height: 52px; }
                .score-preview { display: flex; flex-wrap: nowrap; gap: 0; white-space: pre; }
                .score-preview .display-value { white-space: pre; }
                .control-tabs .diagnostics-tab { color: var(--muted); }
                .control-tabs .diagnostics-tab.q-tab--active { color: #70baff; }
                .card-heading { font-size: 17px; font-weight: 650; }
                .card-description { margin-top: -9px; font-size: 12px; }
                .card-status { color: #aab5bf; font-size: 12px; }
                .card-note { color: var(--muted); font-size: 11px; line-height: 1.4; }
                .color-row { display: flex; align-items: center; gap: 10px; }
                .color-hex {
                    flex: 1;
                    color: #aab5bf;
                    font-family: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace;
                    font-size: 12px;
                }
                .color-input { width: 38px; height: 38px; flex: 0 0 38px; }
                .color-input .q-field__control {
                    min-height: 38px !important;
                    height: 38px !important;
                    padding: 0;
                    border: 0;
                    background: transparent;
                }
                .color-input .q-field__native { display: none; }
                .color-input .q-field__append { padding: 0; }
                .color-input .q-btn {
                    width: 38px;
                    height: 38px;
                    border: 1px solid var(--border);
                    border-radius: 8px;
                }
                .brightness-label { color: #aab5bf; font-size: 12px; }
                .brightness-slider { width: 100%; }
                .brightness-slider .q-slider__track-container { height: 5px; }
                .footer-area {
                    display: flex;
                    align-items: center;
                    justify-content: space-between;
                    flex-wrap: wrap;
                    gap: 8px;
                    margin-top: 14px;
                }
                .error-message { min-height: 0; color: #ff8985; font-size: 12px; }
                .footer-note, .developer-switch { font-size: 11px; color: var(--muted); }

                @media (max-width: 719px) {
                    .app-shell { padding: 16px 14px; }
                    .connection-panel { grid-template-columns: 95px minmax(0, 1fr); }
                    .connection-select { grid-column: 2; grid-row: 1; }
                    .connection-connect { grid-column: 1; grid-row: 2; }
                    .connection-disconnect { grid-column: 2; grid-row: 2; }
                }
                @media (max-width: 420px) {
                    .app-header { align-items: flex-start; }
                    .connection-state { gap: 6px; }
                    .connection-label { max-width: 145px; text-align: right; }
                    .control-tabs .q-tab { min-width: max-content; padding: 0 4px; }
                    .control-surface { padding: 15px; }
                }
                @media (max-width: 360px) {
                    .action-row { flex-direction: column; }
                    .action-row > .q-btn { flex: 0 0 auto; }
                }
            </style>
        """)

        with ui.element("main").classes("app-shell"):
            with ui.row().classes("app-header"):
                with ui.column().classes("brand"):
                    ui.label("Facilitator Display").classes("app-title")
                    ui.label("BLE control panel").classes("app-subtitle")
                with ui.row().classes("connection-state"):
                    self.connection_dot = ui.element("span").classes(
                        "status-dot dot-disconnected"
                    )
                    self.connection = ui.label("Disconnected").classes(
                        "connection-label"
                    )
                    self.power_button = ui.button(
                        icon="power_settings_new", color=None, on_click=self.toggle_power
                    ).props('flat round aria-label="Display power unavailable"').classes(
                        "power-button"
                    )
                    with self.power_button:
                        self.power_tooltip = ui.tooltip("Display power unavailable")
            self.message = ui.label("").classes("error-message")

            with ui.row().classes("connection-panel"):
                self.scan_button = ui.button(
                    "Scan", on_click=self.scan
                ).classes("connection-button")
                self.device_select = ui.select(
                    {}, label="Select display…", on_change=self.update_controls
                ).props("outlined dense").classes("control-input connection-select")
                self.connect_button = ui.button(
                    "Connect", on_click=self.connect
                ).classes("connection-button connection-primary connection-connect")
                self.disconnect_button = ui.button(
                    "Disconnect", on_click=self.disconnect
                ).classes("connection-button connection-disconnect")

            with ui.column().classes("virtual-display"):
                self.preview_value = ui.label("----").classes("display-value")
                with ui.row().classes("score-preview") as self.score_preview:
                    self.preview_left = ui.label("0 ").classes("display-value")
                    self.preview_colon = ui.label(":").classes("display-value")
                    self.preview_right = ui.label(" 0").classes("display-value")
                self.score_preview.set_visibility(False)
                self.preview_label = ui.label("NO DEVICE STATUS").classes("display-mode")
                self.summary = ui.label(
                    "Connect to a display to see its status."
                ).classes("summary-line")

            with ui.tabs().classes("control-tabs") as tabs:
                self.timer_tab = ui.tab("Timer")
                counter_tab = ui.tab("Counter")
                scoreboard_tab = ui.tab("Scoreboard")
                display_tab = ui.tab("Display")
                show_tab = ui.tab("Show")
                self.diagnostics_tab = ui.tab("Diagnostics").classes("diagnostics-tab")
                self.diagnostics_tab.set_visibility(False)

            with ui.card().classes("control-surface"):
                with ui.tab_panels(
                    tabs, value=self.timer_tab, animated=False, keep_alive=True
                ).classes("control-panels") as self.panels:
                    with ui.tab_panel(self.timer_tab).classes("control-card"):
                        ui.label("Timer").classes("card-heading")
                        ui.label("Countdown / count-up").classes("card-description")
                        self.timer_status = ui.label("Not connected").classes("card-status")
                        self.timer_direction = ui.select(
                            {"DOWN": "Count down", "UP": "Count up"},
                            label="Direction", value="DOWN",
                        ).props("outlined dense").classes("control-input")
                        with ui.row().classes("form-row"):
                            self.minutes = ui.number(
                                "Minutes", value=5, min=0, max=99, precision=0
                            ).props("outlined dense").classes("control-input")
                            self.seconds = ui.number(
                                "Seconds", value=0, min=0, max=59, precision=0
                            ).props("outlined dense").classes("control-input")
                        ui.label("Count up with 00:00 for no chosen target.").classes("card-note")
                        with ui.row().classes("action-row"):
                            self.add_button("Start", self.start_timer, "primary")
                            self.add_button("Pause", lambda: self.command("TIMER:PAUSE"))
                        with ui.row().classes("action-row"):
                            self.add_button("Resume", lambda: self.command("TIMER:RESUME"))
                            self.add_button(
                                "Stop / acknowledge",
                                lambda: self.command("TIMER:STOP"),
                                "danger",
                            )

                    with ui.tab_panel(counter_tab).classes("control-card counter-content"):
                        ui.label("Counter").classes("card-heading")
                        ui.label("Manual session counter").classes("card-description")
                        self.counter_status = ui.label("Not connected").classes("card-status")
                        with ui.row().classes("form-row"):
                            self.counter_direction = ui.select(
                                {"UP": "Count up", "DOWN": "Count down"},
                                label="Direction", value="UP",
                            ).props("outlined dense").classes("control-input counter-direction")
                            self.endpoint = ui.number(
                                "Endpoint", value=10, min=1, max=9999, precision=0
                            ).props("outlined dense").classes("control-input counter-endpoint")
                        with ui.row().classes("action-row"):
                            self.add_button("Set counter", self.start_counter, "primary")
                            self.add_button("Next", lambda: self.command("COUNTER:NEXT"))

                    with ui.tab_panel(scoreboard_tab).classes("control-card counter-content"):
                        ui.label("Scoreboard").classes("card-heading")
                        self.score_status = ui.label("Not connected").classes("card-status")
                        self.score_values = {}
                        self.score_inputs = {}
                        self.score_colors = {}
                        self.score_color_labels = {}
                        self.score_step_buttons = {}
                        with ui.row().classes("scoreboard-sides"):
                            for side, default in (("LEFT", "#0000FF"), ("RIGHT", "#00FF00")):
                                with ui.column().classes("scoreboard-side"):
                                    ui.label(side.title()).classes("card-heading")
                                    self.score_values[side] = ui.label("–").classes("scoreboard-value")
                                    with ui.row().classes("scoreboard-actions"):
                                        minus = ui.button(
                                            "−", on_click=lambda e, s=side: self.change_score(s, False)
                                        ).classes("action-button score-minus")
                                        plus = ui.button(
                                            "+", on_click=lambda e, s=side: self.change_score(s, True)
                                        ).classes("action-button button-primary score-plus")
                                        self.score_step_buttons[side] = (minus, plus)
                                    self.score_inputs[side] = ui.number(
                                        f"{side.title()} starting score", value=0,
                                        min=0, max=99, precision=0,
                                    ).props("outlined dense").classes("control-input")
                                    with ui.row().classes("color-row"):
                                        self.score_colors[side] = ui.color_input(
                                            None, value=default, preview=True,
                                            on_change=lambda e, s=side: self.score_color_changed(s),
                                        ).props(f'aria-label="{side.title()} score color"').classes("color-input")
                                        self.score_color_labels[side] = ui.label(default).classes("color-hex")
                                        button = ui.button(
                                            "Apply color", on_click=lambda e, s=side: self.apply_score_color(s)
                                        ).classes("action-button")
                                        self.score_controls.append(button)
                        ui.label("Starting scores are unapplied until set.").classes("card-note")
                        with ui.row().classes("action-row"):
                            self.score_controls.append(ui.button(
                                "Set scoreboard", on_click=self.set_scoreboard
                            ).classes("action-button button-primary"))
                            self.score_controls.append(ui.button(
                                "Show scoreboard", on_click=lambda: self.score_action("SCORE:SHOW")
                            ).classes("action-button"))
                            self.score_controls.append(ui.button(
                                "Reset scores", on_click=lambda: self.score_action("SCORE:RESET")
                            ).classes("action-button"))

                    with ui.tab_panel(display_tab).classes("control-card"):
                        ui.label("Display").classes("card-heading")
                        ui.label("Clock, LEDs and brightness").classes("card-description")
                        self.display_status = ui.label("Not connected").classes("card-status")
                        with ui.row().classes("color-row"):
                            self.color = ui.color_input(
                                None, value="#FF00FF", on_change=self.update_color_hex,
                                preview=True,
                            ).props('aria-label="Display color"').classes("color-input")
                            self.color_hex = ui.label("#FF00FF").classes("color-hex")
                            self.add_button("Apply color", self.apply_color, "primary")
                        self.brightness_label = ui.label(
                            "Brightness · 70%"
                        ).classes("brightness-label")
                        self.brightness = ui.slider(
                            min=0, max=100, step=1, value=70,
                            on_change=self.update_brightness_label,
                        ).classes("brightness-slider")
                        self.add_button("Apply brightness", self.apply_brightness)
                        with ui.row().classes("action-row"):
                            self.add_button("Show clock", lambda: self.command("MODE:TIME"))
                            self.add_button("Sync clock", self.sync_clock)

                    with ui.tab_panel(show_tab).classes("control-card"):
                        ui.label("Show Mode").classes("card-heading")
                        ui.label("Seven-segment display effects").classes("card-description")
                        self.show_status = ui.label(
                            "Show mode: unavailable"
                        ).classes("card-status")
                        with ui.row().classes("action-row"):
                            self.add_show_button(
                                "Rainbow", lambda: self.command(show_command("RAINBOW"))
                            )
                            self.add_show_button(
                                "Snake", lambda: self.command(show_command("SNAKE"))
                            )
                            self.add_show_button(
                                "Spinner", lambda: self.command(show_command("SPINNER"))
                            )
                        with ui.row().classes("action-row"):
                            self.add_show_button(
                                "Spark", lambda: self.command(show_command("SPARK"))
                            )
                            self.add_show_button(
                                "Race", lambda: self.command(show_command("RACE"))
                            )
                            self.add_show_button(
                                "Auto Show", lambda: self.command(show_command("AUTO")),
                                "primary",
                            )
                        self.add_show_button(
                            "Stop Show", lambda: self.command(show_command("STOP")),
                            "danger",
                        )

                    with ui.tab_panel(self.diagnostics_tab).classes("control-card"):
                        ui.label("Diagnostics").classes("card-heading")
                        ui.label("Hardware testing").classes("card-description")
                        with ui.row().classes("action-row"):
                            self.add_button("Test LEDs", lambda: self.command("DIAG:START"))
                            self.add_button(
                                "Stop LED test", lambda: self.command("DIAG:STOP"), "danger"
                            )
                        ui.label("LED test shows dim red for 30 seconds.").classes("card-note")
                        ui.label("Firmware / Maintenance").classes("card-heading")
                        self.ota_status_label = ui.label("OTA mode: unavailable").classes("card-status")
                        self.ota_ip_label = ui.label("IP: unavailable").classes("card-status")
                        self.ota_button = ui.button(
                            "Enable OTA mode", on_click=self.toggle_ota
                        ).classes("action-button button-primary")

            with ui.row().classes("footer-area"):
                ui.label("Local control · 127.0.0.1").classes("footer-note")
                self.developer_mode = ui.switch(
                    "Developer mode", value=False, on_change=self.update_developer_mode
                ).classes("developer-switch")
        self.update_controls()

    def add_button(self, label: str, action, variant: str = "secondary") -> None:
        self.controls.append(
            ui.button(label, on_click=action).classes(
                f"action-button button-{variant}"
            )
        )

    def add_show_button(self, label: str, action, variant: str = "secondary") -> None:
        self.show_controls.append(
            ui.button(label, on_click=action).classes(
                f"action-button button-{variant}"
            )
        )

    def set_connection(self, text: str, state: str) -> None:
        self.connection.set_text(text)
        self.connection_dot.classes(replace=f"status-dot dot-{state}")

    def update_color_hex(self) -> None:
        self.color_hex.set_text((self.color.value or "").upper())

    def update_brightness_label(self) -> None:
        self.brightness_label.set_text(f"Brightness · {int(self.brightness.value)}%")

    def update_developer_mode(self) -> None:
        enabled = bool(self.developer_mode.value)
        if not enabled and self.panels.value in (self.diagnostics_tab, "Diagnostics"):
            self.panels.set_value(self.timer_tab)
        self.diagnostics_tab.set_visibility(enabled)

    async def toggle_ota(self) -> None:
        if (
            self.status is None or self.pending_ota is not None or self.busy
            or not self.transport.connected or self.worker is None
            or self.state.synchronizing or self.state.degraded
        ):
            return
        enable = self.status.ota_state not in ("CONNECTING", "READY", "UPDATING")
        if self.status.ota_state == "UPDATING":
            return
        self.pending_ota = enable
        self.update_controls()
        await self.command("OTA:ENABLE" if enable else "OTA:DISABLE")

    async def toggle_power(self) -> None:
        if (
            self.status is None or self.pending_power is not None or self.busy
            or not self.transport.connected or self.worker is None
            or self.state.synchronizing or self.state.degraded
        ):
            return
        self.pending_power = not self.status.power
        self.power_response_received = False
        self.power_state_confirmed = False
        self.power_reconciling = False
        self.update_controls()
        await self.command("POWER:ON" if self.pending_power else "POWER:OFF")

    def update_preview(self) -> None:
        status = self.status
        scoreboard = bool(status and status.mode == "SCOREBOARD" and status.show_mode == "OFF")
        if hasattr(self, "score_preview"):
            self.score_preview.set_visibility(scoreboard)
            self.preview_value.set_visibility(not scoreboard)
        if status is None:
            self.preview_value.set_text("----")
            self.preview_value.style("color: #88949f")
            self.preview_label.set_text("NO DEVICE STATUS")
            return

        self.preview_value.style(f"color: #{status.color}")
        if status.show_mode != "OFF":
            value = "SHOW"
            label = f"SHOW MODE · {status.show_mode}"
        elif scoreboard:
            assert status.score_left is not None and status.score_right is not None
            assert status.score_color_left is not None and status.score_color_right is not None
            if hasattr(self, "score_preview"):
                self.preview_left.set_text(f"{status.score_left:<2d}")
                self.preview_right.set_text(f"{status.score_right:2d}")
                self.preview_left.style(f"color: #{status.score_color_left}")
                self.preview_right.style(f"color: #{status.score_color_right}")
                self.preview_colon.style("color: #808080")
            value = f"{status.score_left:<2d}:{status.score_right:2d}"
            label = "SCOREBOARD" if status.power else "SCOREBOARD · POWER OFF"
        elif status.mode == "TIMER":
            value = status.timer_time
            label = f"TIMER · {status.timer_state}"
            if (
                status.timer_state == "RUNNING"
                and self.transport.connected
                and self.status_received_at is not None
            ):
                now = time.monotonic()
                age = max(0.0, now - self.status_received_at)
                if age < STATUS_STALE_AFTER and not self.state.degraded:
                    displayed = self.state.projected_timer_seconds(now)
                    if displayed is not None:
                        value = f"{displayed // 60:02d}:{displayed % 60:02d}"
                if age >= STATUS_STALE_AFTER:
                    label += " · STATUS STALE"
        elif status.mode == "COUNTER":
            value = str(status.counter)
            label = f"COUNTER · {status.counter_direction}"
        elif status.mode == "TIME":
            value = "----"
            label = "CLOCK · VALUE UNAVAILABLE" if status.power else "CLOCK · POWER OFF"
        else:
            value = "----"
            label = "DISPLAY · OFF"
        if self.status_received_at is not None:
            if time.monotonic() - self.status_received_at >= STATUS_STALE_AFTER:
                label += " · STATE STALE"
        if self.state.degraded:
            label += " · STATE UNCERTAIN"
        self.preview_value.set_text(value)
        self.preview_label.set_text(label)

    def update_controls(self) -> None:
        connected = self.transport.connected
        synchronized = connected and self.status is not None and not self.state.synchronizing
        if connected and not self.busy:
            if self.state.synchronizing:
                self.set_connection("Synchronizing…", "pending")
            elif self.pending_commands:
                self.set_connection(
                    f"{self.connected_label} · {self.pending_commands} pending",
                    "pending",
                )
            else:
                self.set_connection(self.connected_label, "connected")
        power_known = synchronized and not self.state.degraded
        if connected and self.status is not None:
            state = "on" if self.status.power else "off"
            power_label = "Turn display off" if self.status.power else "Turn display on"
        else:
            state = "unknown"
            power_label = "Display power unavailable"
        pending = " power-pending" if self.pending_power is not None else ""
        self.power_button.classes(replace=f"power-button power-{state}{pending}")
        self.power_button.props(f'aria-label="{power_label}"')
        self.power_tooltip.set_text(power_label)
        self.power_button.set_enabled(
            power_known and not self.busy and self.pending_power is None
        )
        for control in self.controls:
            control.set_enabled(synchronized and not self.busy)
        for control in self.show_controls:
            control.set_enabled(
                synchronized and not self.busy and self.show_supported
            )
        if hasattr(self, "score_controls"):
            score_ready = (
                synchronized and not self.busy and self.score_supported
                and not self.score_pending and not self.state.degraded
                and self.status is not None and self.status.score_left is not None
                and self.status.score_right is not None
            )
            for control in self.score_controls:
                control.set_enabled(score_ready)
            for side in ("LEFT", "RIGHT"):
                self.score_inputs[side].set_enabled(score_ready)
                self.score_colors[side].set_enabled(score_ready)
                value = None if self.status is None else (
                    self.status.score_left if side == "LEFT" else self.status.score_right
                )
                minus, plus = self.score_step_buttons[side]
                minus.set_enabled(score_ready and value is not None and value > 0)
                plus.set_enabled(score_ready and value is not None and value < 99)
        for control in (
            self.timer_direction, self.minutes, self.seconds, self.counter_direction,
            self.endpoint, self.color, self.brightness,
        ):
            control.set_enabled(synchronized and not self.busy)
        ota_status = self.status.ota_state if self.status is not None else "OFF"
        ota_ip = self.status.ota_ip if self.status is not None else "none"
        ota_error = self.status.ota_error if self.status is not None else "none"
        if hasattr(self, "ota_status_label"):
            state_text = ota_status
            if ota_status == "ERROR":
                state_text += f" ({ota_error})"
            self.ota_status_label.set_text(f"OTA mode: {state_text}")
            self.ota_ip_label.set_text(
                f"IP: {ota_ip}" if ota_status == "READY" else "IP: unavailable"
            )
        if hasattr(self, "show_status"):
            show_mode = self.status.show_mode if self.status is not None else "OFF"
            self.show_status.set_text(
                f"Show mode: {show_mode}"
                if self.show_supported else "Show Mode unavailable on this firmware"
            )
        if hasattr(self, "ota_button"):
            ota_action_busy = self.pending_ota is not None
            ota_updating = ota_status == "UPDATING"
            self.ota_button.set_text(
                "Disable OTA mode"
                if ota_status in ("CONNECTING", "READY")
                else "Enable OTA mode"
            )
            self.ota_button.set_enabled(
                synchronized and not self.busy
                and not ota_action_busy and not ota_updating
                and not self.state.degraded
            )
        self.scan_button.set_enabled(not connected and not self.busy)
        self.device_select.set_enabled(not connected and not self.busy)
        self.connect_button.set_enabled(
            not connected and not self.busy and self.device_select.value is not None
        )
        self.disconnect_button.set_enabled(connected and not self.busy)

    def set_error(self, error: Exception) -> None:
        self.message.set_text(str(error) or type(error).__name__)

    def clear_status(self) -> None:
        self.state.disconnect()
        self.show_supported = False
        if hasattr(self, "score_controls"):
            self.score_supported = False
            self.score_pending = False
            self.score_reconciling = False
            self.score_color_pending = None
            self.score_status.set_text("Not connected")
        self.pending_power = None
        self.pending_ota = None
        self.power_response_received = False
        self.power_state_confirmed = False
        self.power_reconciling = False
        self.summary.set_text("Connect to a display to see its status.")
        self.timer_status.set_text("Not connected")
        self.counter_status.set_text("Not connected")
        self.display_status.set_text("Not connected")
        self.update_preview()

    def disconnected(self, message: str) -> None:
        worker = self.worker
        snapshot = self.state.snapshot
        self.log.warning(
            "ble_disconnect at=%.6f category=remote_callback reason=%s %s queue_depth=%d "
            "boot=%s revision=%s last_rx=%s reconciliation=%s",
            time.monotonic(),
            message,
            worker.diagnostic_context if worker else "session=- operation=- command=-",
            worker.queue_depth if worker else 0,
            f"{snapshot.boot_id:08X}" if snapshot else "-",
            snapshot.revision if snapshot else "-",
            self.state.last_communication_at,
            worker.reconciliation_pending if worker else False,
        )
        self.worker = None
        if worker is not None:
            asyncio.create_task(worker.stop())
        self.clear_status()
        self.connected_label = "Disconnected"
        self.set_connection("Disconnected", "disconnected")
        self.message.set_text(message)
        self.update_controls()

    async def scan(self) -> None:
        if self.busy:
            return
        self.busy = True
        self.message.set_text("")
        self.set_connection("Scanning…", "pending")
        self.devices = []
        self.device_select.set_options({}, value=None)
        self.update_controls()
        try:
            self.devices = await self.transport.scan()
            self.device_select.set_options(
                {str(index): device.label for index, device in enumerate(self.devices)},
                value=None,
            )
            self.set_connection(
                "Choose a display" if self.devices else "No displays found",
                "disconnected",
            )
        except Exception as error:
            self.set_connection("Scan failed", "error")
            self.set_error(error)
        finally:
            self.busy = False
            self.update_controls()

    async def connect(self) -> None:
        if self.busy or self.device_select.value is None:
            return
        self.busy = True
        self.message.set_text("")
        self.set_connection("Connecting…", "pending")
        self.update_controls()
        try:
            device = self.devices[int(self.device_select.value)]
            await self.transport.connect(device)
            self.state.begin_connection()
            self.set_connection("Synchronizing…", "pending")
            self.worker = CommandWorker(
                self.transport, self.handle_message, self.handle_worker_error
            )
            self.worker.start()
            await self.worker.execute("PING", priority=0)
            info = await self.worker.execute("INFO", priority=0)
            if (
                info.protocol_version != 2
                or not {"EVENT", "REVISION", "TXID"}.issubset(info.capabilities)
            ):
                raise ProtocolIncompatible(
                    "This display firmware is incompatible. Install protocol v2 firmware."
                )
            self.show_supported = "SHOW" in info.capabilities
            self.score_supported = "SCOREBOARD" in info.capabilities
            if self.show_supported:
                try:
                    diag = await self.worker.execute("DIAGLOG", priority=0)
                    self.log.info("device_diagnostics %s", diag.data)
                except (CommandTimeout, ConnectionLost):
                    raise
                except Exception as error:
                    self.log.info("device_diagnostics_unavailable %s", error)
            await self.refresh()
            if self.status is None:
                raise ConnectionLost("Device synchronization did not provide STATUS.")
            self.color.set_value(f"#{self.status.color}")
            if self.score_supported:
                if self.status.score_left is None or self.status.score_right is None:
                    raise ProtocolIncompatible("Scoreboard state missing from STATUS.")
                self.score_inputs["LEFT"].set_value(self.status.score_left)
                self.score_inputs["RIGHT"].set_value(self.status.score_right)
                self.score_color_dirty = {"LEFT": False, "RIGHT": False}
                self.sync_score_colors(self.status)
            self.brightness.set_value(brightness_percent(self.status.brightness))
            self.update_color_hex()
            self.update_brightness_label()
            self.connected_label = f"Connected: {device.label}"
            self.set_connection(self.connected_label, "connected")
        except Exception as error:
            self.log.warning("ble_connection_failed category=%s error=%s:%s",
                             type(error).__name__, type(error).__name__, error)
            worker = self.worker
            self.worker = None
            if worker is not None:
                await worker.stop()
            await self.transport.disconnect()
            self.clear_status()
            self.set_connection("Connection failed", "error")
            self.set_error(error)
        finally:
            self.busy = False
            self.update_controls()

    async def disconnect(self) -> None:
        if self.busy:
            return
        self.busy = True
        self.log.info("ble_disconnect category=user %s queue_depth=%d",
                      self.worker.diagnostic_context if self.worker else "session=-",
                      self.worker.queue_depth if self.worker else 0)
        self.update_controls()
        try:
            worker = self.worker
            self.worker = None
            if worker is not None:
                await worker.stop()
            await self.transport.disconnect()
            self.clear_status()
            self.connected_label = "Disconnected"
            self.set_connection("Disconnected", "disconnected")
            self.message.set_text("")
        except Exception as error:
            self.set_error(error)
        finally:
            self.busy = False
            self.update_controls()

    async def close(self) -> None:
        worker = self.worker
        self.worker = None
        if worker is not None:
            await worker.stop()
        await self.transport.disconnect()

    async def refresh(self) -> Status:
        worker = self.worker
        if worker is None:
            raise ConnectionLost("Device is not synchronized.")
        await worker.execute("STATUS", priority=0)
        status = self.status
        if status is None:
            raise ConnectionLost("Device did not provide a usable STATUS snapshot.")
        self.render_status(status)
        return status

    def handle_message(self, message: ProtocolMessage) -> None:
        self.state.communication_succeeded()
        if message.snapshot is not None:
            accepted = self.state.accept_snapshot(
                message.snapshot, message.kind, time.monotonic()
            )
            self.log.info(
                "ble_state kind=%s boot=%08X revision=%d accepted=%s degraded=%s",
                message.kind,
                message.snapshot.boot_id,
                message.snapshot.revision,
                accepted,
                self.state.degraded,
            )
            if accepted:
                self.render_status(message.snapshot.status)
            if (
                getattr(self, "score_pending", False)
                and self.score_reconciling and message.kind == "STATUS"
                and not self.state.degraded
            ):
                if self.score_color_pending is not None:
                    self.score_color_dirty[self.score_color_pending] = False
                self.sync_score_colors(self.status)
                self.score_pending = False
                self.score_reconciling = False
                self.score_color_pending = None
            if getattr(self, "pending_ota", None) is not None:
                ota_state = message.snapshot.status.ota_state
                if (
                    (self.pending_ota and ota_state != "OFF")
                    or (not self.pending_ota and ota_state == "OFF")
                ):
                    self.pending_ota = None
            if self.pending_power is not None and not self.state.degraded:
                if message.kind == "STATUS" and self.power_reconciling:
                    self.pending_power = None
                elif accepted:
                    self.power_state_confirmed = (
                        self.pending_power == message.snapshot.status.power
                    )
                    if self.power_response_received and self.power_state_confirmed:
                        self.pending_power = None
            if self.state.reconciliation_required and self.worker is not None:
                self.worker.request_reconciliation()
        self.update_preview()
        self.update_controls()

    def render_status(self, status: Status) -> None:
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
        if hasattr(self, "score_status"):
            if status.score_left is None or status.score_right is None:
                self.score_status.set_text("Scoreboard unavailable on this firmware")
            else:
                self.score_status.set_text("Scores confirmed by display")
                for side, value in (("LEFT", status.score_left), ("RIGHT", status.score_right)):
                    self.score_values[side].set_text(str(value))
                if status.score_color_left and status.score_color_right:
                    self.score_values["LEFT"].style(f"color: #{status.score_color_left}")
                    self.score_values["RIGHT"].style(f"color: #{status.score_color_right}")
                self.sync_score_colors(status)

    def handle_worker_error(self, error: Exception) -> None:
        self.log.warning(
            "ble_worker_error at=%.6f type=%s message=%s %s queue_depth=%d boot=%s "
            "revision=%s last_rx=%s reconciliation=%s",
            time.monotonic(),
            type(error).__name__,
            error,
            self.worker.diagnostic_context if self.worker else "session=- operation=- command=-",
            self.worker.queue_depth if self.worker else 0,
            f"{self.state.snapshot.boot_id:08X}" if self.state.snapshot else "-",
            self.state.snapshot.revision if self.state.snapshot else "-",
            self.state.last_communication_at,
            self.worker.reconciliation_pending if self.worker else False,
        )
        if isinstance(error, CommandTimeout):
            self.state.degraded = True
            self.state.error = str(error)
            self.state.reconciliation_required = True
        elif isinstance(error, ValueError):
            self.state.degraded = True
            self.state.error = str(error)
            self.state.reconciliation_required = True
        if (
            self.pending_power is not None and self.worker is not None
            and self.worker.in_flight_command is not None
            and self.worker.in_flight_command.upper().startswith("POWER:")
        ):
            self.power_reconciling = True
            self.state.degraded = True
            self.state.reconciliation_required = True
        if isinstance(error, ValueError):
            self.message.set_text("Bluetooth data error. Synchronizing…")
        elif not isinstance(error, DeviceError):
            self.set_error(error)
        self.update_preview()
        self.update_controls()

    async def poll(self) -> None:
        worker = self.worker
        if (
            worker is None
            or not self.transport.connected
            or self.busy
            or not worker.idle
        ):
            return
        worker.request_reconciliation()

    async def command(self, command: str | Callable[[], str]) -> None:
        worker = self.worker
        if (
            self.busy
            or worker is None
            or not self.transport.connected
            or self.status is None
            or self.state.synchronizing
        ):
            return
        if callable(command):
            command = command()
        self.pending_commands += 1
        self.message.set_text("")
        self.update_controls()
        try:
            await worker.execute(command)
            if command.startswith("POWER:") and self.pending_power is not None:
                self.power_response_received = True
                if self.power_state_confirmed and not self.state.degraded:
                    self.pending_power = None
                else:
                    self.power_reconciling = True
                    worker.request_reconciliation()
        except Exception as error:
            if not self.transport.connected:
                self.clear_status()
                self.set_connection("Disconnected", "disconnected")
            if command.startswith("POWER:") and self.pending_power is not None:
                self.power_reconciling = True
            if self.transport.connected:
                worker.request_reconciliation()
                if isinstance(error, ValueError):
                    self.message.set_text("Bluetooth data error. Synchronizing…")
                else:
                    self.set_error(error)
            else:
                self.message.set_text("Bluetooth connection lost.")
        finally:
            self.pending_commands = max(0, self.pending_commands - 1)
            self.update_controls()

    async def refresh_after_error(self) -> None:
        worker = self.worker
        if worker is not None:
            worker.request_reconciliation()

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

    def score_color_changed(self, side: str) -> None:
        self.score_color_labels[side].set_text(
            (self.score_colors[side].value or "").upper()
        )
        if not self.syncing_score_colors:
            self.score_color_dirty[side] = True

    def sync_score_colors(self, status: Status | None) -> None:
        if status is None:
            return
        self.syncing_score_colors = True
        try:
            for side, color in (
                ("LEFT", status.score_color_left), ("RIGHT", status.score_color_right)
            ):
                if color is not None and not self.score_color_dirty[side]:
                    self.score_colors[side].set_value(f"#{color}")
                    self.score_color_labels[side].set_text(f"#{color}")
        finally:
            self.syncing_score_colors = False

    async def score_action(self, command: str, color_side: str | None = None) -> None:
        worker = self.worker
        if (
            self.score_pending or not self.score_supported or self.busy
            or worker is None or not self.transport.connected
            or self.status is None or self.state.synchronizing or self.state.degraded
        ):
            return
        self.score_pending = True
        self.score_color_pending = color_side
        self.update_controls()
        await self.command(command)
        if self.worker is worker and self.transport.connected and self.score_pending:
            self.score_reconciling = True
            worker.request_reconciliation(priority=0)
            self.update_controls()

    async def change_score(self, side: str, increment: bool) -> None:
        if side not in ("LEFT", "RIGHT") or self.status is None:
            return
        value = self.status.score_left if side == "LEFT" else self.status.score_right
        if value is None or (increment and value >= 99) or (not increment and value <= 0):
            return
        await self.score_action(score_step(side, increment))

    async def set_scoreboard(self) -> None:
        try:
            command = score_set(
                self.whole_number(self.score_inputs["LEFT"].value),
                self.whole_number(self.score_inputs["RIGHT"].value),
            )
        except ValueError as error:
            self.set_error(error)
            return
        await self.score_action(command)

    async def apply_score_color(self, side: str) -> None:
        try:
            command = score_color_command(side, self.score_colors[side].value or "")
        except ValueError as error:
            self.set_error(error)
            return
        await self.score_action(command, side)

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


@ui.page("/", dark=True)
def index() -> None:
    Facilitator()


if __name__ in {"__main__", "__mp_main__"}:
    ui.run(
        host="127.0.0.1", port=8080, title="Facilitator display",
        reload=False, show=True,
    )
