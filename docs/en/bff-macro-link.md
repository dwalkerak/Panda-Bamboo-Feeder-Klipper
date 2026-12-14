# Klipper Macro Link

Install one pair of macros on the printer. Declare `<name>_sensors` and `<name>_info` for each feeder. The example below uses `primary` and `secondary`. Feeder names start with a letter and can contain up to 24 letters, digits, and underscores. The feeder saves names in lowercase.

```ini
[gcode_macro _PBF_STATUS]
description: Shared feeder telemetry and selection
variable_selected: None
variable_hub_sensors: {'ext': None, 'hub': None, 'source': None, 'sample': None}
variable_primary_info: {'address': None, 'state': None, 'active': None}
variable_primary_sensors: {'inlet': None, 'gear': None, 'hub': None, 'ext': None, 'buffer': None, 'motor': None}
variable_secondary_info: {'address': None, 'state': None, 'active': None}
variable_secondary_sensors: {'inlet': None, 'gear': None, 'hub': None, 'ext': None, 'buffer': None, 'motor': None}
gcode:
    {% set key = params.VARIABLE|default('selected')|lower %}
    {% set status = printer["gcode_macro _PBF_STATUS"] %}
    {% if key not in status %}
        {action_raise_error("Unknown _PBF_STATUS variable: " ~ key)}
    {% elif params.SYNC_HUB|default(0)|int %}
        {% if key.endswith('_sensors') and key != 'hub_sensors' %}
            {% set value = status[key] %}
            {% set source = key[:-8] %}
            {% if value is mapping and value.get('ext') is boolean and value.get('hub') is boolean and value.get('hub_sample') is integer %}
                {% set shared = {'ext': value.ext, 'hub': value.hub, 'source': source, 'sample': value.hub_sample} %}
                {% if shared != status.hub_sensors %}
                    SET_GCODE_VARIABLE MACRO=_PBF_STATUS VARIABLE=hub_sensors VALUE="{shared}"
                {% endif %}
            {% elif status.hub_sensors.source == source %}
                {% set empty = {'ext': None, 'hub': None, 'source': None, 'sample': None} %}
                SET_GCODE_VARIABLE MACRO=_PBF_STATUS VARIABLE=hub_sensors VALUE="{empty}"
            {% endif %}
        {% endif %}
    {% else %}
        {action_respond_info(key ~ ": " ~ (status[key]|string))}
    {% endif %}

[gcode_macro PBF_SET]
description: Receive feeder telemetry and motion acknowledgments
gcode:
    {% set name = params.NAME|default('')|lower %}
    {% set field = params.VARIABLE|default('')|lower %}
    {% set status = printer["gcode_macro _PBF_STATUS"] %}
    {% set key = name ~ '_' ~ field %}
    {% if field not in ('sensors', 'info') or key not in status or params.VALUE is not defined %}
        {action_raise_error("PBF_SET requires a configured NAME, VARIABLE=sensors or info, and VALUE")}
    {% else %}
        SET_GCODE_VARIABLE MACRO=_PBF_STATUS VARIABLE={key} VALUE="{params.VALUE}"
        {% if field == 'sensors' %}
            _PBF_STATUS VARIABLE={key} SYNC_HUB=1
        {% endif %}
    {% endif %}
```

Restart Klipper. On each feeder, enable its Moonraker printer connection. Then open **Settings → BFF: Bamboo Force Feeder**, enable **Klipper Macro Link**, set **Feeder Name** to its declared name, and save. For a single feeder using the default name `pbf`, declare `variable_pbf_sensors` and `variable_pbf_info`.

With Macro Link enabled, each feeder reports telemetry. Selection enables printer-driven feeding, web motion commands, and ordinary printer commands. Insertion preload and the physical UP and BACK buttons also work while unselected. The existing print lock still applies. When Macro Link is off, the feeder uses its original behavior. Enable Macro Link on every feeder that participates in shared selection.

## Selecting and switching feeders

Klipper owns `selected`. A feeder acknowledges selection by reporting `<name>_info.active = True` before it can start moving. On deselection it reports `False` after its motor has halted and it has suspended feeder motion. `None` means the feeder has yet to acknowledge since Klipper started.

To select the first feeder, run:

```gcode
SET_GCODE_VARIABLE MACRO=_PBF_STATUS VARIABLE=selected VALUE="'primary'"
```

For a handoff, clear selection, wait until the outgoing feeder's `primary_info.active` is `False`, then select the incoming feeder:

```gcode
SET_GCODE_VARIABLE MACRO=_PBF_STATUS VARIABLE=selected VALUE=None
```

```gcode
SET_GCODE_VARIABLE MACRO=_PBF_STATUS VARIABLE=selected VALUE="'secondary'"
```

Check the acknowledgment in a later macro invocation or keep checking it from `delayed_gcode`. Klipper evaluates an entire macro template before it runs any of the generated commands. Wait for printer-connected calibration tests and their queued commands to complete before switching. A feeder that loses communication stops moving when its selection data expires. If it cannot acknowledge a handoff, verify it is stopped before selecting another feeder.

## Reading telemetry

`<name>_info.address` is the feeder's current Wi-Fi IPv4 address. `<name>_info.state` is the same action state reported by the feeder's `/api/status` endpoint, such as `LOADING`, `UNLOADING`, `FREE`, `FOLLOW`, or `READY`. Both fields start as `None`. Feeders update them even when unselected, so a Klipper macro can look up the HTTP destination by feeder name without hard-coding an address. For load or unload macros, check `status.selected == name` and `status[name ~ '_info'].active is sameas true` before sending the request.

```jinja
{% set info = printer["gcode_macro _PBF_STATUS"].primary_info %}
{% if info.address is not none %}
    {action_respond_info("primary: " ~ info.address ~ " (" ~ info.state ~ ")")}
{% endif %}
```

```jinja
{% set feeder = printer["gcode_macro _PBF_STATUS"].secondary_sensors %}
{% if feeder.hub is none %}
    {action_respond_info("Hub state unavailable")}
{% elif feeder.hub %}
    {action_respond_info("Hub Main has filament")}
{% else %}
    {action_respond_info("Hub Main is clear")}
{% endif %}
```

| Field | Meaning when `True` |
| --- | --- |
| `inlet` | IN1 detects filament at the inlet. |
| `gear` | IN2 detects filament at the drive gear. |
| `hub` | The optional hub's main sensor detects filament. |
| `ext` | The optional hub's external sensor detects filament. |
| `buffer` | The buffer is full, using the feeder's configured buffer polarity. |
| `motor` | The motor driver is responding, matching the feeder's Motor 24V indicator. |

All six fields start as `None`. Both hub fields are `None` in Jinja (JSON `null` via Moonraker) when the feeder cannot detect the hub. Klipper retains the last report if a feeder disconnects. Reports represent the latest sample and may miss transitions between polls.

### Sharing a physical hub with another feeder

For direct sharing, enter the physical hub feeder's IPv4 address under **Settings → BFF: Bamboo Force Feeder → Remote hub feeder address** on the receiving feeder. For example, enter `192.168.1.96` on `192.168.1.97` if `.96` has the physical hub. Both feeders need firmware that identifies the hub source in `/api/status`.

The receiving feeder requests the source feeder's `/api/status` on its own task, with a 200 ms delay between requests. It accepts readings from a physical hub and refreshes the two-second timer on every valid response. A direct peer address takes precedence over the Klipper hub relay. Direct polling works without a Moonraker connection.

With the address blank, the feeder can receive shared readings through Macro Link. Install the macros above on Klipper. The physical feeder adds a changing `hub_sample` to its report about once a second, including while unselected. The macros copy the sample into `hub_sensors` together with the two sensor states and the name of the reporting feeder.

A feeder requests shared readings only while its physical hub is disconnected. Connecting a physical hub clears cached remote readings. For the Klipper relay, a sample change refreshes the two-second timer. When the timer expires, the Hub and Ext indicators disappear and the feeder's `/api/status` reports `hub: null`. The API's `hub_source` is `local`, `remote`, or `none`. `hub_connected` describes the physical connection on that feeder.

The Hub feed-distance reset and unload-stop settings work with fresh remote Hub Main readings. A physical hub takes priority when a move starts. A disconnect, expired reading, or switch between local and remote cancels any pending Hub Main trigger for that move. An extra retraction already started after a confirmed Hub Main edge finishes within its configured distance and remains subject to the armed IN2 stop.

## Sending commands from Klipper

With the [G-Code Shell Command extension](https://github.com/dw-0/kiauh/blob/master/docs/gcode_shell_command.md) installed, Klipper can send commands to the feeder's HTTP API. Install [pbf-action.sh](pbf-action.sh) on the Klipper host and set its absolute path in the config below.

Replace the old `_PBF_MOVE` helper with `_PBF_ACTION`, and update the load and unload wrappers at the same time.

```ini
[gcode_shell_command pbf_action]
command: /bin/sh /home/pi/printer_data/config/pbf-action.sh
timeout: 5
verbose: True

[gcode_macro PBF_LOAD]
description: Load filament from the selected feeder
gcode:
    _PBF_ACTION ACTION=load

[gcode_macro PBF_UNLOAD]
description: Unload filament from the selected feeder
gcode:
    _PBF_ACTION ACTION=unload

[gcode_macro PBF_MOVE]
description: Move filament a signed distance in millimeters on the selected feeder
gcode:
    {% set mm = params.MM|default('')|float(none) %}
    _PBF_ACTION ACTION=move MM={mm}

[gcode_macro _PBF_ACTION]
gcode:
    {% set status = printer["gcode_macro _PBF_STATUS"] %}
    {% set name = status.selected|default('', true) %}
    {% set action = params.ACTION|default('')|lower %}
    {% set info = status[name ~ '_info']|default({}) %}
    {% set address = info.address|default('') %}
    {% set mm = params.MM|default('')|float(none) %}

    {% if not name %}
        {action_raise_error("No feeder selected")}
    {% elif action not in ('load', 'unload', 'move', 'free', 'follow', 'stop', 'stage', 'ready', 'recover', 'preload') %}
        {action_raise_error("Unknown feeder action: " ~ action)}
    {% elif info.active is not sameas true %}
        {action_raise_error("Feeder " ~ name ~ " is not selected and active")}
    {% elif not address %}
        {action_raise_error("No address reported by feeder " ~ name)}
    {% elif action == 'move' %}
        {% if mm is none or mm == 0 or not (-10000 <= mm <= 10000) %}
            {action_raise_error("PBF_MOVE requires nonzero MM between -10000 and 10000")}
        {% else %}
            RUN_SHELL_COMMAND CMD=pbf_action PARAMS="{address} {action} {mm}"
        {% endif %}
    {% else %}
        RUN_SHELL_COMMAND CMD=pbf_action PARAMS="{address} {action}"
    {% endif %}
```

Use `PBF_MOVE MM=25` to feed 25 mm or `PBF_MOVE MM=-10` to retract 10 mm. Both call `ACTION=move` to request a fixed-distance move. `PBF_LOAD`, `PBF_UNLOAD`, and `PBF_MOVE` all use the selected feeder once it reports `active: True`. Remove `NAME` from older calls to these action macros. The feeder returns HTTP 200 with `accepted` and `reason` for load, unload, move, gear release, and follow. The script prints the reason for either acceptance or refusal. If the HTTP request fails or the response is invalid, the script prints `Unable to communicate with the Feeder.`. A refusal or communication failure exits with status 1. Update the script and feeder firmware together. An accepted full load or unload continues under feeder control if Moonraker goes offline or the feeder is deselected. The load uses its configured distance if printer sensor data becomes unavailable.

### Following the printer extruder

Run `_PBF_ACTION ACTION=follow` to arm bidirectional tracking on the selected feeder for up to 60 seconds. Start with filament at IN2 and the printer idle or paused. The feeder grips the gear if it was in FREE, then waits for fresh Moonraker extruder motion. Its motor runs only while the extruder is moving, and buffer top-ups are suspended while the command is armed.

Run `_PBF_ACTION ACTION=stop` or use the feeder's Stop control to halt the current feeder action. Stop also disarms Follow. If it clears an alarm while there is filament at IN2, the feeder returns to STAGED so you can choose to load or retract. Follow also ends on stale printer motion data, deselection, loss of filament at IN2, or when the print resumes.

Use `_PBF_ACTION ACTION=stage` to pause automatic buffer refills. `_PBF_ACTION ACTION=ready` resumes the buffer when the feeder can verify that filament is still in place after leaving READY. Both actions can leave FREE or FOLLOW when the printer is idle and its extruder is stopped. `_PBF_ACTION ACTION=preload` retries gripping filament from PUSH IN and preloads once the gear sensor sees it. `_PBF_ACTION ACTION=recover` clears ERROR or STUCK while the printer is idle or paused. Recovery settles from the feeder sensors and leaves a feeder with filament at IN2 in STAGED.
