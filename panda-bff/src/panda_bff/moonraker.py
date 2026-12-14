import asyncio
import json
import logging
import time
from itertools import count
from typing import Any

from websockets.asyncio.client import connect
from websockets.exceptions import WebSocketException

LOGGER = logging.getLogger(__name__)

OBJECTS = {
    "webhooks": ["state", "state_message"],
    "print_stats": ["state", "filename", "filament_used"],
    "motion_report": ["live_extruder_velocity", "live_position"],
    "extruder": ["temperature", "target", "can_extrude"],
    "gcode_macro _PBF_STATUS": ["selected", "feeders"],
    "gcode_macro _PBF_PATH": ["kind"],
    "gcode_macro _PBF_HANDOFF": ["phase"],
    "gcode_macro _PBF_FAULT": ["source", "code", "boot_id"],
    "gcode_macro PBF": ["mode"],
    "display_status": ["message"],
}
PRINT_STATES = {"standby", "printing", "paused", "complete", "cancelled", "error"}
SENSOR_PREFIX = "filament_switch_sensor "
SENSOR_HINTS = ("toolhead", "extruder", "nozzle", "head", "tool")


def pick_filament_sensor(candidates: list[str], setting: str | None) -> str:
    setting = (setting or "").lower()
    if setting == "none":
        return ""
    if setting not in ("", "auto"):
        return next((name for name in candidates if setting in (
            name.lower(), name[len(SENSOR_PREFIX):].lower(),
        )), "")
    for hint in SENSOR_HINTS:
        match = next((name for name in candidates if hint in name[len(SENSOR_PREFIX):].lower()), "")
        if match:
            return match
    return candidates[-1] if candidates else ""


class PrinterCommandError(Exception):
    pass


async def handshake(socket, request_id: int, method: str, params: dict | None = None):
    request = {"jsonrpc": "2.0", "id": request_id, "method": method}
    if params is not None:
        request["params"] = params
    await socket.send(json.dumps(request))
    deadline = time.monotonic() + 5
    while True:
        reply = json.loads(await asyncio.wait_for(socket.recv(), max(0, deadline - time.monotonic())))
        if reply.get("id") == request_id:
            if "error" in reply:
                raise ValueError(f"Moonraker rejected {method}")
            return reply["result"]


class MoonrakerMonitor:
    def __init__(self, url: str | None, api_key: str | None):
        self.url = url
        self._headers = {"X-Api-Key": api_key} if api_key else None
        self.connection = "connecting" if url else "unconfigured"
        self.objects: dict[str, dict[str, Any]] = {}
        self._motion_at = 0.0
        self._socket = None
        self._request_ids = count(3)
        self._pending: dict[int, asyncio.Future] = {}

    def snapshot(self) -> dict:
        return {"connection": self.connection, "objects": self.objects}

    def selected_name(self) -> str | None:
        value = self.objects.get("gcode_macro _PBF_STATUS", {}).get("selected")
        return value if isinstance(value, str) else None

    def ready(self) -> bool:
        return self.connection == "connected" and self.objects.get("webhooks", {}).get("state") == "ready"

    def selected_and_ready(self, name: str) -> bool:
        return (
            self.ready()
            and self.objects.get("print_stats", {}).get("state") in PRINT_STATES
            and self.selected_name() == name
        )

    async def run_gcode(self, script: str, timeout: float = 20) -> None:
        socket = self._socket
        if socket is None or not self.ready():
            raise PrinterCommandError("Klipper is not ready")
        request_id = next(self._request_ids)
        pending = asyncio.get_running_loop().create_future()
        self._pending[request_id] = pending
        payload = {"jsonrpc": "2.0", "id": request_id, "method": "printer.gcode.script",
                   "params": {"script": script}}
        try:
            await asyncio.wait_for(socket.send(json.dumps(payload)), 2)
            response = await asyncio.wait_for(pending, timeout)
            if "error" in response:
                raise PrinterCommandError(str(response["error"].get("message", "Klipper rejected G-code")))
        except (OSError, TimeoutError, asyncio.TimeoutError, WebSocketException) as exc:
            raise PrinterCommandError("Moonraker command outcome unknown") from exc
        finally:
            self._pending.pop(request_id, None)

    def feeder_snapshot(self, name: str, sensor: str | None) -> dict:
        ready = self.ready()
        print_stats = self.objects.get("print_stats", {})
        state = print_stats.get("state", "unknown")
        motion = self.objects.get("motion_report", {})
        # A cached nonzero speed must not keep Follow running after updates stall.
        velocity = motion.get("live_extruder_velocity", 0) if time.monotonic() - self._motion_at <= 0.45 else 0
        position = motion.get("live_position") or []
        extruder = self.objects.get("extruder", {})
        mode = self.objects.get("gcode_macro PBF", {}).get("mode")
        message = self.objects.get("display_status", {}).get("message")
        marker = message.upper().partition("PBF:")[2] if isinstance(message, str) else ""
        if marker.startswith("FREE"):
            mode = 1
        elif marker.startswith("FOLLOW"):
            mode = 2
        elif "display_status" in self.objects and mode is None:
            mode = 0
        candidates = [key for key in self.objects if key.startswith(SENSOR_PREFIX)]
        switch = pick_filament_sensor(candidates, sensor)
        detected = self.objects.get(switch, {}).get("filament_detected")
        return {
            "selected": self.selected_and_ready(name),
            "klippy_ready": ready,
            "print_state": state if state in PRINT_STATES else "unknown",
            "extruder_velocity": velocity,
            "extruder_pos": position[3] if len(position) >= 4 else 0,
            "filament_used": print_stats.get("filament_used", 0),
            "nozzle_temp": extruder.get("temperature"),
            "nozzle_target": extruder.get("target"),
            "can_extrude": extruder.get("can_extrude", False),
            "ext_sensor": detected if isinstance(detected, bool) else None,
            "pbf_mode": int(mode) if type(mode) in (int, float) and mode in (0, 1, 2) else None,
            "pbf_from_m117": marker.startswith(("FREE", "FOLLOW")),
        }

    async def run(self) -> None:
        if not self.url:
            return

        while True:
            try:
                self.connection = "connecting"
                async with connect(
                    self.url,
                    additional_headers=self._headers,
                    open_timeout=5,
                    close_timeout=2,
                    ping_interval=1,
                    ping_timeout=1,
                    proxy=None,
                ) as socket:
                    available = (await handshake(socket, 1, "printer.objects.list"))["objects"]
                    objects = {name: OBJECTS[name] for name in available if name in OBJECTS}
                    objects.update({name: ["filament_detected"] for name in available if name.startswith(SENSOR_PREFIX)})
                    initial = await handshake(socket, 2, "printer.objects.subscribe", {"objects": objects})
                    self.objects = initial["status"]
                    self._motion_at = time.monotonic()
                    self._socket = socket
                    self.connection = "connected"

                    async for message in socket:
                        notification = json.loads(message)
                        request_id = notification.get("id")
                        if type(request_id) is int:
                            future = self._pending.get(request_id)
                            if future is not None and not future.done():
                                future.set_result(notification)
                            continue
                        method = notification.get("method")
                        if method in ("notify_klippy_shutdown", "notify_klippy_disconnected"):
                            break
                        if method == "notify_status_update":
                            for name, fields in notification["params"][0].items():
                                self.objects.setdefault(name, {}).update(fields)
                                if name == "motion_report":
                                    self._motion_at = time.monotonic()
            except (
                OSError, TimeoutError, asyncio.TimeoutError, WebSocketException,
                ValueError, KeyError, TypeError, AttributeError,
            ) as exc:
                LOGGER.warning("Moonraker connection ended (%s)", type(exc).__name__)
            finally:
                self._socket = None
                self.objects = {}
                self.connection = "disconnected"
                for future in self._pending.values():
                    if not future.done():
                        future.set_result({"error": {"message": "Moonraker disconnected; command outcome unknown"}})

            await asyncio.sleep(3)
