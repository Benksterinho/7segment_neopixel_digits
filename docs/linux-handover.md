# Linux handover: BLE event pipeline

## Current state

The protocol-v2 desktop and ESP32-C3 firmware changes are being published on
`main` for Linux pickup. They add a serialized desktop BLE command worker,
revision-aware state snapshots and timer projection, firmware command queuing,
and revisioned state events. Desktop and firmware must be upgraded together;
the desktop rejects firmware without the v2 `EVENT` and `REVISION`
capabilities.

The Linux automated validation and OTA smoke checks below have been run.
Physical LED behavior and the full acceptance run remain unverified.

## Fetch the handover

On the Linux machine, preserve any local work, then fetch and fast-forward the
branch:

```sh
git fetch origin main
git switch main
git pull --ff-only origin main
```

If the worktree is dirty or the branch cannot fast-forward, stop and resolve
that safely before proceeding; do not discard local changes.

## Linux validation

From the repository root, run:

```sh
PYTHONPATH=desktop .venv/bin/python -m unittest discover -s desktop/tests -v
sh ble/tests/run-host-tests.sh
.venv/bin/pio run -e c3_supermini_ble
.venv/bin/pio run -e c3_supermini_ble_ota
```

Results on the Linux host:

- Environment: CachyOS Linux, kernel `7.3.5-2-cachyos`, `x86_64`; Python
  `3.14.10`; PlatformIO Core `6.2.0`.
- `PYTHONPATH=desktop .venv/bin/python -m unittest discover -s desktop/tests -v`
  — passed, 26 tests.
- `sh ble/tests/run-host-tests.sh` — passed; all six compiled host-test
  executables originally completed successfully. The notification fix adds
  a seventh host-test executable.
- `.venv/bin/pio run -e c3_supermini_ble` — passed; migrating the BLE source
  filter to `build_src_filter` removed its deprecation warning.
- `.venv/bin/pio run -e c3_supermini_ble_ota` — passed after BLE sanitation.
  The measured `firmware.bin` is `1296736` bytes, a `16176`-byte reduction
  from the `1312912`-byte baseline.

These automated results do not prove physical LED behavior or BLE reliability.
The user confirmed that TCP port `3233` is open in the firewall and USB
fallback is possible.

The sanitized OTA image is `13984` bytes below the documented default OTA slot
of `1310720` bytes. An earlier USB read of this board's partition table
confirmed both OTA slots are `1310720` bytes and match the current generated
partition table. USB recovery after an interrupted OTA remains untested.

On November 24, 2026, Wi-Fi OTA returned success and the board reconnected.
The desktop BLE transport verified protocol 2, `EVENT` and `REVISION`, and
matching INFO/STATUS boot IDs. Live RGB tests accepted uppercase and lowercase
hex, rejected malformed input, observed events and matching status revisions,
and restored the original color. The Linux GUI synchronized with the board,
completed three timer start/pause/resume/stop cycles, and observed and
acknowledged a countdown completion. The original timer setting and display
state were restored; the clock was unset after reboot. One GUI reconnection
attempt failed with a Bluetooth disconnect; a subsequent retry succeeded.
Five subsequent read-only desktop BLE reconnects synchronized successfully
with the same boot ID and revision. These checks do not replace the physical
acceptance run below.

During subsequent manual testing, the BLE connection dropped while applying
brightness; a reconnect produced malformed `PONGPONG` data and timed out.
A later test reproduced `PONGPONG` when two BLE clients on the Linux host
subscribed to the same display: each notification was delivered twice. The
desktop now prevents two tabs in the same process from connecting to the
same display; other BLE apps or separate desktop processes must still be
disconnected. A two-tab GUI test confirmed the second connection is rejected
and can connect after the first tab disconnects.
A later read-only reconnect also failed before any brightness command. One
20-second scan received one advertisement at -94 dBm, indicating a weak
signal at that moment; the cause of the disconnect is not established.
The desktop's unhandled-future warning on disconnect was fixed and regression
tested. With LEDs disconnected and the board on USB, another brightness test
timed out after two successful changes, while a later four-change test passed
at -78 dBm. Opening the USB serial port coincided with a board reset reported as
`USB_UART_CHIP_RESET`; the capture showed no further reset or firmware error
during that later test. A subsequent serial-monitored stress test caught a
failed BLE notification while sending the final newline of a STATUS response;
the desktop then timed out waiting for that line. The diagnostic restored
brightness to its pre-test value of 161.

The firmware now combines the newline with the response chunks and retries
failed notifications for up to 100 ms. If sending still fails, it disconnects
the client rather than leaving a partial line in the stream. Host tests and
both firmware builds pass; the new OTA image is `1297248` bytes, leaving
`13472` bytes in the verified slot. The update was uploaded over Wi-Fi OTA.
With LEDs disconnected, a serial-monitored test verified 60 brightness changes,
60 matching events, and STATUS reconciliation without firmware errors; the
updated desktop GUI also applied and restored brightness successfully. The
clock was unset after the serial port reset the board. Restart any existing
desktop process to load its fixes. The original link-drop cause remains
uncertain, and physical LED testing is still needed.

## OTA and physical acceptance

The user reports USB fallback is possible. A previous USB reflash succeeded,
but recovery from an interrupted OTA transfer remains unverified.

1. Use the matching protocol-v2 desktop.
2. Perform at least 50 mixed UI actions, including repeated timer
   start/pause/resume/stop, counter configuration and steps, color/brightness,
   power, timer completion, and state reconciliation.
3. Verify reported state against the physical display throughout and with a
   final STATUS. Record disconnects, resets, boot IDs, revisions, uncertain
   command outcomes, and recovery results. Observe the actual LEDs; tests and
   STATUS responses do not prove physical LED behavior.

Acceptance requires no unplanned disconnect/reset, agreement between desktop
state and the board after actions and final STATUS, correct event/reconciliation
behavior, and successful reconnect synchronization after a deliberate restart.
Document failures as failures; do not claim reliability until this run passes.
