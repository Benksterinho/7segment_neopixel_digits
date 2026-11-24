"""Authoritative device state and display-only timer projection."""

import time
from dataclasses import replace

from protocol import DeviceSnapshot, Status


class DeviceState:
    def __init__(self) -> None:
        self.connected = False
        self.synchronizing = False
        self.snapshot: DeviceSnapshot | None = None
        self.received_at: float | None = None
        self.timer_anchor_at: float | None = None
        self.timer_anchor_value: int | None = None
        self.last_communication_at: float | None = None
        self.degraded = False
        self.error: str | None = None
        self.reconciliation_required = False
        self.pending_operations: set[int] = set()

    @property
    def status(self) -> Status | None:
        return self.snapshot.status if self.snapshot is not None else None

    def begin_connection(self) -> None:
        self.connected = True
        self.synchronizing = True
        self.snapshot = None
        self.received_at = None
        self.timer_anchor_at = None
        self.timer_anchor_value = None
        self.last_communication_at = None
        self.degraded = False
        self.error = None
        self.reconciliation_required = False

    def disconnect(self, error: str | None = None) -> None:
        self.connected = False
        self.synchronizing = False
        self.snapshot = None
        self.received_at = None
        self.timer_anchor_at = None
        self.timer_anchor_value = None
        self.error = error
        self.degraded = bool(error)
        self.reconciliation_required = False
        self.pending_operations.clear()

    def communication_succeeded(self, received_at: float | None = None) -> None:
        self.last_communication_at = (
            time.monotonic() if received_at is None else received_at
        )

    def accept_snapshot(
        self,
        incoming: DeviceSnapshot,
        source: str,
        received_at: float | None = None,
    ) -> bool:
        now = time.monotonic() if received_at is None else received_at
        current = self.snapshot
        if current is None or incoming.boot_id != current.boot_id:
            if source != "STATUS":
                self.degraded = True
                self.synchronizing = True
                self.reconciliation_required = True
                return False
            self.snapshot = incoming
            self.received_at = now
            self._reset_timer_anchor(incoming, now)
            self.last_communication_at = now
            self.synchronizing = False
            self.degraded = False
            self.error = None
            self.reconciliation_required = False
            return True

        delta = (incoming.revision - current.revision) & 0xFFFFFFFF
        if delta == 0:
            if incoming == current:
                if source == "STATUS":
                    self.received_at = now
                    self.degraded = False
                    self.reconciliation_required = False
                    self.error = None
                self.communication_succeeded(now)
                return False
            if source == "STATUS" and self._same_state_except_timer_tick(current, incoming):
                projected = self.projected_timer_seconds(now)
                reported = self._reported_timer_seconds(incoming)
                if projected != reported:
                    self._set_timer_anchor(incoming, now)
                self.snapshot = incoming
                self.received_at = now
                self.communication_succeeded(now)
                self.synchronizing = False
                self.degraded = False
                self.reconciliation_required = False
                self.error = None
                return True
            else:
                self.degraded = True
                self.reconciliation_required = True
                self.error = "Device state changed without a new revision."
            self.communication_succeeded(now)
            return False
        if delta >= 0x80000000:
            self.communication_succeeded(now)
            return False

        if source == "EVENT" and delta != 1:
            self.degraded = True
            self.reconciliation_required = True
            self.error = "Device state update was missed; synchronizing."
        elif source == "STATUS":
            self.degraded = False
            self.reconciliation_required = False
            self.error = None
            self.synchronizing = False
        self.snapshot = incoming
        self.received_at = now
        self._reset_timer_anchor(incoming, now)
        self.communication_succeeded(now)
        return True

    def projected_timer_seconds(self, now: float | None = None) -> int | None:
        snapshot = self.snapshot
        anchor_at = self.timer_anchor_at
        anchor_value = self.timer_anchor_value
        if snapshot is None or anchor_at is None or anchor_value is None:
            return None
        status = snapshot.status
        if status.mode != "TIMER" or status.timer_state != "RUNNING":
            return None
        now = time.monotonic() if now is None else now
        elapsed = max(0, int(now - anchor_at))
        if status.timer_direction == "DOWN":
            return max(0, anchor_value - elapsed)
        limit = (
            status.timer_setting_seconds
            if status.timer_setting_direction == "UP"
            and status.timer_setting_seconds > 0 else 5999
        )
        return min(max(anchor_value, limit), anchor_value + elapsed)

    @staticmethod
    def _reported_timer_seconds(snapshot: DeviceSnapshot) -> int:
        minutes, seconds = map(int, snapshot.status.timer_time.split(":"))
        return minutes * 60 + seconds

    @staticmethod
    def _same_state_except_timer_tick(
        current: DeviceSnapshot, incoming: DeviceSnapshot
    ) -> bool:
        return (
            current.boot_id == incoming.boot_id
            and current.revision == incoming.revision
            and current.clock_set == incoming.clock_set
            and current.diagnostic == incoming.diagnostic
            and replace(current.status, timer_time=incoming.status.timer_time)
            == incoming.status
            and current.status.timer_state == "RUNNING"
            and incoming.status.timer_state == "RUNNING"
        )

    def _reset_timer_anchor(self, snapshot: DeviceSnapshot, now: float) -> None:
        if snapshot.status.mode == "TIMER" and snapshot.status.timer_state == "RUNNING":
            self._set_timer_anchor(snapshot, now)
        else:
            self.timer_anchor_at = None
            self.timer_anchor_value = None

    def _set_timer_anchor(self, snapshot: DeviceSnapshot, now: float) -> None:
        self.timer_anchor_at = now
        self.timer_anchor_value = self._reported_timer_seconds(snapshot)
