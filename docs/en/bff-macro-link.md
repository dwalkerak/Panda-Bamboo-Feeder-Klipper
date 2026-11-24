# Klipper Macro Link

Install one pair of macros on the printer. Declare `<name>_sensors` and `<name>_info` for each feeder. The example below uses `primary` and `secondary`. Feeder names start with a letter and can contain up to 24 letters, digits, and underscores. The feeder saves names in lowercase.

```ini
[gcode_macro _PBF_STATUS]
description: Shared feeder telemetry and selection
variable_selected: None
variable_primary_sensors: {'inlet': None, 'gear': None, 'hub': None, 'ext': None, 'buffer': None, 'motor': None}
variable_primary_info: {'address': None, 'state': None, 'active': None}
variable_secondary_sensors: {'inlet': None, 'gear': None, 'hub': None, 'ext': None, 'buffer': None, 'motor': None}
variable_secondary_info: {'address': None, 'state': None, 'active': None}
gcode:
    {action_respond_info("Selected feeder: " ~ selected)}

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
    {% endif %}
```

Restart Klipper. On each feeder, enable its Moonraker printer connection. Then open **Settings → BFF: Bamboo Force Feeder**, enable **Klipper Macro Link**, set **Feeder Name** to its declared name, and save. For a single feeder using the default name `pbf`, declare `variable_pbf_sensors` and `variable_pbf_info`.

With Macro Link enabled, each feeder reports telemetry. Only the selected feeder can send ordinary printer commands or move filament, including through local motion controls. When Macro Link is off, the feeder uses its original behavior. Enable Macro Link on every feeder that participates in shared selection.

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
