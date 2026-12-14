# Panda-BFF host

A Python 3.10+ service for running Panda - Bamboo Force Feeder on a Klipper Linux host. The dashboard shows Moonraker status and manages name-to-hardware-ID assignments for up to 20 feeders. Assignments are saved to JSON and loaded when the service starts.

## Run locally

From the panda-bff directory on Linux:

~~~sh
python3 -m venv .venv
.venv/bin/python -m pip install -e .
.venv/bin/python -m uvicorn panda_bff.app:app --host 127.0.0.1 --port 8080
~~~

On Windows PowerShell:

~~~powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -e .
.\.venv\Scripts\python.exe -m uvicorn panda_bff.app:app --host 127.0.0.1 --port 8080
~~~

Open <http://127.0.0.1:8080>. Keep a single Uvicorn worker so the host has one in-memory state and one Moonraker subscription. For direct LAN access, set PANDA_BFF_ALLOWED_HOSTS to the printer host’s LAN IP and pass the same IP to Uvicorn with --host. The dashboard allows clients on the LAN to edit feeder assignments without a sign-in.

| Environment variable | Purpose |
| --- | --- |
| PANDA_BFF_MOONRAKER_URL | Full WebSocket URL, for example ws://127.0.0.1:7125/websocket. Leave unset to run without Moonraker. |
| PANDA_BFF_MOONRAKER_API_KEY | Optional Moonraker API key for the WebSocket handshake. |
| PANDA_BFF_USB_ENABLED | Set to 1 to discover and claim assigned USB feeders. |
| PANDA_BFF_CONTROL_SOCKET | Optional Unix socket path for printer-local actions. Use a private directory owned by the service user. |
| PANDA_BFF_KLIPPER_SOCKET | Optional Klipper Unix socket for quiet feeder-status writes, for example `/home/sovol/printer_data/comms/klippy.sock`. Set it when both services run on the same SBC. |
| PANDA_BFF_ALLOWED_HOSTS | Comma-separated LAN IP addresses or hostnames accepted in HTTP requests. Localhost and 127.0.0.1 are allowed by default. |
| PANDA_BFF_CONFIG | Host assignment file path. Defaults to data/host.json relative to the working directory. The file is created on the first save. |

## Host and firmware

The Moonraker monitor uses one subscription per printer. Each USB port has an independent worker. It claims only hardware IDs in the assignment list and closes a session if its assignment changes. Select Scan USB to discover hardware IDs. Name a discovered feeder and turn on Enabled in its tab to open a session and edit its grip, travel, and sensor settings. Newly named feeders start disabled. Use **Save Settings** to save the feeder name on the host and changed device settings over USB. Disconnecting clears only that feeder’s telemetry. Each status or printer update also renews the firmware’s USB lease.

The host writes one complete `_PBF_STATUS.feeders` snapshot when it changes. Set `PANDA_BFF_KLIPPER_SOCKET` to submit that write directly to Klipper and keep it out of Moonraker's console history. When the socket is configured, a socket error is reported in the host log. The host keeps using the Moonraker subscription for printer state and uses Moonraker for its other printer commands.

**Feeder Movement** uses the displayed distance for a single load or unload. Use the hold buttons for continuous motion while pressed. **Calibration** provides the same Full Test, Buffer Travel Test, and Pressure Test as the Wi-Fi UI. Load filament to the printer extruder before running a test. Results are shown in the dashboard, and successful calibration values are saved by the feeder. USB manual controls and setup tests require supporting feeder firmware, an idle printer, and the matching feeder selected in Klipper.

Enable **Pause on Runout** on a feeder’s tab to call `PBF_PAUSE REASON=RUNOUT` when the active USB feeder’s Inlet goes from inserted to empty during a print. It is stored on the host by feeder MAC and defaults to off for new feeders. The **Pause on Jam** firmware setting enables `REASON=STUCK` and `REASON=ERROR` from the active feeder during printing. These alarms pause for manual inspection.

Use `PBF_PAUSE REASON=CHANGE FEEDER=secondary` to change filament during a print. For `CHANGE` and `RUNOUT`, omitting `FEEDER` uses the outgoing feeder’s **Handoff Feeder** setting. If the target is missing or unavailable, the print remains paused. Stage filament at the incoming feeder’s gear before starting.

The handoff manager calls `PBF_UNLOAD REASON=CHANGE HANDOFF=1` or `PBF_UNLOAD REASON=RUNOUT HANDOFF=1`. `CHANGE` uses the normal unload sequence for reusable filament. `RUNOUT` uses `_PBF_ACTION ACTION=unload_runout`, which overrides the Hub stop and halts immediately when IN2 clears. After unload completion, the manager selects the target, waits for the selection acknowledgment, and calls `PBF_LOAD HANDOFF=1`. Check the load before manually resuming the print.

The macro configuration reserves the shared filament path for a load, unload, handoff, move, follow, or preload. Run `_PBF_PATH` to see the current owner. `PBF_STOP` cancels the operation and holds the path until the host reports the feeder stopped. End standalone `PBF_FOLLOW` with `PBF_STOP`. Dashboard controls, direct USB requests, and the feeder's physical buttons use their existing rules.

If you use custom load and unload macros, keep your existing motion sequences. Accept `REASON` in `PBF_UNLOAD` (default `CHANGE`) and use the manager's `OP` for a handoff. A standalone load or unload starts its own operation with `_PBF_PATH_BEGIN` and the next operation ID. Forward `OP` to any feeder motion or state commands the macro calls. Report completion with `PBF_OPERATION_COMPLETE ACTION=unload OP={op}` or `PBF_OPERATION_COMPLETE ACTION=load OP={op}` after the full sequence, including delayed extrusion. Send `SUCCESS=0` for an abort. The bundled macros use `_PBF_WATCH_MOTION` for internal feeder moves. A custom unload can arm that watcher before issuing its unload command. A custom load with an extruder continuation should signal completion after that continuation finishes.

**Pause on Jam** and **Notify on Jam** are independent feeder settings on firmware that supports both. They apply to jam and no-feed alarms.

## Swapping feeder names

1. With the printer idle and both feeders stopped, run `PBF_SELECT NAME=none` in the Klipper console. Wait until both feeders show **Inactive** in the Panda-BFF dashboard.
2. Identify each feeder by its MAC address. Change the old `primary` to an unused temporary name such as `swap_temp`, then click **Save Settings**.
3. Rename the old `secondary` to `primary` and click **Save Settings**.
4. Rename `swap_temp` to `secondary` and click **Save Settings**.
5. Run `PBF_SELECT NAME=primary`. Verify that the intended MAC address now appears under **Primary** and shows **Active**.

Save each rename before starting the next one because feeder names must be unique. Handoff targets and explicit USB Hub Source assignments follow the feeder MAC addresses.

## Reordering feeder tabs

Renaming a feeder changes its tab label and leaves the tab in place. To change the order, drag an assigned feeder tab onto another assigned tab. With a tab focused, press **Shift+Left Arrow** or **Shift+Right Arrow** to move it one position. The host saves the order by MAC address and uses it on every browser. Tab order does not affect Klipper's selected feeder or handoff settings. Unassigned devices appear after the saved tabs.

## Runout and pause recovery

### Runout and simulation

- When IN1 clears in `READY` or `FEEDING`, enter `RUNOUT` and report it once. Keep the IN2 transition separate so the firmware can still measure when the filament tail leaves the drive gear. With **Pause on Runout** disabled, the runout event only sends a notification. With it enabled, the host requests the real Klipper pause and handoff.
- Add a **Simulate Runout** button for the selected, connected feeder during a print when no handoff is in progress. The confirmation names the source and standby, explains that the test pauses the print and moves filament, and reminds the operator to enable **Pause on Runout** for live runouts. The test works independently of that setting and uses live sensor readings.
- Offer **Stop at Hub** and **Full Unload** in the confirmation. Default to **Stop at Hub** when the hub is available. A setup without a hub uses **Full Unload**. A stale reading from an expected hub must be refreshed before clearing the shared path. Stop at Hub leaves an intact spool usable for testing. Full Unload requires IN2 to clear, which may fail with an intact strand.
- The host immediately asks the source feeder to hold automatic refill while it requests the Klipper pause. Wait for the hold acknowledgment before starting the handoff. Explicit `FOLLOW`, `FREE`, `READY`, `STAGED`, `LOAD`, and `UNLOAD` continue to work through the shared-path guard. The manager allows automatic refill for the incoming feeder when its load sequence needs it.

### Unload verification and hard faults

- Hub Main is the shared junction. Main off proves that junction is clear. Ext monitors an individual inlet and does not gate Panda-BFF handoff. Full Unload also requires the outgoing feeder's IN2 to clear.
- Retry an unload once only if it reaches the configured travel limit without tripping the expected stop sensor. A jam or other fault ends the attempt. An explicit continuation from Hub Main to IN2 has its own retry allowance and retracts at the feeder without repeating tip shaping or extruder assistance.
- If the selected feeder's IN2 is off while Hub Main is on, stop the feeder and keep it selected. Block the standby from loading, leave the print paused, and turn off the nozzle immediately. Apply the same nozzle shutoff to other hard faults that require operator intervention. Use `PBF_NOTIFY` with type `ERROR`, short text `HUB FAULT`, and detail such as “IN2 is clear but Hub Main still detects filament. Filament may be broken.” The notification macro can use `M117` for short text and `RESPOND` for details.
- If a feeder stops responding, the host can request a reboot when appropriate and safe. A confirmed reboot or a confirmed manual change to `READY` or `STANDBY` clears the feeder fault. Only the operator initiates resume.

### Heater targets during pause and resume

Install `pbf-pause-recovery.cfg` beside `bamboo_feeder.cfg`. Integrate the following calls into your printer's existing pause macros. Put `PBF_CAPTURE_PAUSE_HEATERS` before `PAUSE_BASE`, call `PBF_RESTORE_PAUSE_HEATERS` before any resume movement, and call `PBF_CLEAR_PAUSE_HEATERS` after `RESUME_BASE` or during `CANCEL_PRINT`. If the existing resume evaluates temperatures in Jinja, move that portion into a child macro invoked after the restore so it uses fresh readings.

Set `variable_nozzle_timeout_min` in `_PBF_PAUSE_HEATERS` to change the 15-minute default. Set it to 0 to disable the pause timeout. The chamber heater names `heater_generic chamber` and `heater_generic chamber_heater` are detected automatically. Set `variable_chamber` to the full Klipper heater name for other configurations.

- On the first `PAUSE`, save the target of the active nozzle, the bed, and any controllable chamber heater. Further pause requests keep the original targets.
- A configurable one-shot `delayed_gcode` checks that the print is still paused after the selected delay, then turns off only the nozzle. Defer shutoff during an active handoff. `RESUME` and `CANCEL_PRINT` cancel the timer. A manual reheat after the timer fires stays in effect.
- When the operator requests `RESUME`, check that the handoff has finished and any hard fault is cleared. Restore all saved heater targets together, including the bed and chamber if either changed. Wait for every nonzero target and let Klipper handle heater failures. Recheck handoff and fault status before calling `RESUME_BASE`. Clear the saved targets after a successful resume or cancellation.

## Feeder state and preload macros

Install the updated [USB macro file](bamboo_feeder.cfg) and use feeder firmware with state control support. In the Klipper console, select the feeder with `PBF_SELECT NAME=primary` and check its current state with `_PBF_STATUS NAME=primary`. Choose the command that matches the current state.

| Command | Allowed starting state | Result |
| --- | --- | --- |
| `PBF_STAGED` | READY, FREE, FOLLOW, or STAGED | Pause automatic buffer refills. From FREE, re-engage the feeder gear. From FOLLOW, stop tracking the printer extruder. |
| `PBF_READY` | READY, or STAGED, FREE, or FOLLOW after leaving READY with filament still in place | Resume normal buffer control. The firmware checks for filament at the feeder gear, rejects a net retraction beyond 0.5 mm from the recorded feeder or extruder position when returning to READY, and checks the printer filament sensor if one is configured. An already READY feeder can accept the command to disarm FOLLOW. |
| `PBF_PRELOAD` | PUSH IN with filament at the inlet or gear | Retry grabbing filament. After the gear sensor detects filament, advance the configured preload distance and finish in STAGED. |
| `PBF_CLEAR_ALARM` | ERROR or STUCK! with the printer idle or paused | Clear the alarm and settle from the feeder sensors. With filament at the gear, recovery ends in STAGED. The recovery command starts no motion. |

Stage, Ready, and Preload require an idle printer with the extruder stopped. The firmware checks the current state before acting and rejects these changes from NO POWER, EMPTY, LOADING, FEEDING, and UNLOADING. Leaving FREE or FOLLOW also requires fresh extruder-motion data. Use the normal load procedure to return to READY after a preload or alarm recovery.

For example, use `PBF_STAGED` to leave FREE after the extruder has stopped. If the filament path is still loaded, use `PBF_READY` when you want automatic refills again. Use `PBF_PRELOAD` after pushing filament farther into the inlet when the screen says **PUSH IN**. `PBF_SET_STATE STATE=STAGED` and `PBF_SET_STATE STATE=READY` are aliases for the named macros.

The USB dashboard shows the corresponding control in **Feeder Movement → Print and Standby**. It changes between **Stage Feeder**, **Resume Buffer**, **Retry Preload**, and **Recover Feeder** as the feeder state changes.

## Manual buffer calibration

Copy `pbf-manual-calibration.py` to `~/panda-bff` on the printer SBC. This tool reads the installed USB telemetry and runs one requested step at a time. Select the named feeder in Klipper, engage filament at both ends, and double-tap UP on the feeder to enter **STAGED** so the automatic refill stays off. Verify STAGED in the dashboard before moving. Use the actual dashboard address in the command.

~~~sh
cd ~/panda-bff
calibrate() { .venv/bin/python pbf-manual-calibration.py --host http://192.168.1.92:8080 primary "$@"; }
calibrate sample
calibrate buffer 1
calibrate buffer -1
calibrate extruder 1
~~~

- **Buffer Motion Calibration** uses `buffer` with the filament anchored at the printer end. Repeat small pushes to reach the desired 10 mm and 15 mm totals, then return to home between sweeps. Attempt a longer sweep only within the known travel of the carriage. Stop near the outer end when motion stops producing edges. Approach home with small retract steps and stop when the tool reports home.
- **Filament Delivery Test** uses `extruder` to draw filament slowly while the feeder holds still. Park the carriage away from home, confirm the feeder is gripping the filament, and preheat the nozzle for the installed material. Repeat small pulls across the interior, then compare against feeder-only refill measurements over the same part of the travel. End the comparison before reaching home.

Steps are limited to 0.50–2.00 mm. A forward buffer step can be up to 5.00 mm while the carriage is home. The result reports both motor positions, the raw change in combined rising and falling edges, and the home state before and after the step. Use repeated interior measurements to estimate millimeters per edge. The test does not rewrite the feeder's settings.

**Feeder Movement → Print and Standby** provides Release / Engage Gear. **Display and Sound** includes Stop / Clear Alarm and a buzzer test. **Alarms and Notifications** includes a test notice for Mobileraker Companion. **Diagnostics** displays firmware, network status, counters, and the feeder log. Clear Statistics resets the feeder's stored counters after confirmation.

In **Printer Connection → Remote Hub**, set **USB Hub Source** to a named feeder to share its physical hub. Auto uses the configured **Remote Hub IP Address**, or shares a hub when the address is blank and exactly one other USB feeder has a physical hub. Stale readings expire and a local physical hub always takes priority. Feeder-side Moonraker timing and direct Wi-Fi macro identity apply to the Wi-Fi connection. USB uses the host's single Moonraker subscription and the assigned feeder name.

## Test a local action

Run the command on the printer after setting the matching selected feeder in Klipper. Use the configured USB socket path and the hardware ID displayed in the dashboard.

~~~sh
cd ~/panda-bff
.venv/bin/python -m panda_bff.control primary 3cdc75fba5a0 move --mm 5
~~~

The local client reports command acceptance. Check the dashboard for completion. The firmware protocol is documented in [USB protocol v1](../docs/en/bff-usb-protocol.md). For the USB macros, place bamboo_feeder.cfg in ~/printer_data/config and include it from printer.cfg. Place pbf-usb-action.sh in ~/panda-bff and make it executable. Select by assigned name, for example PBF_SELECT NAME=primary or NAME=secondary. The macros call the private socket with the expected selection. The host publishes live feeder state under _PBF_STATUS.feeders. Run _PBF_STATUS NAME=primary to read it in the Klipper console. The host relays filament alarms and Mobileraker notices from the selected USB feeder. When available, legacy PBF:FREE and PBF:FOLLOW display markers take precedence over PBF.mode, as in Wi-Fi mode.
