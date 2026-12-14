# Panda-BFF feeder USB protocol v1

Use the feeder's existing CH340 USB-C serial port at 115200 baud, 8N1. The motor needs its normal 24 V supply. USB alone is sufficient to test the handshake.

With `disable_wifi_on_usb` enabled, the feeder gives the USB host five seconds at boot to open a session before starting Wi-Fi or the hotspot. A session opened in this window keeps the radio off. Without a session, Wi-Fi starts normally at the end of the window.

Send an initial LF when opening the port to clear any partial line. Send one line per request, with a literal `@PBF ` prefix, one JSON object, and LF. The firmware accepts CRLF and caps a request at 2048 bytes before LF. Response lines use the same prefix. Ignore other lines, which contain boot and diagnostic output. Wait for a response before sending another request on the same port. Run each feeder connection independently. The existing text console accepts commands while no USB session is open.

## Open a session

1. Send `@PBF {"id":1,"op":"hello"}`. The response identifies the firmware, protocol version, and the permanent lowercase `hardware_id` from the ESP32 eFuse MAC. Its `challenge` expires after five seconds.
2. Compare `hardware_id` with the feeder assigned to this logical name on the host. Send `open` with that exact `hardware_id`, `protocol:1`, and the numeric `challenge`. On success the feeder returns a numeric `session`. It refuses takeover while the motor is moving.
3. Include the `session` in every subsequent operation. Every well-formed request carrying the current session token renews the idle timer. If there is no other traffic, send `heartbeat` every five seconds. After 30 seconds without a request carrying the current token or on an explicit `close`, the feeder restores the saved Wi-Fi configuration. The hello response reports these intervals in `heartbeat_interval_ms` and `heartbeat_timeout_ms`. Reopening requires a fresh challenge. USB ownership is never saved to flash. The radio is suspended during the session when `disable_wifi_on_usb` is true, its default. USB remains the printer control transport when the radio is left on.

Requests carry a numeric `id` echoed in responses. `ok:false` means the operation was rejected at the protocol or settings layer, with an `error` field.

## Session operations

| Operation | Request fields and result |
| --- | --- |
| `status` | Returns `status` with the feeder state, physical sensor readings, effective hub values, motion, and driver status. Use `hub_connected` to identify the physical hub source. |
| `log` | Available when hello reports `diagnostics_supported:true`. Takes an unsigned `since` cursor and returns up to ten `lines` with the `next` cursor. Start at zero after connecting. |
| `get_settings` | Returns `settings`, with secret values omitted. |
| `set_settings` | Accepts a `settings` object with the existing firmware field names. The firmware validates the entire batch, saves it, and returns the resulting settings. When the returned settings include `network_settings:true`, the firmware accepts Wi-Fi credentials and the Moonraker API key over the verified USB session. It reports whether either secret is set and omits the secret values. A missing key leaves that setting unchanged. Router credentials apply on the next Wi-Fi start. Firmware with `hotspot_password_set` also supports separate hotspot credentials and the two Wi-Fi policies. The hotspot name and password apply on the next hotspot start. Empty hotspot fields restore the factory values. |
| `printer` | Accepts the host's Klipper snapshot and optional shared hub reading, described below. |
| `action` | Takes `action` equal to `load`, `unload`, `move`, `free`, `grip`, `follow`, or `stop`. Use signed numeric `mm` for `move`. Returns `accepted` and `reason`. Acceptance is separate from completion. Query `status` for progress. Keep one sender and do not automatically retry a motion request whose response was lost. |
| `gcode_next` | Returns `event:null` or `event:{id,script}` with the next feeder-originated printer command. Forward it once to the assigned printer. Track the event ID so later polls before acknowledgment do not execute it again. |
| `gcode_ack` | Takes `event_id` after the printer command finishes or fails. Removes that event from the feeder's queue. |
| `restart` | Available when hello reports `restart_supported:true`. Restarts an idle feeder with a ready, idle printer after replying with `restarting:true`. The host opens a new session after reboot. |
| `heartbeat`, `close` | Renew or release the USB session. |

When the hello response includes `manual_controls:true`, the action operation also supports `feed_dist`, `unload_dist`, `hold_feed`, `hold_retract`, `hold_stop`, `fulltest`, `btest`, `ptest` and `test_stop`. Send a positive distance between 1 and 10000 mm with the distance actions. While a hold button is pressed, resend its direction about every 250 ms. Send `hold_stop` on release. The firmware also stops a hold after 600 ms without a refresh. Use `status.test` and `status.result` for progress and results.

When hello reports `diagnostics_supported:true`, the action operation also supports `beep`, `notify_test`, and `stats_clear`. The status adds Wi-Fi mode, address, RSSI, uptime, and firmware version. `status.stats` contains the same feeder counters as the Wi-Fi dashboard.

When hello reports `state_controls_supported:true`, the action operation supports `stage`, `ready`, and `recover`. Stage pauses refills, including when leaving FREE or FOLLOW. Ready resumes a previously loaded path when filament still appears to be in place. Both require the selected feeder and an idle printer with its extruder stopped. Recover clears ERROR or STUCK while the printer is idle or paused. Check `status.can_resume_buffer` for resume eligibility. When hello reports `preload_retry_supported:true`, `preload` retries the normal gear grab from PUSH IN. `status.comb_edges` is the raw count, and refill summaries in the feeder log include the sum of raw comb edges over the reported burst.

When hello reports `runout_control_supported:true`, it also supplies a `boot_id` that stays stable across USB reconnects and changes on a feeder reboot. The selected feeder accepts `unload_hub`, `unload_runout`, and manual `standby`. A supported firmware returns `refill_held:true` after the host includes `printer.refill_held:true` and any automatic refill has stopped. Explicit motion and state actions still follow the normal selection checks. A paused fault-recovery restart uses `fault_recovery:true` only after the host verifies that the affected feeder is stopped.

`status.runout_event` increments when the filament clears IN1 in READY or FEEDING. `status.manual_buffer_reset` increments on an explicit READY or STANDBY command. `status.unload_sequence` increments for each new unload. Its matching `unload_result` distinguishes a sensor stop (`hub` or `in2`), a configured travel limit (`distance_limit`), a stop (`stopped`), a lost hub reading (`hub_lost`), and a fault (`fault`). A travel-limit retry requires a confirmed result for the current sequence and live sensors. A lost reply alone never authorizes retrying motion.

The `printer` operation takes a `printer` object containing booleans `selected` and `klippy_ready`, and `print_state` equal to `unknown`, `standby`, `printing`, `paused`, `complete`, `cancelled`, or `error`. Optional fields are numeric `extruder_velocity`, `extruder_pos`, `filament_used`, `nozzle_temp`, `nozzle_target`, boolean `can_extrude`, boolean or null `ext_sensor`, and numeric `pbf_mode` (0–2). Mirror the firmware's existing Moonraker units (millimeters, mm/s, and °C).

Send fresh printer data frequently enough for the chosen operation. Automatic motion and USB motion starts require a selected feeder, a ready Klipper, and a known print state from data less than three seconds old. Follow requires printer motion data no more than 700 ms old. If the host loses Moonraker, send a snapshot with `klippy_ready:false` and stop forwarding queued events.

For virtual hub readings, optionally include a top-level `hub:{main,ext}` in the same request. Send only recent physical samples from a different feeder. An omitted or null hub clears the virtual reading. The feeder expires virtual readings after two seconds and always prefers its local hub. Set `remote_hub_enabled` to false to stop receiving shared or direct remote readings. The saved Wi-Fi peer address is retained and the local hub remains available.

A USB disconnect stops host-dependent motor activity. Bounded full loads and unloads already accepted by the feeder can finish locally, as they do when Moonraker drops. Once the session ends, the previous Wi-Fi link can reconnect and resume control using fresh printer data.
