# Linux handover: BLE event pipeline

## Current state

The protocol-v2 desktop and ESP32-C3 firmware changes are being published on
`main` for Linux pickup. They add a serialized desktop BLE command worker,
revision-aware state snapshots and timer projection, firmware command queuing,
and revisioned state events. Desktop and firmware must be upgraded together;
the desktop rejects firmware without the v2 `EVENT` and `REVISION`
capabilities.

**Validation is pending.** No desktop tests, firmware host tests, or firmware
builds were run on macOS. Static review and `git diff --check` are not substitutes
for Linux validation or physical-board acceptance.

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
```

Record the Linux environment, exact commands, and results. Fix failures on
Linux and rerun the affected checks; do not treat a successful host test as
proof that the ESP32-C3 build or BLE behavior works.

## OTA and physical acceptance

The ESP32-C3 is **not connected over USB**. Firmware deployment is OTA-only:

1. Confirm the configured OTA target is the intended board, reachable from
   Linux on the trusted network, and that a realistic recovery path exists.
   Do not assume USB upload, USB serial logs, or USB recovery. If reachability
   or recovery is uncertain, defer flashing.
2. Deploy the firmware through the configured Wi-Fi OTA path and use the
   matching protocol-v2 desktop.
3. Perform at least 50 mixed UI actions, including repeated timer
   start/pause/resume/stop, counter configuration and steps, color/brightness,
   power, timer completion, and state reconciliation.
4. Verify reported state against the physical display throughout and with a
   final STATUS. Record disconnects, resets, boot IDs, revisions, uncertain
   command outcomes, and recovery results. Observe the actual LEDs; tests and
   STATUS responses do not prove physical LED behavior.

Acceptance requires no unplanned disconnect/reset, agreement between desktop
state and the board after actions and final STATUS, correct event/reconciliation
behavior, and successful reconnect synchronization after a deliberate restart.
Document failures as failures; do not claim reliability until this run passes.
