# BLE facilitator display

This independent ESP32-C3 firmware provides a clock, a manual game counter,
an automatic timer, and a generic two-sided Scoreboard controlled using BLE
UART text commands. It does not
provide MQTT, Home Assistant, or sensor modes.

> **Scoreboard verification boundary:** Scoreboard source and automated host
> tests have been added, but this version has not been compiled for ESP32,
> uploaded, tested over OTA, or physically verified. Its binary size and OTA
> headroom are unknown until a later compile. Historical measurements below
> apply only to earlier builds, not the Scoreboard version. It is not
> release-ready.
> Linux pickup and acceptance steps are in the
> [Scoreboard handover](../docs/scoreboard-linux-handover.md).

The BLE transport uses NimBLE-Arduino and the Nordic UART Service UUIDs.
For facilitator controls without typing commands, see the
[desktop app guide](../desktop/README.md).

> **Hardware verification:** Wi-Fi OTA switching was tested in both directions
> on the ESP32-C3. With LEDs disconnected, BlueZ tests verified BLE UART
> commands, notifications and reconnection, including clearing a partial command
> on disconnect. Mode, color, brightness and up- and down-counter settings
> survived reboot; the down-counter continued counting after reboot. Original
> settings were restored and verified after another reboot. BLE timer tests
> verified count-up and countdown, pause/resume, held completion and
> acknowledgement. A countdown setting survived a reboot without resuming the
> running timer, and `DOWN:0` was restored and verified after another reboot.
> A USB reflash of the facilitator succeeded with LEDs disconnected; BLE
> `PING` and `STATUS` matched the preflash settings, and Wi-Fi OTA was
> advertised again. The USB upload did not erase NVS. This does not establish
> recovery after an interrupted OTA transfer or from an invalid image.
> A later facilitator update succeeded over Wi-Fi OTA with the LEDs connected;
> Linux GUI controls and the diagnostic command were exercised against the
> board. Physical LED output, Bluefruit compatibility, brightness persistence
> after that update, interrupted OTA transfers and recovery remain to be
> verified. USB fallback is available for the current setup, but recovery from
> an interrupted OTA transfer remains unverified.
> Intermittent unexpected LED colors were subsequently reported with BLE
> firmware, while the MQTT firmware had appeared stable. BLE now avoids
> retransmitting unchanged frames more than once per second, except when the
> output changes. This mitigation was included in the November 24 OTA update
> but has not yet been physically tested; it does not establish the cause or
> guarantee clean output.

> **Protocol-v2 and size verification:** The event/revision protocol and
> serialized command handling build on Linux, and the BLE host tests and
> desktop tests pass. Replacing the RGB `sscanf` path reduced the BLE OTA image
> from 1,312,912 to 1,296,736 bytes; this is below the documented 1,310,720-byte
> slot by 13,984 bytes. A prior USB read confirmed the board's two 1,310,720-byte
> OTA slots and their partition table matches the current build. Wi-Fi OTA
> succeeded on November 24, 2026; protocol-v2 INFO/STATUS and RGB commands were
> verified over BLE. A subsequent notification-backpressure fix was uploaded
> and passed 60 brightness/STATUS checks with LEDs disconnected. Physical LED
> behavior and the full acceptance run after these updates remain unverified.
> The TXID/disconnect changes build to 1,298,720 bytes, leaving 12,000 bytes
> in the documented OTA slot. They have not yet been deployed or physically
> validated.

> **Show Mode build:** `.venv/bin/pio run -e c3_supermini_ble` succeeds with
> all five effects and Auto Show. The generated `firmware.bin` is **1,306,144
> bytes** against the documented **1,310,720-byte** OTA slot, leaving **4,576
> bytes**. The pre-Show build measured immediately before implementation was
> 1,301,024 bytes, so this feature adds 5,120 bytes in that build. The result
> is below the preferred 8–12 KiB margin and only 480 bytes above the 4 KiB
> review threshold; do not treat that as comfortable future headroom. PlatformIO
> reports 49,088/327,680 bytes RAM and an ELF flash figure that is not the raw
> upload binary size. With `DIAGLOG` added the binary is 1,307,008 bytes,
> leaving 3,712 bytes (below the 4 KiB review threshold). BLE host tests and 56
> desktop tests pass. No physical
> visual or BLE/RMT acceptance has been run for Show Mode.

## Configuration and build

From the repository root, copy [the configuration template](config/ble_config.example.h)
to `ble/config/ble_config.h`. This local file is ignored by Git. Configure the
BLE device name and Wi-Fi credentials for OTA. If a local file already exists,
edit it instead of overwriting it.

- Display geometry is shared with the root MQTT firmware in
  [`include/display_hardware.h`](../include/display_hardware.h). The physical
  layout is `DD:D.D`: four seven-segment digits (28 segments), a two-dot
  colon, and one decimal point between digits three and four. At four LEDs per
  segment and one LED per dot, this requires 115 LEDs; the count is calculated
  from the layout. Punctuation LEDs use 100% brightness scaling in all modes.
  Inline per-module pixel counts are supported; compile-time validation requires
  the punctuation and digit positions used by both firmwares.
- The default data pin is GPIO 27 for the Wemos board. The C3 PlatformIO
  environments override it with GPIO 4. Do not define separate layout, LED
  count, or data-pin overrides in `ble_config.h`.
- Geometry validation checks the layout and buffer size, not actual modules,
  LED count, chain direction, or wiring. See the
  [hardware checklist](../docs/hw_checklist.md) before connecting LEDs.
- `USE_NVS_PERSISTENCE` enables restoring display mode, counter value,
  direction and target, color, brightness, and configured timer settings.
  Settings are saved after two seconds without changes. A running timer is
  **not** resumed after reboot.
- The example's initial overall brightness is 179/255 (approximately 70%);
  an existing local `DEFAULT_BRIGHTNESS` overrides this at build time, and
  saved NVS brightness takes precedence at startup. Colon and decimal-point
  color channels are scaled to 110% of digit channels, capped at 255 before
  overall brightness is applied, so saturated channels cannot become brighter.
- `USE_NTP_SYNC` enables NTP over Wi-Fi. With NTP disabled, send a Unix
  timestamp over BLE after startup. The clock displays `----` until set.
- The timer uses the display's configured brightness. At brightness zero or
  with power off, its completion indication will not be visible.

Use the workspace virtual environment:

```sh
.venv/bin/pio run -e c3_supermini_ble
sh ble/tests/run-host-tests.sh
```

For an accessible test board, USB upload can be performed with:

```sh
.venv/bin/pio run -e c3_supermini_ble -t upload --upload-port /dev/ttyACM0
.venv/bin/pio device monitor -b 115200
```

Adjust the serial port for the board. See the [hardware checklist](../docs/hw_checklist.md)
before connecting LEDs and power.

## BLE UART commands

Connect using a BLE UART client such as Bluefruit Connect and send
newline-terminated text. Commands are case-insensitive. Responses are
`OK:<command>:<data>`, `ERROR:<command>:<reason>`, PONG, INFO, STATUS,
MODES, and asynchronous EVENT lines. Bluefruit app compatibility still needs
hardware testing.

Commands may optionally be prefixed with `@<id>:` where the decimal ID is
1–4294967295, with no leading zeroes. A tagged command's response is prefixed
with the same ID, for example `@17:POWER:OFF` produces
`@17:OK:POWER:off`, and `@18:STATUS` produces `@18:STATUS:...`. Errors,
INFO, MODES and PONG use the same prefix; EVENT is always untagged. Untagged
commands retain the original responses for manual UART clients. Invalid IDs
are rejected; queue overflow reports tagged `ERROR:COMMAND:BUSY` where the
ID is valid. If even the bounded rejection queue fills, the client is
disconnected rather than silently losing replies.

For generic GATT clients, subscribe to notifications on the Nordic UART TX
characteristic `6e400003-b5a3-f393-e0a9-e50e24dcca9e` and write commands to
the RX characteristic `6e400002-b5a3-f393-e0a9-e50e24dcca9e`. RX supports
both writes with and without response; TX is read/notify-only. Responses may
arrive fragmented across notifications, or multiple newline-delimited messages
may arrive in one notification. The client must buffer by newline and classify
each complete line independently.

The Bluefruit NeoPixel and Controller tabs use their own packet protocols;
this firmware does not implement those controls. Use the UART text interface.

### Display and clock

```text
COLOR:FF0080
BRIGHT:150
MODE:TIME
MODE:COUNTER
MODE:SCOREBOARD
MODE:TIMER
MODE:OFF
POWER:ON
POWER:OFF
SYNC_TIME:1700000000
DIAG:START
DIAG:STOP
SHOW:RAINBOW
SHOW:SNAKE
SHOW:SPINNER
SHOW:SPARK
SHOW:RACE
SHOW:AUTO
SHOW:STOP
OTA:ENABLE
OTA:DISABLE
OTA:STATUS
STATUS
INFO
MODES
PING
DIAGLOG
RESET
```

Color is six hexadecimal RGB digits; brightness is 0–255. `POWER:OFF`
blanks the LEDs without stopping a running timer. `SYNC_TIME` takes seconds
since the Unix epoch; it does not fetch the time from the phone automatically.
`INFO` advertises the protocol version, supported capabilities, and a
per-boot identifier. `STATUS` is a complete authoritative snapshot including
display/timer state, configured counter direction and target, saved timer
setting, clock-set state, diagnostic state, authoritative OTA state, and
selected Show Mode.
Scoreboard-capable snapshots additionally include `ScoreLeft`, `ScoreRight`,
`ScoreColorLeft`, and `ScoreColorRight`, even when another mode is active.
`DIAGLOG` is a read-only diagnostic for use without USB serial: it reports
the last reset reason (`POWERON`, `BROWNOUT`, `SW`, `PANIC`, `INT_WDT`,
`TASK_WDT`, `WDT`, `OTHER`), the number of BLE disconnects, the last
disconnect reason code, notification-timeout count, and uptime in seconds at
the last disconnect, and the number of connected peers. Notifications are
sent only to the connection that issued the command, and a new connection
disconnects any stale peer. Counters live in RTC memory, survive resets, and are
cleared on power-on. The desktop app logs the line after connecting.
`RESET` restores defaults, including volatile Scoreboard scores and colors,
and clears only the BLE settings namespace; it does not reboot the board.

### Show Mode

Show Mode runs rendering locally on the ESP32-C3; BLE carries only effect
selection and authoritative state, never animation frames. Choose one of
Rainbow (coherent, slowly shifting digit colors), Snake (a bright segment head
with a short geometric tail), Spinner (phase-offset outer-segment wave), Spark
(bounded short-lived segment lights), Race (four digits compete to complete),
or Auto Show (cycles through those five effects in order, about 12 seconds per
effect). The effects use fixed defaults and require no extra libraries.
Showcase effects render only the four digits; colon and decimal-point LEDs stay
off.

Show is a temporary rendering overlay. A running timer continues in the
background; `SHOW:STOP` restores the current underlying mode and timer value.
Accepted normal state-changing commands end Show; read-only queries, rejected
commands, and Scoreboard color changes do not. Counter operations select
Counter when they preempt Show. `POWER:OFF` stops Show and blanks the LEDs without stopping or resetting
the timer/counter/clock; `POWER:ON` restores the normal display. The effects
respect the configured brightness up to 255/255 and do not alter the saved
normal brightness.

An accepted LED diagnostic takes over rendering. Show continues during OTA
CONNECTING/READY for coexistence testing, and stops when OTA enters UPDATING.
A BLE disconnect does not stop device-owned Show. Show is not persisted: a
reboot starts with `Show=OFF`.

### Temporary Wi-Fi / OTA maintenance mode

Normal BLE facilitator operation keeps Wi-Fi off and does not start the OTA
service. Wi-Fi and OTA are enabled together with `OTA:ENABLE`.

`OTA:ENABLE` acknowledges with `OK:OTA:enabling` and does not imply that Wi-Fi
has connected or OTA is ready. The authoritative state appears in STATUS and
EVENT lines as `OTA=OFF`, `OTA=CONNECTING`, `OTA=READY`, `OTA=UPDATING`, or
`OTA=ERROR`. READY snapshots include `OTA_IP=<address>` and error snapshots
include a short `OTA_ERROR=<reason>`.

Normal operation remains BLE-controlled: `SYNC_TIME` does not require Wi-Fi,
and timer, counter, display, and brightness state are unchanged by OTA mode.
Wi-Fi association has a 30-second timeout. READY OTA mode has a 10-minute idle
maintenance timeout; an active OTA transfer sets UPDATING and suppresses that
timeout. BLE remains active while OTA mode is enabled.

Configure Wi-Fi credentials and, optionally, `OTA_PASSWORD` in
`ble/config/ble_config.h`. USB upload remains the recovery method. This
feature does not add a boot-time OTA window.

### Protocol version 2 state events

The Facilitator desktop requires protocol version 2 with `EVENT`, `REVISION`,
and `TXID` capabilities. A firmware without those capabilities is reported
as incompatible rather than silently falling back to polling. Show Mode is an
additive `SHOW` capability; the desktop keeps other controls available on an
older v2 device and disables the Show controls when that capability is absent.
Scoreboard similarly advertises `SCOREBOARD`. The updated desktop supports
older v2 snapshots and disables Scoreboard when unsupported. An older desktop
with a fixed snapshot parser cannot parse the expanded firmware snapshots:
update firmware and desktop together.

Example INFO:

```text
@2:INFO:Device=BLE_7SEG_C3|Protocol=2|Capabilities=EVENT,REVISION,TXID,OTA,SHOW,SCOREBOARD|Boot=4A92C013
```

STATUS and EVENT carry the same complete state fields. EVENT is emitted only
when meaningful authoritative state changes; the timer does not emit a BLE
message every second. The desktop locally projects the running timer between
state updates.

```text
@3:STATUS:4A92C013:42|Device=BLE_7SEG_C3|Mode=SCOREBOARD|Color=FF00FF|Bright=150|Counter=3|Power=on|TIMER:STOPPED:DOWN:00:00|CounterDirection=UP|CounterTarget=10|TimerSetting=DOWN:300|Clock=set|Diagnostic=off|OTA=OFF|OTA_IP=none|OTA_ERROR=none|Show=OFF|ScoreLeft=7|ScoreRight=12|ScoreColorLeft=0000FF|ScoreColorRight=00FF00
EVENT:4A92C013:43|Device=BLE_7SEG_C3|Mode=SCOREBOARD|Color=FF00FF|Bright=150|Counter=3|Power=on|TIMER:STOPPED:DOWN:00:00|CounterDirection=UP|CounterTarget=10|TimerSetting=DOWN:300|Clock=set|Diagnostic=off|OTA=OFF|OTA_IP=none|OTA_ERROR=none|Show=OFF|ScoreLeft=8|ScoreRight=12|ScoreColorLeft=0000FF|ScoreColorRight=00FF00
```

The unsigned 32-bit revision advances once per meaningful state transition
within a boot. It is not persisted; the 32-bit boot identifier distinguishes
restarts, and revision comparisons use wrap-safe ordering only within one boot.
Timer progression and animation frames do not advance the revision. Events
cover timer configuration/lifecycle/completion/acknowledgement, selected Show
Mode, mode, counter, Scoreboard scores/colors, display power/color/brightness, clock synchronization,
and LED-test start/stop/expiry. AUTO's internal effect changes are rendering
state, not events.
STATUS reconciles missed or inconsistent events and establishes the baseline
after subscribe/reconnect.

The firmware frames incoming commands in the NimBLE callback but executes
them from its main loop through a bounded queue. Replies and events are
therefore sent from one owner context. The queue holds eight complete
commands; overflow or an overlong command returns `ERROR:COMMAND:BUSY`.
The Facilitator desktop likewise uses one outgoing worker; only one
request/response transaction is in flight. Its 32-bit transaction IDs are
never reused during a desktop process, even across sessions; on exhaustion
restart the desktop app. The transport clears buffered input before
subscribing in a new session. Late replies are logged and discarded, never
matched to a later request.
Timeout does not prove a mutation failed: the desktop does not automatically
replay it and instead reconciles with STATUS. A true BLE disconnect still
requires manual reconnect.

`DIAG:START` shows every digit segment, colon and decimal point as `88:8.8`
in dim red for up to 30 seconds; `DIAG:STOP` ends it earlier. The test
requires power on, a mode other than OFF, nonzero brightness, and a stopped
timer. It does not change saved display settings. Other control commands end
the test. A disconnect stops the test on the main loop, restores the normal
display, and advances the state revision; the next STATUS reports
`Diagnostic=off`. No disconnect event is sent to the departed client, and a
normal running timer is not stopped.

### Scoreboard

```text
SCORE:SET:7:12
SCORE:LEFT:INC
SCORE:LEFT:DEC
SCORE:RIGHT:INC
SCORE:RIGHT:DEC
SCORE:RESET
SCORE:COLOR:LEFT:0000FF
SCORE:COLOR:RIGHT:00FF00
SCORE:SHOW
```

LEFT and RIGHT are generic positions, not fixed colors or names. Each score is
an integer from 0 to 99; invalid values and steps beyond either boundary are
rejected, not wrapped. `SET`, `SHOW`, `RESET`, and successful steps select
Scoreboard; `MODE:SCOREBOARD` also selects it. Color commands change only the
chosen side without selecting the mode. `RESET` sets both scores to zero and
preserves colors and other settings. Commands return `OK:SCORE:<left>:<right>`
with the normal optional TXID echo; STATUS/EVENT, not this reply, are
authoritative. Steps are non-idempotent: a timeout has an uncertain outcome,
so reconcile with STATUS rather than retrying.

The display uses the two left and two right digits with a muted neutral colon.
Single-digit scores, including zero, use the outer digit and leave the inner
digit dark; two-digit scores use both digits. For example, 7:12 displays
`7_:12` and 0:5 displays `0_:_5`, where `_` means LEDs off.
Default left RGB is `0000FF`, right is `00FF00`, and the
separator is `202020`, all under the existing global brightness. Colors do not
change the normal display color. Power off preserves Scoreboard state, and
power on restores it if it remains the selected mode. LED diagnostics and Show
retain their normal precedence; other controls end diagnostics as before.
Timer Start, Counter operations, or Clock selection take the display. A running
timer remains active; when it finishes it reclaims the display, and an already
finished timer does so again until acknowledged. Score commands do not reset
the timer. OTA mode and BLE disconnect do not reset Scoreboard state.

Scores and side colors are not persisted. A reboot restores scores to zero and
default colors, and restores the last selected non-Scoreboard mode when NVS
persistence is enabled. Other normal settings continue to be saved.

### Deferred Scoreboard acceptance

1. Compile the base and Scoreboard builds, record both binary sizes, the OTA
   partition size, size delta, and remaining headroom; upload the firmware.
2. Connect the desktop and confirm 0:0, the default side colors, blank tens,
   visible zeros, and neutral colon on the physical display.
3. Exercise 9→10 and 10→9 on each side, boundaries 0/99, and 42:7; change
   both colors and reset while confirming the colors remain.
4. Disconnect/reconnect and confirm state recovery; test power off/on,
   diagnostics restoration, and Timer/Counter/Clock/Show/Scoreboard switching.
5. Perform at least 50 mixed score operations and record BLE disconnects and
   reasons. Perform OTA and retest after reboot, including volatile state.

### Manual counter

```text
COUNTER:UP:10
COUNTER:DOWN:10
COUNTER:NEXT
COUNTER:+1
COUNTER:-1
COUNTER:42
```

`UP:10` starts at zero and advances to 10; `DOWN:10` starts at 10 and
advances to zero. Each `NEXT` advances one step and reports an error at the
endpoint. Relative changes and absolute values are also accepted, clamped to
0–9999 for relative changes.

### Timer

```text
TIMER:START:DOWN:300
TIMER:START:UP:300
TIMER:START:UP
TIMER:SET:DOWN:300
TIMER:START
TIMER:PAUSE
TIMER:RESUME
TIMER:STOP
TIMER:SET:DOWN:0
TIMER:STATUS
```

The first example counts down from five minutes; the second counts up to
five minutes. `START:UP` counts up without a chosen target, stopping at
99:59. Timers display MM:SS and accept targets up to 5999 seconds. `SET`
stores a direction and duration for a subsequent `START` without starting
the timer; `SET` stops any running timer. `SET:DOWN:0` clears the saved
countdown setting. Set a positive countdown duration before starting it.

On completion, the final value flashes red until acknowledged. `TIMER:STOP`
acknowledges and returns to the clock; a new timer or a switch to another
mode also acknowledges it. A timer that completes while another mode is
shown switches the display back to TIMER. If the LEDs are powered off, turn
them back on to see the indication.

## Wi-Fi OTA and firmware switching

The facilitator and root PlatformIO/MQTT firmware both use ArduinoOTA over
Wi-Fi. These OTA listeners currently have **no password**; use only a trusted
network. The `OTA` BLE text command does not perform an update.

Before attempting a round trip, ensure both firmware configurations contain
the appropriate Wi-Fi settings, the board's actual partition layout supports
both images, and USB recovery is available. The generated default partition
tables for the two C3 builds match, but this does not prove the layout on an
already-flashed device. Firmware that boots but cannot connect to Wi-Fi or
serve OTA may require physical recovery; automatic rollback is not established.

Provide the IP address of the **currently running** firmware:

```sh
# Root MQTT firmware -> facilitator firmware:
.venv/bin/pio run -e c3_supermini_ble_ota -t upload --upload-port <current-ip>

# Facilitator firmware -> root MQTT firmware:
.venv/bin/pio run -e c3_supermini_ota -t upload --upload-port <current-ip>
```

The configured IP addresses in the OTA environments are examples. If the
firmware reconnects with a different address, use its new address for the
return upload. Repeat both directions as needed and test interrupted transfers
and recovery before sealing the case. Also verify clock synchronization on the
actual device.

Check the actual generated `.bin` size against the device's OTA slot size
before uploading; PlatformIO's reported program size can be smaller than the
binary. The tested board has 1,310,720-byte OTA slots, and the facilitator
image is close to that limit.

The board connects back to the uploading computer on a TCP port. If the
computer's firewall blocks PlatformIO's random callback port, build first and
use a fixed, allowed callback port and the computer's reachable IP address:

```sh
.venv/bin/pio run -e c3_supermini_ble_ota
.venv/bin/python "$HOME/.platformio/packages/framework-arduinoespressif32/tools/espota.py" \
  -i <device-ip> -I <computer-ip> -P <allowed-tcp-port> \
  -f .pio/build/c3_supermini_ble_ota/firmware.bin -t 60
```

Check the binary size before running the upload command. Limit any firewall
rule to the device and chosen port.

## Troubleshooting

- Check the configured pin, layout, LED count, power and data-chain direction
  against the [hardware checklist](../docs/hw_checklist.md).
- For intermittent wrong colors, the ESP32-C3's non-DMA RMT LED output can
  be affected by Wi-Fi or Bluetooth interrupt timing; see
  [Espressif's RMT FAQ](https://github.com/espressif/esp-faq/blob/master/docs/en/software-framework/peripherals/rmt.rst).
  This is a possible cause, not a diagnosis of a particular display. Check
  signal and power as well; do not change live wiring.
- For an empty clock, configure NTP or send `SYNC_TIME:<unix-seconds>`.
- For missing OTA, check Wi-Fi credentials and the serial output. OTA is not
  available until Wi-Fi connects.
- For BLE commands, use UART text with a newline and try `PING`. No
  configurable inactivity timeout or RSSI reporting is implemented. If a
  GATT write fails, check that the client selected RX, not the notify-only TX
  characteristic, and inspect its advertised flags.
- NVS initialization and save/load failures are reported on the serial console.
  Initialization failure halts rather than erasing the shared NVS partition.
