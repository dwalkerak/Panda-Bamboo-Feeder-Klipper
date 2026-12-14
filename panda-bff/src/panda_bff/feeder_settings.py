"""Settings from the feeder firmware that are editable on the host."""

import re
from ipaddress import IPv4Address

GRIP_LEVELS = [(level, f"L{level} ({250 + (level - 1) * 50} mA)") for level in range(1, 11)]

SETTING_GROUPS = [
    {
        "name": "Manual Feed",
        "fields": [
            ("load_mm", "Load Distance (mm)", 1, 10000,
             "Sets the forward distance for the Load button and the configured distance for a full load. "
             "If an enabled extruder sensor detects filament during the move, the feeder finishes with "
             "the configured extra feed from that point."),
            ("unload_mm", "Unload Distance (mm)", 1, 10000,
             "Sets the distance for the Unload button. A full unload may use a longer learned limit when "
             "distances are unlocked. An enabled Hub or IN2 stop can end retraction early."),
        ],
    },
    {
        "name": "Setup Tests",
        "fields": [
            ("ptest_temp", "Pressure Test Temperature (°C)", 150, 300,
             "The nozzle temperature used for the extrusion portion of the Pressure Test and Full Test. "
             "The test waits for the printer to reach temperature before it asks the extruder to pull "
             "filament."),
        ],
    },
    {
        "name": "Grip and Motor",
        "fields": [
            ("standby", "Standby when Printer Idle", None, None,
             "Releases the drive gear after the configured standby delay while the printer is idle and "
             "the nozzle is cold. A request to heat the printer wakes the feeder."),
            ("idle_release", "Release Motor when Idle", None, None,
             "Releases the drive gear every time the feeder stops moving. Filament can then pull through "
             "the gear freely, which prevents the buffer from working normally."),
            ("invert_dir", "Reverse Motor Direction", None, None,
             "Swaps which physical motor direction is used for feeding and retracting. Use this when "
             "motor wiring or a replacement motor makes the feeder move in the opposite direction."),
            ("standby_min", "Idle Time (minutes)", 1, 120,
             "How long the printer must stay idle and cold before the feeder enters standby and releases "
             "the gear. Applies when Standby when Printer Idle is enabled."),
            ("hold_ma", "Holding Current (mA)", 50, 700,
             "The current the motor uses to hold filament while the gear is stationary. It is capped at "
             "the active running current. The Pressure Test can measure and save an appropriate value."),
            ("steps_mm", "Steps per mm", 50, 1000,
             "The number of motor steps required to advance one millimeter of filament. This calibration "
             "converts all requested distances into motor movement.",
             {"step": 0.01}),
            ("move_level", "Load and Unload Grip Level", 0, 10,
             "Sets motor current for loading, unloading, and manual moves through the filament path. "
             "Same as Buffer Feed Grip Level uses the current you selected for buffer refills.",
             {"options": [(0, "Same as Buffer Feed Grip Level"), *GRIP_LEVELS]}),
            ("pressure", "Buffer Feed Grip Level", 1, 10,
             "Sets the motor current used to push the buffer carriage during refills. Each level "
             "increases current by 50 mA. The Pressure Test can measure and save a level.",
             {"options": GRIP_LEVELS, "lastColumn": True}),
        ],
    },
    {
        "name": "Filament Travel",
        "fields": [
            ("preload_mm", "Preload Distance (mm)", 0, 300,
             "After newly inserted filament reaches the gear sensor (IN2), the feeder advances it by "
             "this distance to stage it before a full load."),
            ("load_speed", "Load Speed (mm/s)", 5, 60,
             "Sets how fast the feeder advances filament during the main portion of a load. The firmware "
             "can slow the final approach to the extruder."),
            ("unload_speed", "Unload Speed (mm/s)", 5, 60,
             "Sets the programmed retraction speed during an unload. The firmware may use a slower speed "
             "near the end or when handling a sensor stop."),
            ("buffer_speed", "Buffer Feed Speed (mm/s)", 5, 60,
             "Sets the speed the feeder uses to push filament during automatic buffer refills. It is "
             "separate from the speeds used for full loads and unloads."),
            ("lock_move_distance", "Lock Load and Unload Distances", None, None,
             "Keeps the configured load and unload distances fixed. When unlocked, the feeder can learn "
             "the load length from the extruder sensor and update the limit used for full unloads."),
        ],
    },
    {
        "name": "Sensors and Stops",
        "fields": [
            ("stop_unload_at_in2", "Stop Unloading Immediately when IN2 Clears", None, None,
             "Stops the motor immediately when the gear sensor (IN2) clears during an armed unload. With "
             "this off, the normal unload path can pull an additional 15 mm to clear the gear."),
            ("feed_distance_from_hub_main", "Reset Feed Distance when Hub Sensor Detects Filament", None, None,
             "If Hub Main starts empty and detects filament before a load finishes, the feeder resets "
             "the load distance counter once at that point. An occupied or unavailable hub at the start "
             "uses the original distance."),
            ("stop_unload_at_hub_main", "Stop Unload when Hub Sensor Clears", None, None,
             "Arms when Hub Main sees filament at the start of an unload. When the sensor clears, the "
             "feeder replaces the remaining unload distance with the extra retraction setting. If armed "
             "IN2 clears first or at the same time, the feeder stops with an error."),
            ("hub_main_unload_extra_mm", "Extra Retraction after Hub Sensor Clears (mm)", 0, 1000,
             "The distance to retract after Hub Main clears during an armed unload. It applies only when "
             "Stop Unload at Hub Sensor is enabled. Zero stops immediately, and an armed IN2 stop can "
             "end the extra move early."),
            ("stop_at_extruder", "Stop Loading at the Extruder Sensor", None, None,
             "Uses the selected extruder filament sensor to finish a load. Once the sensor changes from "
             "clear to occupied, the feeder continues for the configured extra feed distance."),
            ("extruder_extra_mm", "Extra Feed after Extruder Detection (mm)", 0, 5000,
             "How far to keep feeding after the extruder sensor first detects filament during a load. "
             "This can bridge the remaining distance from the sensor to the extruder gears. Requires "
             "Stop Load at Extruder."),
            ("stuck_mm", "Stuck Detection Distance (mm)", 30, 500,
             "How far a buffer refill can push filament while the carriage remains at home before the "
             "feeder raises a jam alarm. Other limits can apply while the feeder is assisting a filament "
             "change."),
            ("pause_on_stuck", "Pause on Jam", None, None,
             "Requests Klipper PAUSE for jam and no-feed alarms during a print. This is independent of "
             "Notify on Jam on firmware that supports both settings."),
            ("notify_on_stuck", "Notify on Jam", None, None,
             "Sends a push notification for jam and no-feed alarms. This is independent of Pause on Jam "
             "and requires a working Mobileraker notification setup."),
        ],
    },
]

# The alternate layout shares validation and controls with the original layout.
CLASSIC_FIELDS = {field[0]: field[2:] for group in SETTING_GROUPS for field in group["fields"]}
EXTRA_FIELDS = {
    "overfeed_mm": (0, 25,
        "How far the feeder continues pushing after the buffer carriage leaves home during a "
             "refill. A larger value stores more filament but leaves less travel for printer "
             "retractions. The Buffer Travel Test can set this automatically."),
    "brightness": (5, 100,
        "Sets OLED brightness as a percentage during normal operation, outside the Ready-idle and "
             "refill brightness states."),
    "brightness_ready": (0, 100,
        "Sets OLED brightness when the feeder is idle in READY. A value of zero turns the display "
             "off in that state."),
    "brightness_active": (5, 100,
        "Sets OLED brightness during a buffer refill and for a short time afterward."),
    "buzzer": (None, None,
        "Enables audible beeps from the feeder. Turning it off leaves the on-screen alarms and "
             "configured printer notifications available."),
    "k1_enabled": (None, None,
        "Enables the feeder firmware’s direct Moonraker link in Wi-Fi mode. The USB host has its "
             "own Moonraker connection."),
    "printer_name": (None, None,
        "The friendly printer name shown on the feeder’s display, in its logs, and in "
             "notifications. Use up to 12 printable ASCII characters.", {"type": "text", "maxLength": 12}),
    "printer_host": (None, None,
        "The IP address or hostname the feeder’s built-in Moonraker client connects to in Wi-Fi "
             "mode. The Panda-BFF USB host uses its own connection settings.", {"type": "text", "maxLength": 253}),
    "printer_port": (1, 65535,
        "The HTTP port of the printer’s Moonraker service for the feeder’s built-in Wi-Fi link. The "
             "usual default is 7125."),
    "api_key": (None, None,
        "The Moonraker API key for the feeder’s built-in Wi-Fi link when the printer requires "
             "authentication. A blank field keeps the stored key. Use Clear to remove it.", {"type": "password", "maxLength": 256}),
    "sensor": (None, None,
        "Selects the Klipper filament switch sensor at the extruder or toolhead. It supplies the "
             "signal for Stop Load at Extruder and helps prevent idle refills while the toolhead is "
             "empty. Auto lets the connection choose a sensor when it can identify one.", {"type": "sensor", "maxLength": 64}),
    "lock_printing": (None, None,
        "Blocks the feeder’s physical manual-move buttons and its built-in Wi-Fi motion controls "
             "while the printer is printing. The USB dashboard also requires an idle printer for its "
             "manual motion buttons."),
    "nofeed_mm": (0, 2000,
        "How much filament the printer can report extruding during a print without the buffer "
             "requesting a refill before the feeder raises a no-feed alarm. Set it to zero to disable "
             "the check."),
    "path_margin_mm": (0, 250,
        "The extra distance added to the measured path from the gear to the extruder sensor when a "
             "full load learns its distance automatically. Lock Load and Unload Distances prevents that "
             "learned value from being saved."),
    "retract_sync": (None, None,
        "Lets the feeder follow printer extruder retractions while the printer is outside an active "
             "print, so the feeder and extruder do not pull against each other."),
    "free_on_unload": (None, None,
        "Releases the feeder gear when the printer signals an unload, so the extruder can retract "
             "filament or shape the tip. The feeder grips again when the signal ends or the release "
             "times out."),
    "free_timeout_s": (5, 600,
        "The maximum time the feeder keeps its gear released in response to a printer unload before "
             "gripping again, even if the unload signal has not cleared."),
    "free_on_retract": (None, None,
        "Lets the feeder infer an unload from a long printer retraction outside a print when there "
             "is no explicit unload signal. Requires Release Gear after Printer Unload and automatic "
             "retraction following."),
    "free_retract_mm": (10, 200,
        "The accumulated printer retraction that counts as an unload when Detect Unload by "
             "Retraction is active. Shorter retractions leave the gear engaged."),
    "notify_runout": (None, None,
        "Sends a push notification when the filament tail leaves the feeder’s drive gear. The "
             "host’s Pause on Runout checkbox uses the Inlet sensor and is configured separately."),
    "moonraker_poll_interval_ms": (50, 1000,
        "The delay after a normal Moonraker check finishes and before the feeder starts the next "
             "check over Wi-Fi. The USB host uses its own Moonraker subscription."),
    "moonraker_post_retry_ms": (100, 60000,
        "The minimum wait before retrying a failed Wi-Fi telemetry update from PBF_SET when the "
             "update is still needed."),
    "moonraker_post_timeout_ms": (100, 5000,
        "How long the feeder waits for response data from a PBF_SET telemetry POST over Wi-Fi. A "
             "slow response can delay the next poll."),
    "macro_link_enabled": (None, None,
        "Uses Klipper macro variables to select the feeder and report sensor readings, action "
             "state, and the feeder’s address over Wi-Fi. Requires the feeder’s printer link and the "
             "companion macros."),
    "macro_link_name": (None, None,
        "The logical name the feeder’s firmware publishes through the Wi-Fi Klipper Macro Link. The "
             "USB host uses its own Feeder Name assignment for Klipper selection.", {"type": "text", "maxLength": 24}),
    "remote_hub_enabled": (None, None,
        "Allows this feeder to use hub readings from another feeder when it has no physical hub of "
             "its own. Turning it off stops remote and shared readings. The saved IP address and "
             "readings from a locally connected hub are preserved."),
    "remote_hub_address": (None, None,
        "The IPv4 address of the feeder with the physical hub. In USB mode, the host reads this "
             "address when USB Hub Source is set to Auto. Leave it blank for automatic USB hub "
             "discovery or shared Klipper hub readings in Wi-Fi mode.", {"type": "text", "maxLength": 15}),
    "wifi_ssid": (None, None,
        "The Wi-Fi network the feeder joins as a client. It takes effect the next time the feeder "
             "starts Wi-Fi. The Hotspot Name field controls the network the feeder broadcasts.", {"type": "text", "maxLength": 32}),
    "wifi_pass": (None, None,
        "The password for the Wi-Fi network the feeder joins. A blank field keeps the stored "
             "password, and Clear removes it. A changed password takes effect the next time Wi-Fi "
             "starts.", {"type": "password", "maxLength": 64}),
    "hotspot_ssid": (None, None,
        "The network name the feeder broadcasts when its hotspot runs. Leave this blank to use the "
             "generated PBF name. A change takes effect the next time the hotspot starts.", {"type": "text", "maxLength": 32, "placeholder": "PBF-xxxx"}),
    "hotspot_password": (None, None,
        "The password for the feeder’s own hotspot, using 8–63 printable ASCII characters. A blank "
             "field keeps the stored password. Use Clear and Save Settings to restore the factory "
             "password on the next hotspot start.", {"type": "password", "minLength": 8, "maxLength": 63}),
    "disable_hotspot_on_sta": (None, None,
        "Closes the feeder’s hotspot after it connects to the configured Wi-Fi network. If "
             "disabled, the feeder can keep broadcasting its hotspot while connected to that network."),
    "disable_wifi_on_usb": (None, None,
        "Turns off the feeder’s Wi-Fi radio while a verified USB host session is active. If "
             "disabled, Wi-Fi stays available and USB continues to handle printer control."),
    "english": (None, None,
        "Sets English or Traditional Chinese for this feeder’s built-in Wi-Fi page, firmware error "
             "messages, and notifications."),
}
EDITABLE = {**CLASSIC_FIELDS, **EXTRA_FIELDS}
SECRET_KEYS = {"api_key", "wifi_pass", "hotspot_password"}
NETWORK_KEYS = {"api_key", "wifi_pass", "wifi_ssid"}
HOTSPOT_KEYS = {"hotspot_ssid", "hotspot_password", "disable_hotspot_on_sta", "disable_wifi_on_usb"}

FEEDER_MOVEMENT_LAYOUT = {
    "Print and Standby": [
        ("lock_move_distance", "Lock Load and Unload Distances"),
        ("lock_printing", "Lock Manual Moves during Prints"),
        ("invert_dir", "Reverse Motor Direction"),
        ("idle_release", "Release Motor when Idle"),
        ("standby", "Standby when Printer Idle"),
        ("retract_sync", "Follow Printer Retractions"),
        ("overfeed_mm", "Buffer Parking Distance (mm)"),
        ("standby_min", "Standby Delay (min)"),
        ("free_timeout_s", "Gear Release Timeout (s)"),
        ("nofeed_mm", "No-Feed Threshold (mm)"),
        ("buffer_speed", "Buffer Refill Speed (mm/s)"),
    ],
    "Current": [
        ("move_level", "Load and Unload Grip Level"),
        ("pressure", "Buffer Feed Grip Level"),
        ("hold_ma", "Holding Current (mA)"),
    ],
    "Loading": [
        ("feed_distance_from_hub_main", "Reset Load Distance at Hub Sensor"),
        ("stop_at_extruder", "Stop Load at Extruder"),
        ("load_mm", "Load Distance (mm)"),
        ("preload_mm", "Preload Distance (mm)"),
        ("sensor", "Extruder Filament Sensor"),
        ("load_speed", "Load Speed (mm/s)"),
        ("extruder_extra_mm", "Extra Feed after Extruder Detection (mm)"),
    ],
    "Unloading": [
        ("free_on_unload", "Release Gear after Printer Unload"),
        ("free_on_retract", "Detect Unload by Retraction"),
        ("stop_unload_at_hub_main", "Stop Unload at Hub Sensor"),
        ("unload_mm", "Unload Distance (mm)"),
        ("free_retract_mm", "Unload Detection Threshold (mm)"),
        ("hub_main_unload_extra_mm", "Extra Retraction after Hub Main (mm)"),
        ("unload_speed", "Unload Speed (mm/s)"),
        ("stop_unload_at_in2", "Stop Unload Immediately at IN2"),
    ],
}

ALT_LAYOUT = {
    "Calibration": [
        ("ptest_temp", "Pressure Test Temperature (°C)"),
        ("path_margin_mm", "Path Calibration Margin (mm)"),
        ("steps_mm", "Motor Steps per mm"),
    ],
    "Display and Sound": [
        ("brightness", "Normal Brightness (%)"),
        ("brightness_ready", "Ready Brightness (%)"),
        ("brightness_active", "Refill Brightness (%)"),
        ("buzzer", "Buzzer"),
    ],
    "Alarms and Notifications": [
        ("pause_on_stuck", "Pause on Jam"),
        ("notify_on_stuck", "Notify on Jam"),
        ("notify_runout", "Notify on Runout"),
        ("stuck_mm", "Buffer Jam Threshold (mm)"),
    ],
    "Wi-Fi": [
        ("wifi_ssid", "Wi-Fi Network (SSID)"),
        ("wifi_pass", "Wi-Fi Password"),
        ("hotspot_ssid", "Hotspot Name (SSID)"),
        ("hotspot_password", "Hotspot Password"),
        ("disable_hotspot_on_sta", "Disable Hotspot when Connected to Remote Network"),
        ("disable_wifi_on_usb", "Disable Wi-Fi when Connected to USB"),
    ],
}

PRINTER_CONNECTION_LAYOUT = {
    "Klipper/Moonraker": [
        ("k1_enabled", "Enable Printer Link"),
        ("macro_link_enabled", "Enable Macro Link"),
        ("printer_name", "Printer Name"),
        ("printer_host", "Moonraker Host"),
        ("printer_port", "Moonraker Port"),
        ("api_key", "Moonraker API Key"),
        ("moonraker_poll_interval_ms", "Moonraker Poll Interval (ms)"),
        ("moonraker_post_timeout_ms", "Telemetry Read Timeout (ms)"),
        ("moonraker_post_retry_ms", "Telemetry Retry Delay (ms)"),
    ],
    "Remote Hub": [
        ("remote_hub_enabled", "Connect to Remote Hub"),
        ("remote_hub_address", "Remote Hub IP Address"),
    ],
}


def _setting_groups(layout):
    return [
        {
            "name": name,
            "fields": [(key, label, *EDITABLE[key]) for key, label in fields],
        }
        for name, fields in layout.items()
    ]


_ALT_GROUPS = {group["name"]: group for group in _setting_groups(ALT_LAYOUT)}
ALT_SETTING_GROUPS = [
    {"name": "Diagnostics", "fields": []},
    _ALT_GROUPS["Wi-Fi"],
    {"name": "Feeder Movement", "groups": _setting_groups(FEEDER_MOVEMENT_LAYOUT)},
    _ALT_GROUPS["Calibration"],
    {"name": "Printer Connection", "groups": _setting_groups(PRINTER_CONNECTION_LAYOUT)},
    _ALT_GROUPS["Alarms and Notifications"],
    _ALT_GROUPS["Display and Sound"],
]


def validate_settings(values: dict) -> None:
    if not values:
        raise ValueError("Choose at least one setting to save.")
    for key, value in values.items():
        if key not in EDITABLE:
            raise ValueError(f"Unsupported feeder setting: {key}")
        low, high, _, *extra = EDITABLE[key]
        text_limit = extra[0].get("maxLength") if extra else None
        if text_limit is not None:
            valid = (type(value) is str and len(value.encode("utf-8")) <= text_limit
                     and not any(ord(char) < 32 or ord(char) == 127 for char in value))
        elif low is None:
            valid = type(value) is bool
        elif key == "steps_mm":
            valid = type(value) in (int, float) and low <= value <= high
        else:
            valid = type(value) is int and low <= value <= high
        if key == "hotspot_password" and valid and value:
            valid = len(value) >= 8 and value.isascii()
        if key == "nofeed_mm" and valid and 0 < value < 30:
            valid = False
        if key == "macro_link_name" and valid:
            valid = re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*", value) is not None
        if key == "remote_hub_address" and valid and value:
            try:
                IPv4Address(value)
            except ValueError:
                valid = False
        if not valid:
            raise ValueError(f"Invalid value for {key}.")


def visible_settings(values: dict) -> dict:
    readable = (EDITABLE.keys() - SECRET_KEYS) | {"api_key_set", "wifi_pass_set", "hotspot_password_set", "network_settings"}
    return {key: value for key, value in values.items() if key in readable}
