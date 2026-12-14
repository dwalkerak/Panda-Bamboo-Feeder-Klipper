import asyncio
import json
import logging
import shlex
from collections.abc import Callable
from contextlib import suppress
from pathlib import Path

from .config import HostConfig
from .feeders import FeederSessions
from .moonraker import MoonrakerMonitor, PrinterCommandError

LOGGER = logging.getLogger(__name__)
STATUS_OBJECT = "gcode_macro _PBF_STATUS"
KLIPPER_FRAME_END = b"\x03"


def macro_status(sessions: FeederSessions, config: HostConfig) -> dict:
    feeders = sessions.snapshot(config)
    names = {feeder["hardware_id"]: feeder["name"] for feeder in feeders}
    result = {}
    for feeder in feeders:
        status = feeder["telemetry"] or {}
        hub = status.get("hub") or {}
        boot_id, manual_reset = sessions.recovery_identity(feeder["hardware_id"])
        result[feeder["name"]] = {
            "connected": feeder["connected"],
            "active": feeder["connected"] and status.get("macro_link_motion_locked") is False,
            "state": status.get("state"),
            "moving": bool(status.get("moving")),
            "alarm": bool(status.get("alarm")),
            "boot_id": boot_id,
            "manual_buffer_reset": manual_reset,
            "unload_sequence": status.get("unload_sequence"),
            "unload_result": status.get("unload_result"),
            "hub_expected": status.get("hub_expected", False),
            "handoff_feeder": names.get(feeder["handoff_hardware_id"], ""),
            "sensors": {
                "inlet": _sensor(status, "in1"),
                "gear": _sensor(status, "in2"),
                "hub": _sensor(hub, "main"),
                "ext": _sensor(hub, "ext"),
                "buffer": _sensor(status, "buf_full"),
                "motor": _sensor(status, "driver"),
            },
        }
    return result


def _sensor(status, key):
    value = status.get(key)
    return None if value is None else bool(value)


async def _send_local_feedback(socket_path: Path, script: str) -> None:
    reader, writer = await asyncio.open_unix_connection(socket_path)
    try:
        packet = {"id": 1, "method": "gcode/script", "params": {"script": script}}
        writer.write(json.dumps(packet).encode("utf-8") + KLIPPER_FRAME_END)
        await writer.drain()
        reply = json.loads((await reader.readuntil(KLIPPER_FRAME_END))[:-1])
        if not isinstance(reply, dict) or reply.get("id") != 1:
            raise PrinterCommandError("Unexpected response from the Klipper socket")
        if isinstance(reply.get("error"), dict):
            raise PrinterCommandError(reply["error"].get("message", "Klipper rejected the update"))
        if not isinstance(reply.get("result"), dict):
            raise PrinterCommandError("Klipper did not confirm the feeder update")
    finally:
        writer.close()
        with suppress(OSError):
            await writer.wait_closed()


async def publish_status(
    printer: MoonrakerMonitor, sessions: FeederSessions, assignments: Callable[[], HostConfig],
    *, klipper_socket: Path | None = None,
) -> None:
    while True:
        current = printer.objects.get(STATUS_OBJECT, {})
        if printer.ready() and "feeders" in current:
            latest = macro_status(sessions, assignments())
            if current["feeders"] != latest:
                value = shlex.quote(repr(latest))
                script = f"SET_GCODE_VARIABLE MACRO=_PBF_STATUS VARIABLE=feeders VALUE={value}"
                try:
                    if klipper_socket is None:
                        await printer.run_gcode(script, timeout=5)
                    else:
                        await asyncio.wait_for(_send_local_feedback(klipper_socket, script), timeout=5)
                except PrinterCommandError as exc:
                    LOGGER.warning("Unable to publish USB feeder status: %s", exc)
                except (OSError, ValueError, asyncio.TimeoutError, asyncio.IncompleteReadError,
                        asyncio.LimitOverrunError) as exc:
                    LOGGER.warning("Unable to publish USB feeder status through %s: %s",
                                   klipper_socket, str(exc) or type(exc).__name__)
        await asyncio.sleep(.5)
