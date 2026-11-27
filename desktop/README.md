# Facilitator desktop control

This browser interface controls the BLE facilitator firmware from the same
computer over Bluetooth. It does not use Wi-Fi for control or require typing
device commands. The app serves its interface only on `127.0.0.1:8080`.

## Setup and start

Phase 1 runs from source on Linux or macOS with Python 3.10 or newer, a web
browser, and a working Bluetooth adapter. From the repository root, create a
local virtual environment if it does not already exist, then install and run:

```sh
python3 -m venv .venv  # omit if the workspace .venv already exists
.venv/bin/python -m pip install -r desktop/requirements.txt
.venv/bin/python desktop/app.py
```

Open <http://127.0.0.1:8080> if the browser does not open automatically.
Leave the process running while using the interface; stop it with Ctrl+C.
If the port is occupied, stop the other service before starting the app.

On Linux, Bleak uses BlueZ and D-Bus; Bluetooth must be enabled and the
current user must be allowed to use the adapter. On macOS, enable Bluetooth
and grant Bluetooth access to the application or terminal running Python if
prompted. Adapter availability and corporate security policies may restrict
use; consult your administrator rather than bypassing those policies. Linux
and macOS have connected to the ESP32-C3 using Bleak.

## Use

1. Select **Scan**, choose the intended display, and select **Connect**.
   The interface reads its status without changing settings.
2. Use the **Timer**, **Counter**, **Scoreboard**, **Display**, and **Show** tabs to access controls.
   Switching tabs does not change the device mode. The header power icon controls
   the display using its last reported power state.
   Starting a timer replaces any current timer; a confirmation appears when
   the last reported timer is running, paused, or finished. A zero-duration
   count-up has no selected target. A finished timer flashes until
   acknowledged with **Stop / acknowledge** or another normal mode is selected.
   A finished timer retains display priority over Scoreboard until acknowledged.
3. **Sync clock** sets the display clock from the computer; **Show clock**
   selects clock mode. The device shows `----` until its clock is set.
   **Power off** blanks the LEDs but does not stop a running timer.
4. The **Show** tab starts Rainbow, Snake, Spinner, Spark, Race, or Auto Show,
   or stops the current effect. The ESP32 renders the effect locally; the
   virtual display reports the authoritative effect name instead of simulating
   frames. A running timer continues underneath Show. Accepted normal
   state-changing commands and power-off end Show; Scoreboard color changes
   leave Show active. The display returns to its
   current normal state. Show brightness is capped by firmware without
   changing the saved brightness.
5. Set the **Brightness (%)** slider from 0% to 100%, then select **Apply
   brightness**. The device still uses values from 0 to 255: percentages
   are rounded to the nearest device value, so 70% sends 179. Reported values
   are rounded to the nearest whole percentage; connecting and refreshing do
   not change the device setting. The separate 110% colon/decimal color
   scaling is unchanged.
6. Enable **Developer mode** in the footer to access the **Diagnostics** tab.
   Enabling or disabling it only changes visibility; it does not stop a test.
   **Test LEDs** briefly displays `88:8.8` in dim red, illuminating all digit
   segments, the colon, and the decimal point. It ends automatically after
   30 seconds, can be ended with **Stop LED test**, and stops on BLE disconnect.
   The test requires the
   display to be on, brightness above zero, and the timer stopped; it does not
   persist changes to display settings. Other control commands end the test.
   Look for unlit pixels or incorrect positions; this is not an electrical
   safety check or an individual pixel walk.
   In the same Developer-mode Diagnostics tab, **Enable OTA mode** starts
   temporary Wi-Fi/OTA maintenance. The displayed OTA state and IP come only
   from firmware STATUS/EVENT snapshots. **Disable OTA mode** is available
   while CONNECTING or READY and stops Wi-Fi without changing the normal
   facilitator controls.
7. After connecting, the app checks firmware protocol capabilities and reads a
   complete state snapshot before enabling controls. State-change notifications
   update the interface; STATUS is used for reconnect, recovery, and a
   low-frequency integrity check. Timer animation is projected locally between
   device updates. UI commands and STATUS reads use one serialized worker.
   If an error is shown, read it before retrying. A timeout does not prove a
   command failed; the app reconciles state and never blindly replays a
   mutating command. Transaction IDs prevent late responses from completing a
   later request; the power control waits for the response and confirmed state
   before accepting another click. If the BLE link is lost, scan and reconnect
   to inspect the state.

Only one BLE client should control a display at a time. The app rejects a
second tab connecting to the same display within the same desktop process;
disconnect other BLE apps or separate desktop processes before connecting.
For physical use, follow the
[hardware checklist](../docs/hw_checklist.md) and use a suitable LED power
source, not USB power for the LED chain.

### Scoreboard

The normal **Scoreboard** tab controls generic Left and Right scores from 0 to
99. Use the prominent `+` and smaller `−` buttons, or enter two starting
values and choose **Set scoreboard**. Entered values are drafts until
submitted; the large preview and score labels use device-confirmed state.
**Show scoreboard** selects the mode; **Reset scores** sets both to zero
without changing colors. The boundary buttons are disabled at 0 and 99.

Left and Right have independent color pickers, initially blue (`#0000FF`) and
green (`#00FF00`), not fixed semantic labels. Apply each color separately.
The neutral colon and all digits use global display brightness; neither side
changes the normal display color. Single-digit values, including zero, use
the outer digit on each side and leave the inner digit dark. Power off blanks
the physical LEDs but preserves state; power on restores Scoreboard if it
remains the current mode. An active Show effect
or LED diagnostic has its existing precedence. A running timer continues and
takes the display on completion. Scoreboard settings survive BLE reconnect but
reset to defaults on firmware reboot; the last non-Scoreboard mode is restored
when normal settings persistence is enabled.

Controls wait for authoritative STATUS reconciliation before another
Scoreboard action. If a score step times out, the outcome is uncertain and the
app requests STATUS instead of replaying the step. The new desktop supports
older protocol-v2 firmware with Scoreboard controls disabled; older desktop
versions cannot parse the new snapshots, so update both sides together.

On Linux, scan results may include compatible devices cached by BlueZ as
**previously seen; availability unknown**. These entries are not proof that
the device is currently in range. Select the intended display and connect
to check availability; the app still uses Bleak for the connection.

If scanning misses the display, check that it is powered and not connected to
another client, bring the computer closer, and retry. Enclosures and nearby
conductors can impair the antenna; avoid changing live wiring. The
[Espressif antenna guidance](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32c3/pcb-layout-design.html#general-principles-of-pcb-layout-for-modules-positioning-a-module-on-a-base-board)
discusses clearance and enclosure effects. Also see
[Bleak troubleshooting](https://bleak.readthedocs.io/en/latest/troubleshooting.html)
for host Bluetooth and macOS permission issues. A successful connection does
not prove discovery will always be reliable.

## Security and verification

The local interface has no application login. Loopback binding does not protect
it from other users or processes on the same computer; use a trusted machine.
The firmware does not configure BLE authentication, so nearby BLE clients may
be able to control the display. Do not rely on it for sensitive or
safety-critical operation.

Run the mock tests from the repository root:

```sh
PYTHONPATH=desktop .venv/bin/python -m unittest discover -s desktop/tests -v
```

For this Scoreboard source change, the offline macOS desktop suite was run
using the existing `.venv_mac`; firmware host tests use fake hardware and are
not an ESP32 firmware build. Firmware compilation, exact size/OTA headroom,
OTA, upload, and physical display tests are deferred. Earlier hardware claims
below refer to prior firmware, not this Scoreboard change. See the
[firmware Scoreboard acceptance checklist](../ble/README.md#deferred-scoreboard-acceptance).

The event/revision protocol requires matching protocol-v2 desktop and BLE
firmware advertising `TXID`. The desktop reports incompatible older firmware rather than
silently switching back to polling. Linux automated tests and firmware builds
passed, and the protocol-v2 firmware was deployed over Wi-Fi OTA. The Linux
GUI synchronized with the updated board and exercised timer control and
completion. A later notification fix passed 60 brightness/STATUS checks and
a GUI brightness test with LEDs disconnected; see the
[handover](../docs/linux-handover.md) for results and remaining physical
acceptance.

The normal **Show** tab requires the firmware's additive `SHOW` capability.
On an older protocol-v2 device, the rest of the facilitator controls remain
available and the Show controls are disabled. The virtual display reports the
selected effect from STATUS/EVENT; it does not mirror animation frames.
Automated parser, state, and UI tests cover Show Mode, but physical effect
quality and BLE/RMT behavior have not yet been verified on a device.

The ESP32-C3 has been reached over Linux and macOS BLE and updated over Wi-Fi
OTA. macOS testing confirmed scanning, BLE connection, all facilitator app
functions, and a successful visual LED check. Linux GUI tests exercised power,
color, 70% brightness,
both counter directions, timer start/pause/resume/completion, clock sync, and
diagnostic commands against the board; device-reported state was restored
apart from brightness and clock. Physical LED output still requires user
observation; mock and host tests do not establish physical LED behavior. Saved
brightness after a subsequent reboot has not been verified. A portable Windows
package with its own Python runtime is a separate, deferred phase and is not
included.
Firmware updates, if separately approved, use Wi-Fi OTA only; this app does
not perform firmware updates.
