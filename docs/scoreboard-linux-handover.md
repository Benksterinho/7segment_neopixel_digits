# Linux handover: BLE Scoreboard

## Status and boundaries

The generic LEFT/RIGHT Scoreboard source, desktop controls, tests, and
documentation are implemented but **not release-ready**. On the Mac:

- The BLE fake-hardware host suite passed. Apple Clang needed
  `-Wno-unused-private-field` for existing shared-library warnings.
- The desktop suite passed 65 tests using the existing `.venv_mac`. NiceGUI
  construction and the independent color callback were also checked offline.
- The ESP32 firmware was **not compiled or uploaded**; its binary size and OTA
  headroom are **unknown**. OTA and physical display tests were **not run**.
- Historical size and hardware results in the firmware README are for older
  builds, not this Scoreboard version. OTA fit is a material risk.

The Scoreboard changes were uncommitted on `main` at handover preparation;
the base commit was `393a10e` (`Update showcase punctuation and brightness`).
Check the actual state before transferring. Do not assume `git pull` alone
will transfer uncommitted files.

## Transfer and prepare

1. On the Mac, inspect `git status --short` and `git diff --stat`. Transfer the
   complete intended changes by an approved method: for example, commit and
   push them to an appropriate repository/branch, or copy a patch and all
   untracked files separately. The handover document itself may be untracked;
   `git diff` alone does not include untracked files. Do not discard other
   work or overwrite a dirty Linux checkout.
2. On Linux, verify the received source, base commit and `git status`. Record
   the Scoreboard commit or patch identity. The desktop and firmware must be
   updated together: an older desktop cannot parse the expanded snapshots.
3. Use a Linux Python environment with the desktop requirements and
   PlatformIO available. Do not copy the Mac virtual environment. Follow
   local network and installation policy when obtaining any missing tools.
4. Configure `ble/config/ble_config.h` locally using the
   [example](../ble/config/ble_config.example.h). It is Git-ignored and is
   not included in a Git commit or ordinary diff. Preserve any existing
   Linux configuration; do not overwrite it blindly, commit credentials, or
   include secrets in logs. For a meaningful size comparison, use matching
   baseline and Scoreboard configuration, toolchain and dependency versions.

The firmware reference and protocol are in the
[BLE README](../ble/README.md#scoreboard); the desktop workflow is in the
[desktop README](../desktop/README.md#scoreboard).

## Automated tests and comparable firmware sizes

From the Scoreboard checkout, using the existing Linux environment:

```sh
PYTHONPATH=desktop .venv/bin/python -m unittest discover -s desktop/tests -v
sh ble/tests/run-host-tests.sh
```

Record failures and stop to investigate. Host tests use fakes; they do not
prove that the ESP32 build or physical display works.

For a base-versus-Scoreboard comparison, use a **separate** baseline worktree
so the uncommitted or committed Scoreboard checkout stays intact. The commands
below assume `../scoreboard-baseline` does not already exist. If it does,
choose another unused path; do not delete or overwrite it.

```sh
PIO="$PWD/.venv/bin/pio"
git worktree add --detach ../scoreboard-baseline 393a10e
```

Provision the baseline worktree's ignored BLE configuration separately, with
the same effective settings as the Scoreboard checkout. From the Scoreboard
checkout, build the same OTA environment in both worktrees:

```sh
(cd ../scoreboard-baseline && "$PIO" run -e c3_supermini_ble_ota)
"$PIO" run -e c3_supermini_ble_ota
wc -c ../scoreboard-baseline/.pio/build/c3_supermini_ble_ota/firmware.bin
wc -c .pio/build/c3_supermini_ble_ota/firmware.bin
```

Record the base and Scoreboard source identities, both raw `firmware.bin`
sizes in bytes, toolchain/dependency versions, and the difference. Obtain the
**actual board OTA slot size** using an appropriate verified partition-table
inspection and compare it with the build's partition layout. Calculate
`remaining headroom = actual OTA slot bytes - Scoreboard firmware.bin bytes`.
Do not treat PlatformIO's ELF/program-size figure as the raw upload size, or
assume an older measured partition layout applies to this device. If the
image does not fit, the actual slot is uncertain, or the margin is
unacceptable, stop before upload and record the result.

## Upload and physical acceptance

Use the correct board, suitable LED power, a trusted network for OTA, and a
known recovery path. Confirm the current device and host addresses; example IP
addresses in configuration are not authoritative. Do not perform OTA without
the size/partition check. USB recovery has been possible previously, but
recovery after interrupted OTA remains unverified. Consult the
[hardware checklist](hw_checklist.md) and
[OTA instructions](../ble/README.md#wi-fi-ota-and-firmware-switching).

1. Upload the checked Scoreboard firmware using the agreed USB or OTA method.
   Record the method and result. Connect the matching desktop app.
2. Open **Scoreboard** and check default scores 0:0, left blue `0000FF`, right
   green `00FF00`, a muted neutral colon, visible outer zeros, and dark inner
   digits.
3. Verify both sides independently at 0, 1, 9, 10 and 99. In particular,
   check 9→10 and 10→9 on each side and confirm stale inner pixels clear.
4. Set 42:7; change left and right colors independently; reset scores and
   confirm colors remain. Check global brightness and normal display color are
   not overwritten.
5. Disconnect and reconnect the desktop and confirm STATUS restores scores
   and colors. Check power off/on preserves and restores the current state.
6. With the timer stopped, run LED diagnostics and confirm Scoreboard returns
   afterward. Switch among Timer, Counter, Clock, Show and Scoreboard; verify a
   running timer takes display ownership when it finishes.
7. Perform at least 50 mixed score operations. Record physical display
   agreement, BLE disconnects and reasons, boot IDs, revisions, uncertain
   outcomes, and recovery. Confirm a timed-out step is reconciled with STATUS
   rather than replayed.
8. Perform an OTA upgrade after confirming its prerequisites, reconnect, and
   retest. After reboot, verify scores and colors reset to defaults and, with
   NVS enabled, the last non-Scoreboard mode is restored.

Report actual build and test results, including failures, image sizes,
partition size, headroom and physical observations. Do not report physical
verification or release readiness unless the relevant checks pass.
