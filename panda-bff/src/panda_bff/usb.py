import asyncio
import json
import logging
import os
import re
import time
from collections.abc import Callable
from concurrent.futures import ThreadPoolExecutor
from contextlib import suppress
from dataclasses import dataclass
from functools import partial

import serial
from serial.tools import list_ports

from .config import FeederAssignment, HostConfig
from .feeder_logs import FeederLogs
from .feeder_settings import HOTSPOT_KEYS, NETWORK_KEYS
from .feeders import FeederSessions
from .moonraker import MoonrakerMonitor, PrinterCommandError
from .peer_hub import PeerHub

LOGGER = logging.getLogger(__name__)
PREFIX = b"@PBF "
REPLY_LIMIT = 4096
ADAPTERS = {(0x1A86, 0x7522), (0x1A86, 0x7523), (0x1A86, 0x5523)}
IDLE_STATE_ACTIONS = {"stage", "ready", "standby", "preload"}
STATE_ACTIONS = IDLE_STATE_ACTIONS | {"recover"}
ACTIONS = {"load", "unload", "unload_hub", "unload_runout", "move", "free", "grip", "follow", "stop"} | STATE_ACTIONS
PRINTER_FILAMENT_ALARMS = {"PBF_PAUSE REASON=ERROR", "PBF_PAUSE REASON=STUCK"}
SETUP_TESTS = {"fulltest", "btest", "ptest"}
DISTANCE_ACTIONS = {"feed_dist", "unload_dist"}
STOP_ACTIONS = {"stop", "hold_stop", "test_stop"}
DIAGNOSTIC_ACTIONS = {"beep", "notify_test", "stats_clear"}
DASHBOARD_IDLE_ACTIONS = SETUP_TESTS | DISTANCE_ACTIONS | {"hold_feed", "hold_retract"}
DASHBOARD_ACTIONS = DASHBOARD_IDLE_ACTIONS | STOP_ACTIONS | DIAGNOSTIC_ACTIONS | STATE_ACTIONS | {"free", "grip"}
UNSELECTED_ACTIONS = STOP_ACTIONS | {"beep", "stats_clear", "recover"}
IDLE_PRINT_STATES = {"standby", "complete", "cancelled", "error"}


@dataclass
class SetupTest:
    original_target: int
    temperature: int
    until: float
    heated: bool = False
    anchored: bool = False



class ProtocolError(Exception):
    pass


class SerialLink:
    """One serial port. Every operation runs on this port's dedicated thread."""

    def __init__(self, port: str):
        self.device = serial.Serial(
            baudrate=115200, timeout=0.05, write_timeout=1,
            exclusive=True if os.name == "posix" else None,
        )
        self.device.port = port
        self.device.dtr = self.device.rts = False
        self._id = 0
        self._received = bytearray()

    def open(self) -> None:
        self.device.open()

    def close(self) -> None:
        self.device.close()

    def request(self, op: str, **fields) -> dict:
        self._id += 1
        packet = {"id": self._id, "op": op, **fields}
        frame = PREFIX + json.dumps(packet, allow_nan=False).encode() + b"\n"
        if len(frame) > 2049:
            raise ProtocolError("USB request exceeds the firmware frame limit")
        if self.device.write(b"\n" + frame) != len(frame) + 1:
            raise ProtocolError("Incomplete USB write")

        deadline = time.monotonic() + 1.5
        while time.monotonic() < deadline:
            chunk = self.device.read(min(self.device.in_waiting or 1, REPLY_LIMIT))
            self._received.extend(chunk)
            while (end := self._received.find(b"\n")) >= 0:
                line = bytes(self._received[:end])
                del self._received[:end + 1]
                if not line.startswith(PREFIX) or len(line) > REPLY_LIMIT:
                    continue
                try:
                    reply = json.loads(line[len(PREFIX):])
                except (UnicodeDecodeError, ValueError):
                    continue
                if isinstance(reply, dict) and reply.get("id") == self._id:
                    if reply.get("ok") is not True:
                        raise ProtocolError(str(reply.get("error", "USB request rejected")))
                    return reply
            if len(self._received) > REPLY_LIMIT:
                self._received.clear()
        raise TimeoutError(f"No USB reply to {op}")


@dataclass
class FeederRequest:
    operation: str
    fields: dict
    result: asyncio.Future
    idle_only: bool = False


class UsbFeederService:
    def __init__(
        self,
        assignments: Callable[[], HostConfig],
        sessions: FeederSessions,
        printer: MoonrakerMonitor,
        feeder_logs: FeederLogs,
    ):
        self._assignments = assignments
        self._sessions = sessions
        self._printer = printer
        self._feeder_logs = feeder_logs
        self._ports: dict[str, asyncio.Task] = {}
        self._probes: dict[str, asyncio.Event] = {}
        self._found: dict[str, dict] = {}
        self._scan_lock = asyncio.Lock()
        self._claimed: dict[str, FeederAssignment] = {}
        self._commands: dict[str, asyncio.Queue] = {}
        self._settings_requests: dict[str, asyncio.Queue] = {}
        self._selected_link: str | None = None
        self._runout_task: asyncio.Task | None = None
        self._refill_hold: dict[str, asyncio.Future] = {}
        self._paused_hold_seen: set[str] = set()
        self._hub_seen: set[str] = set()
        self._hub_fault_reported: set[str] = set()
        self._fault_tasks: set[asyncio.Task] = set()
        self._reboot_attempts: set[tuple[str, int]] = set()

    async def run(self) -> None:
        try:
            while True:
                await self._discover()
                await asyncio.sleep(1)
        finally:
            for task in self._ports.values():
                task.cancel()
            await asyncio.gather(*self._ports.values(), return_exceptions=True)
            if self._runout_task is not None:
                self._runout_task.cancel()
                await asyncio.gather(self._runout_task, return_exceptions=True)
            for task in self._fault_tasks:
                task.cancel()
            await asyncio.gather(*self._fault_tasks, return_exceptions=True)

    def discovered(self) -> list[dict]:
        return list({entry["hardware_id"]: entry for entry in self._found.values()}.values())

    async def scan(self) -> list[dict]:
        try:
            probes = await self._discover(force=True)
            await asyncio.wait_for(asyncio.gather(*(probe.wait() for probe in probes)), timeout=3)
        except asyncio.TimeoutError:
            pass  # Include completed probes even if another adapter is slow.
        return self.discovered()

    async def _discover(self, force: bool = False) -> list[asyncio.Event]:
        async with self._scan_lock:
            devices = await asyncio.to_thread(list_ports.comports)
            available = {device.device for device in devices if (device.vid, device.pid) in ADAPTERS}
            for port, task in list(self._ports.items()):
                if task.done():
                    task.result()
                    self._ports.pop(port)
                    self._probes.pop(port)
            for port in self._found.keys() - available:
                del self._found[port]
            for port in sorted(available - self._ports.keys()):
                known = self._found.get(port)
                assignment = self._find(known["hardware_id"]) if known is not None else None
                if known is not None and not force and (assignment is None or not assignment.enabled):
                    continue
                probe = self._probes[port] = asyncio.Event()
                self._ports[port] = asyncio.create_task(self._serve_port(port, probe))
            return [self._probes[port] for port in available if port in self._probes]

    async def action(self, name: str, hardware_id: str, action: str, mm: float | None) -> dict:
        assignment = self._find(hardware_id)
        if assignment is None or assignment.name != name:
            raise ProtocolError("Name and hardware ID do not match a configured feeder")
        if not assignment.enabled:
            raise ProtocolError("Feeder is disabled for this printer")
        return await self._queue_action(assignment, action, mm, idle_only=False)

    async def _queue_action(self, assignment: FeederAssignment, action: str, mm: float | None, *, idle_only: bool) -> dict:
        capability = "preload_retry_supported" if action == "preload" else "state_controls_supported"
        if action in {"standby", "unload_hub"} and not self._supports(assignment.hardware_id, "runout_control_supported"):
            raise ProtocolError("Update the feeder firmware for the new runout controls.")
        if action in STATE_ACTIONS and not self._supports(assignment.hardware_id, capability):
            raise ProtocolError("Update the feeder firmware to change its state over USB.")
        if action in IDLE_STATE_ACTIONS:
            paused = self._printer.objects.get("print_stats", {}).get("state") == "paused"
            if not self._printer_idle() and not (paused and action != "preload"):
                raise ProtocolError("Wait for an idle printer, or pause the print before changing the buffer state.")
            idle_only = idle_only or action == "preload"
        if action not in UNSELECTED_ACTIONS and not self._can_move(assignment):
            raise ProtocolError("Feeder is not selected and ready for this USB command")
        fields = {"action": action}
        if mm is not None:
            fields["mm"] = mm
        return await self._enqueue(assignment.hardware_id, "action", fields, idle_only=idle_only)

    def _printer_idle(self) -> bool:
        return self._printer.objects.get("print_stats", {}).get("state") in IDLE_PRINT_STATES

    def _paused_fault_recovery(self, assignment: FeederAssignment) -> bool:
        status = self._sessions.telemetry(assignment.hardware_id)
        fault = self._printer.objects.get("gcode_macro _PBF_FAULT", {})
        return (self._supports(assignment.hardware_id, "runout_control_supported")
                and self._printer.objects.get("print_stats", {}).get("state") == "paused"
                and fault.get("source") == assignment.name and bool(fault.get("code"))
                and status.get("moving") == 0 and not status.get("test"))

    async def dashboard_action(self, hardware_id: str, action: str, mm: int | None) -> dict:
        if action not in DASHBOARD_ACTIONS:
            raise ProtocolError("Unknown dashboard action.")
        capability = "diagnostics_supported" if action in DIAGNOSTIC_ACTIONS else "manual_controls"
        if action not in STATE_ACTIONS and not self._supports(hardware_id, capability):
            raise ProtocolError("Update the feeder firmware to use this USB control.")
        idle_only = action in DASHBOARD_IDLE_ACTIONS
        if idle_only and not self._printer_idle():
            raise ProtocolError("Manual feed and setup tests require an idle printer.")
        assignment = self._find(hardware_id)
        if assignment is None or not assignment.enabled:
            raise ProtocolError("Enable this feeder before sending USB commands.")
        return await self._queue_action(assignment, action, mm, idle_only=idle_only)

    def _supports(self, hardware_id: str, capability: str) -> bool:
        return any(device["hardware_id"] == hardware_id and device.get(capability)
                   for device in self.discovered())

    async def settings(self, hardware_id: str, changes: dict | None = None) -> dict:
        assignment = self._find(hardware_id)
        if assignment is None or not assignment.enabled:
            raise ProtocolError("Enable this feeder before editing its USB settings")
        if changes is None:
            return await self._enqueue(hardware_id, "get_settings", {})
        return await self._enqueue(hardware_id, "set_settings", {"settings": changes})

    async def restart(self, hardware_id: str, wait_for_session: bool = False) -> dict:
        assignment = self._find(hardware_id)
        if assignment is None or not assignment.enabled:
            raise ProtocolError("Enable this feeder before restarting it.")
        if not self._supports(hardware_id, "restart_supported"):
            raise ProtocolError("Update the feeder firmware to support restarting over USB.")
        deadline = time.monotonic() + (10 if wait_for_session else 0)
        while True:
            if self._find(hardware_id) != assignment:
                raise ProtocolError("Feeder assignment changed.")
            if not self._printer.ready() or not (self._printer_idle() or self._paused_fault_recovery(assignment)):
                raise ProtocolError("Wait until the printer is idle before restarting the feeder.")
            if self._claimed.get(hardware_id) == assignment and hardware_id in self._settings_requests:
                return await self._enqueue(hardware_id, "restart", {})
            if time.monotonic() >= deadline:
                raise ProtocolError("Feeder has no verified USB session.")
            await asyncio.sleep(0.1)

    async def _enqueue(self, hardware_id: str, operation: str, fields: dict, *, idle_only: bool = False) -> dict:
        queues = self._commands if operation == "action" else self._settings_requests
        queue = queues.get(hardware_id)
        if queue is None:
            raise ProtocolError("Feeder has no verified USB session")
        result = asyncio.get_running_loop().create_future()
        try:
            queue.put_nowait(FeederRequest(operation, fields, result, idle_only))
        except asyncio.QueueFull as exc:
            raise ProtocolError("A feeder command is already queued") from exc
        return await result

    async def selected_action(self, expected: str, action: str, mm: float | None) -> dict:
        if self._printer.selected_name() != expected:
            raise ProtocolError("Klipper selection changed or has not reached Panda-BFF yet")
        assignment = next((feeder for feeder in self._assignments().feeders if feeder.name == expected), None)
        if assignment is None:
            raise ProtocolError("The selected feeder has no hardware ID assignment")
        return await self.action(expected, assignment.hardware_id, action, mm)

    def _find(self, hardware_id: str) -> FeederAssignment | None:
        return next(
            (feeder for feeder in self._assignments().feeders if feeder.hardware_id == hardware_id),
            None,
        )

    def owns_selection(self, hardware_id: str) -> bool:
        return self._selected_link == hardware_id

    def _can_move(self, assignment: FeederAssignment) -> bool:
        return (
            assignment.enabled and self.owns_selection(assignment.hardware_id)
            and self._printer.selected_and_ready(assignment.name)
        )

    async def _serve_port(self, port: str, probe: asyncio.Event) -> None:
        loop = asyncio.get_running_loop()
        link = SerialLink(port)
        executor = ThreadPoolExecutor(max_workers=1, thread_name_prefix="pbf-usb")
        hardware_id = None
        token = None
        restarting = False

        async def io(fn, *args, **kwargs):
            return await loop.run_in_executor(executor, partial(fn, *args, **kwargs))

        try:
            await io(link.open)
            await asyncio.sleep(0.4)
            hello = await io(link.request, "hello")
            candidate = hello.get("hardware_id")
            if hello.get("protocol") != 1 or not isinstance(candidate, str):
                raise ProtocolError("Unsupported USB feeder protocol")
            self._found[port] = {
                "hardware_id": candidate, "firmware": hello.get("firmware"),
                "manual_controls": hello.get("manual_controls") is True,
                "restart_supported": hello.get("restart_supported") is True,
                "diagnostics_supported": hello.get("diagnostics_supported") is True,
                "state_controls_supported": hello.get("state_controls_supported") is True,
                "preload_retry_supported": hello.get("preload_retry_supported") is True,
                "runout_control_supported": hello.get("runout_control_supported") is True,
            }
            probe.set()
            assignment = self._find(candidate)
            if assignment is None or not assignment.enabled or candidate in self._claimed:
                return
            if hello.get("active") is not False:
                return  # The previous host may still hold the lease.
            self._claimed[candidate] = assignment
            hardware_id = candidate
            opened = await io(
                link.request, "open", protocol=1, hardware_id=hardware_id,
                challenge=hello["challenge"],
            )
            token = opened["session"]
            if type(token) is not int or token <= 0:
                raise ProtocolError("Feeder returned an invalid session token")
            LOGGER.info("USB feeder %s (%s) connected on %s", assignment.name, hardware_id, port)

            async def request(op, **fields):
                return await io(link.request, op, session=token, **fields)

            settings = (await request("get_settings"))["settings"]
            actions = self._commands[hardware_id] = asyncio.Queue(maxsize=1)
            config_requests = self._settings_requests[hardware_id] = asyncio.Queue(maxsize=1)
            try:
                async with self._sessions.verified_session(hardware_id) as publish:
                    restarting = await self._relay(
                        assignment, settings, actions, config_requests, request, publish,
                        hello.get("diagnostics_supported") is True, hello.get("boot_id"),
                    )
            finally:
                self._commands.pop(hardware_id, None)
                self._settings_requests.pop(hardware_id, None)
                for queue in (actions, config_requests):
                    if not queue.empty():
                        pending = queue.get_nowait()
                        if not pending.result.done():
                            pending.result.set_exception(ProtocolError("Feeder disconnected before command was sent"))
        except (OSError, ProtocolError, KeyError, TypeError, ValueError) as exc:
            if not probe.is_set():
                self._found.pop(port, None)
            LOGGER.info("USB port %s: %s", port, exc)
        finally:
            probe.set()
            if token is not None and not restarting:
                with suppress(OSError, ProtocolError):
                    await io(link.request, "close", session=token)
            with suppress(OSError):
                await io(link.close)
            executor.shutdown(wait=False)
            if hardware_id is not None:
                self._claimed.pop(hardware_id, None)

    async def _relay(self, assignment, settings, actions, config_requests, request, publish, diagnostics, boot_id) -> bool:
        next_status = 0.0
        last_fields = None
        last_printer = 0.0
        event_task = None
        next_event = 0.0
        setup = None
        previous_inlet = None
        previous_runout = None
        peer = PeerHub()
        local_hub = False
        status = {}
        next_log = 0.0
        try:
            while self._find(assignment.hardware_id) == assignment:
                now = time.monotonic()
                printer = self._printer.feeder_snapshot(assignment.name, settings.get("sensor"))
                hardware_id = assignment.hardware_id
                if printer["selected"] and self._selected_link is None:
                    self._selected_link = hardware_id
                printer["selected"] = printer["selected"] and self._selected_link == hardware_id
                hold = self._refill_hold.get(hardware_id)
                if hold is not None and printer["print_state"] == "paused":
                    self._paused_hold_seen.add(hardware_id)
                if hold is not None and hold.done() and (not printer["selected"] or (
                    printer["print_state"] in IDLE_PRINT_STATES
                    or (printer["print_state"] == "printing" and hardware_id in self._paused_hold_seen)
                )):
                    self._refill_hold.pop(hardware_id, None)
                    self._paused_hold_seen.discard(hardware_id)
                    hold = None
                printer["refill_held"] = hold is not None
                source = self._assignments().usb_hub_sources.get(hardware_id)
                remote_enabled = not local_hub and settings.get("remote_hub_enabled", True)
                address = (settings.get("remote_hub_address") or "") if remote_enabled and source is None else ""
                hub = peer.read(address)
                if remote_enabled and not address:
                    hub = self._sessions.shared_hub(hardware_id, source)
                if local_hub or hub is not None:
                    self._hub_seen.add(hardware_id)
                fields = {"printer": printer, "hub": hub}
                # Actual traffic renews the lease. Continue refreshing the printer snapshot while ready.
                if fields != last_fields or (
                    (printer["klippy_ready"] or hub is not None) and now - last_printer >= 0.2
                ):
                    receipt = await request("printer", **fields)
                    if hold is not None and not hold.done() and receipt.get("refill_held") is True:
                        hold.set_result(True)
                    last_fields = fields
                    last_printer = now

                if setup is not None and (not self._can_move(assignment) or not self._printer_idle()):
                    if event_task is not None:
                        event_task.cancel()
                        await asyncio.gather(event_task, return_exceptions=True)
                        event_task = None
                    await request("action", action="test_stop")
                    await self._finish_setup(setup)
                    setup = None

                if not actions.empty():
                    command = actions.get_nowait()
                    if not command.result.done():
                        if command.fields["action"] in SETUP_TESTS and setup is not None:
                            command.result.set_exception(ProtocolError("Wait for the previous setup test to finish."))
                        elif command.fields["action"] in SETUP_TESTS:
                            target = self._printer.objects.get("extruder", {}).get("target", 0)
                            if await self._run_action(assignment, request, command):
                                setup = SetupTest(int(target), settings["ptest_temp"], now + 2.0)
                        else:
                            await self._run_action(assignment, request, command)
                elif not config_requests.empty():
                    command = config_requests.get_nowait()
                    if not command.result.done():
                        if command.operation == "restart":
                            if setup is not None or event_task is not None:
                                command.result.set_exception(ProtocolError("Wait for feeder activity to finish before restarting."))
                            elif await self._run_restart(assignment, request, command):
                                return True
                        else:
                            await self._run_settings(assignment, settings, request, command)

                if now >= next_status:
                    status = (await request("status"))["status"]
                    local_hub = status.get("hub_connected") is True
                    if local_hub:
                        self._hub_seen.add(hardware_id)
                    status["hub_expected"] = local_hub or (remote_enabled and (
                        hardware_id in self._hub_seen or bool(source or address)
                    ))
                    status["boot_id"] = boot_id
                    publish(status)
                    sequence = status.get("runout_event")
                    if (type(sequence) is int and previous_runout is not None and sequence != previous_runout):
                        self._handle_runout(assignment)
                    if type(sequence) is int:
                        previous_runout = sequence
                    previous_inlet = self._observe_inlet(assignment, status, previous_inlet)
                    self._check_hub_fault(assignment, status)
                    fault = self._printer.objects.get("gcode_macro _PBF_FAULT", {})
                    restart_key = (hardware_id, boot_id)
                    if (boot_id is not None and fault.get("code") == "LINK_FAULT"
                            and fault.get("source") == assignment.name and fault.get("boot_id") == boot_id
                            and printer["print_state"] == "paused" and status.get("moving") == 0
                            and not status.get("alarm") and restart_key not in self._reboot_attempts):
                        self._reboot_attempts.add(restart_key)
                        receipt = await request("restart", fault_recovery=True)
                        if receipt.get("restarting") is True:
                            return True
                    if setup is not None and status.get("test"):
                        setup.until = now + 2.0
                    # Never grant a second feeder until the last one has acknowledged revocation
                    # and stopped moving. A lost serial link leaves the previous feeder unverified.
                    if (self._selected_link == hardware_id and not printer["selected"]
                            and status.get("macro_link_motion_locked") is True
                            and status.get("moving") == 0):
                        self._selected_link = None
                    next_status = now + 0.5
                if event_task is not None and event_task.done():
                    event_id = event_task.result()
                    event_task = None
                    try:
                        await request("gcode_ack", event_id=event_id)
                    except ProtocolError as exc:
                        # The firmware clears its queue on selection loss.
                        if str(exc) != "No matching G-code event":
                            raise
                if event_task is None and self._can_move(assignment) and now >= next_event:
                    pending = (await request("gcode_next"))["event"]
                    if pending is not None:
                        event_task = asyncio.create_task(self._forward_event(assignment, pending, setup))
                    elif setup is not None and now >= setup.until:
                        await self._finish_setup(setup)
                        setup = None
                    next_event = now + (0.1 if setup is not None else 0.5)
                if diagnostics and status and now >= next_log and actions.empty() and config_requests.empty():
                    next_log = now + 2.0
                    try:
                        since = self._feeder_logs.cursor(hardware_id, status.get("uptime"))
                        reply = await request("log", since=since)
                        cursor, lines = reply.get("next"), reply.get("lines")
                        if (type(cursor) is not int or not isinstance(lines, list)
                                or not 0 <= len(lines) <= cursor <= 0xFFFFFFFF
                                or not all(isinstance(line, str) for line in lines)):
                            raise ProtocolError("Malformed feeder log response.")
                        self._feeder_logs.receive(hardware_id, cursor, lines)
                        if len(lines) == 10:
                            next_log = now + 0.25
                    except ProtocolError as exc:
                        next_log = now + 10.0
                        LOGGER.debug("Could not collect feeder log %s: %s", hardware_id, exc)
                await asyncio.sleep(0.1)
        finally:
            peer.close()
            if event_task is not None:
                event_task.cancel()
                await asyncio.gather(event_task, return_exceptions=True)
            if setup is not None:
                await self._finish_setup(setup)
        return False

    def _watch_runout(self, assignment: FeederAssignment) -> bool:
        return (
            self._assignments().pause_on_runout.get(assignment.hardware_id, False)
            and self._find(assignment.hardware_id) == assignment
            and self._can_move(assignment)
            and self._printer.objects.get("print_stats", {}).get("state") == "printing"
        )

    def _observe_inlet(self, assignment: FeederAssignment, status: dict, previous: bool | None) -> bool | None:
        inlet = status.get("in1")
        if ("runout_event" in status or not self._watch_runout(assignment)
                or status.get("macro_link_motion_locked") is not False):
            return None
        if type(inlet) not in (bool, int) or inlet not in (0, 1):
            return None
        if previous is True and inlet == 0 and (self._runout_task is None or self._runout_task.done()):
            self._runout_task = asyncio.create_task(self._pause_on_runout(assignment))
        return bool(inlet)

    def _schedule_fault_work(self, coroutine) -> None:
        task = asyncio.create_task(coroutine)
        self._fault_tasks.add(task)
        task.add_done_callback(self._fault_tasks.discard)

    async def _fault_command(self, script: str) -> None:
        try:
            await self._printer.run_gcode(script)
        except PrinterCommandError as exc:
            LOGGER.warning("Feeder notification or fault command failed: %s", exc)

    def _handle_runout(self, assignment: FeederAssignment) -> None:
        self._schedule_fault_work(self._fault_command(
            f'PBF_NOTIFY TYPE=INFO SHORT="RUNOUT" MSG="Filament cleared IN1 on {assignment.name}."'
        ))
        if self._watch_runout(assignment) and (self._runout_task is None or self._runout_task.done()):
            self._runout_task = asyncio.create_task(self._pause_on_runout(assignment))

    def _check_hub_fault(self, assignment: FeederAssignment, status: dict) -> None:
        hardware_id = assignment.hardware_id
        hub = status.get("hub") or {}
        blocked = status.get("in2") in (False, 0) and hub.get("main") is True
        if not blocked:
            if status.get("in2") in (True, 1) or hub.get("main") is False:
                self._hub_fault_reported.discard(hardware_id)
            return
        if (hardware_id not in self._hub_fault_reported and self._can_move(assignment)
                and status.get("macro_link_motion_locked") is False
                and self._printer.objects.get("print_stats", {}).get("state") in {"printing", "paused"}):
            self._hub_fault_reported.add(hardware_id)
            self._schedule_fault_work(self._fault_command(
                f"PBF_PAUSE REASON=HUB_FAULT SOURCE={assignment.name}"
            ))

    async def simulate_runout(self, hardware_id: str, stop: str) -> None:
        assignment = self._find(hardware_id)
        status = self._sessions.telemetry(hardware_id)
        objects = self._printer.objects
        if (assignment is None or not self._can_move(assignment)
                or status.get("macro_link_motion_locked") is not False
                or objects.get("print_stats", {}).get("state") != "printing"):
            raise ProtocolError("Select an active, connected feeder during a print.")
        if ("gcode_macro _PBF_FAULT" not in objects
                or not self._supports(hardware_id, "runout_control_supported")):
            raise ProtocolError("Update the Klipper macros and feeder firmware to simulate runout.")
        if (objects.get("gcode_macro _PBF_PATH", {}).get("kind")
                or objects["gcode_macro _PBF_FAULT"].get("code")
                or (self._runout_task is not None and not self._runout_task.done())):
            raise ProtocolError("A feeder operation or fault is already active.")
        hub = status.get("hub") or {}
        if (stop == "HUB" and not isinstance(hub.get("main"), bool)
                or status.get("hub_expected") and not isinstance(hub.get("main"), bool)):
            raise ProtocolError("No live Hub Main reading. Check the hub before starting the test.")
        self._runout_task = asyncio.create_task(self._run_simulation(assignment, stop))

    async def _run_simulation(self, assignment: FeederAssignment, stop: str) -> None:
        hardware_id = assignment.hardware_id
        hold = asyncio.get_running_loop().create_future()
        self._paused_hold_seen.discard(hardware_id)
        self._refill_hold[hardware_id] = hold
        pause = asyncio.create_task(self._printer.run_gcode("PAUSE"))
        try:
            await asyncio.gather(pause, asyncio.wait_for(hold, 5))
            if not self._can_move(assignment) or self._sessions.telemetry(hardware_id).get("macro_link_motion_locked") is not False:
                raise ProtocolError("Feeder selection changed before the hold was confirmed.")
            await self._printer.run_gcode(
                f"PBF_PAUSE REASON=RUNOUT SOURCE={assignment.name} SIMULATE=1 STOP={stop}"
            )
        except (asyncio.TimeoutError, PrinterCommandError, ProtocolError) as exc:
            LOGGER.warning("Simulated runout for %s failed: %s", assignment.name, exc)
            await self._fault_command(f"PBF_PAUSE REASON=LINK_FAULT SOURCE={assignment.name}")
        finally:
            if not pause.done():
                pause.cancel()
            await asyncio.gather(pause, return_exceptions=True)
            if not hold.done():
                hold.cancel()

    async def _pause_on_runout(self, assignment: FeederAssignment) -> None:
        if not self._watch_runout(assignment):
            return
        try:
            await self._printer.run_gcode(f"PBF_PAUSE REASON=RUNOUT SOURCE={assignment.name}")
        except PrinterCommandError as exc:
            LOGGER.warning("PBF_PAUSE for %s runout failed: %s", assignment.name, exc)

    async def _finish_setup(self, setup: SetupTest) -> None:
        # Restore the printer if a disconnect prevented firmware cleanup.
        if not self._printer_idle():
            return
        try:
            if setup.heated:
                await self._printer.run_gcode(f"M104 S{setup.original_target}")
            if setup.anchored:
                await self._printer.run_gcode("SET_STEPPER_ENABLE STEPPER=extruder ENABLE=0")
        except PrinterCommandError as exc:
            LOGGER.warning("Could not restore printer after USB setup test: %s", exc)

    async def _setup_gcode(self, script: str, setup: SetupTest) -> bool:
        if not self._printer_idle():
            return False
        if script == "SET_STEPPER_ENABLE STEPPER=extruder ENABLE=1":
            setup.anchored = True
        elif script == "SET_STEPPER_ENABLE STEPPER=extruder ENABLE=0":
            await self._printer.run_gcode(script)
            setup.anchored = False
            return True
        elif script == f"M104 S{setup.original_target}":
            await self._printer.run_gcode(script)
            setup.heated = False
            return True
        elif script == f"M104 S{setup.temperature}":
            setup.heated = True
        else:
            extrusion = re.fullmatch(r"M83\nG1 E([0-9]{1,2}) F300\nM400", script)
            if extrusion is None:
                return False
            distance = int(extrusion[1])
            if distance != 2 and not 20 <= distance <= 73:
                return False
            full_moves, remainder = divmod(distance, 25)
            moves = ["G1 E25 F300"] * full_moves
            if remainder:
                moves.append(f"G1 E{remainder} F300")
            script = "\n".join([
                "SAVE_GCODE_STATE NAME=pbf_usb_test", "M83", *moves, "M400",
                "RESTORE_GCODE_STATE NAME=pbf_usb_test",
            ])
        await self._printer.run_gcode(script)
        return True

    async def _forward_event(self, assignment, event: dict, setup: SetupTest | None = None) -> int:
        event_id, script = event["id"], event["script"]
        if not self._can_move(assignment):
            return event_id
        try:
            if script == "PAUSE":
                if self._printer.objects.get("print_stats", {}).get("state") == "printing":
                    await self._printer.run_gcode(script)
            elif script in PRINTER_FILAMENT_ALARMS:
                await self._printer.run_gcode(f"{script} SOURCE={assignment.name}")
            elif script.startswith("M117 $MR$:") and not any(c in script for c in "\r\n"):
                await self._printer.run_gcode(script)
            elif setup is None or not await self._setup_gcode(script, setup):
                LOGGER.warning("Ignored unexpected USB G-code from %s", assignment.name)
        except PrinterCommandError as exc:
            # A lost reply may follow execution. Acknowledge it without resending.
            LOGGER.warning("USB feeder %s alarm command: %s", assignment.name, exc)
        return event_id

    async def _run_settings(self, assignment, settings, request, command: FeederRequest) -> None:
        if self._find(assignment.hardware_id) != assignment:
            command.result.set_exception(ProtocolError("Feeder assignment changed"))
            return
        try:
            if command.operation == "set_settings":
                keys = command.fields["settings"].keys()
                if NETWORK_KEYS.intersection(keys) and not settings.get("network_settings"):
                    raise ProtocolError("Update the feeder firmware to edit network credentials over USB.")
                if HOTSPOT_KEYS.intersection(keys) and "hotspot_password_set" not in settings:
                    raise ProtocolError("Update the feeder firmware to edit hotspot and Wi-Fi controls over USB.")
            response = await request(command.operation, **command.fields)
            updated = response["settings"]
            if not isinstance(updated, dict):
                raise KeyError("settings")
        except ProtocolError as exc:
            if not command.result.done():
                command.result.set_exception(exc)
            return
        except (OSError, KeyError, asyncio.CancelledError):
            if not command.result.done():
                command.result.set_exception(ProtocolError("Feeder settings could not be confirmed. Reconnect and reload."))
            raise
        settings.clear()
        settings.update(updated)
        if not command.result.done():
            command.result.set_result(updated)

    async def _run_restart(self, assignment, request, command: FeederRequest) -> bool:
        try:
            if self._find(assignment.hardware_id) != assignment:
                raise ProtocolError("Feeder assignment changed.")
            recover = self._paused_fault_recovery(assignment)
            if not self._printer.ready() or not (self._printer_idle() or recover):
                raise ProtocolError("Wait until the printer is idle before restarting the feeder.")
            receipt = await request("restart", fault_recovery=True) if recover else await request("restart")
            if receipt.get("restarting") is not True:
                raise ProtocolError("Feeder did not confirm the restart.")
        except ProtocolError as exc:
            if not command.result.done():
                command.result.set_exception(exc)
            return False
        except (OSError, asyncio.CancelledError):
            if not command.result.done():
                command.result.set_exception(ProtocolError("Restart could not be confirmed. Check the feeder before retrying."))
            raise
        if not command.result.done():
            command.result.set_result({"restarting": True})
        return True

    async def _run_action(self, assignment, request, command: FeederRequest) -> bool:
        action = command.fields["action"]
        if self._find(assignment.hardware_id) != assignment or (
            action not in UNSELECTED_ACTIONS and not self._can_move(assignment)
        ):
            command.result.set_exception(ProtocolError("Feeder assignment or selection changed"))
            return False
        if command.idle_only and not self._printer_idle():
            command.result.set_exception(ProtocolError("The printer is no longer idle."))
            return False
        if action in {"stage", "ready", "standby"} and not self._printer_idle() and (
            self._printer.objects.get("print_stats", {}).get("state") != "paused"
        ):
            command.result.set_exception(ProtocolError("Wait for an idle or paused printer."))
            return False
        try:
            receipt = await request("action", **command.fields)
            if type(receipt.get("accepted")) is not bool or not isinstance(receipt.get("reason"), str):
                raise ProtocolError("Malformed action receipt")
        except (OSError, ProtocolError, asyncio.CancelledError):
            if not command.result.done():
                command.result.set_exception(ProtocolError("Command outcome unknown. Check feeder status before retrying"))
            raise
        if not command.result.done():
            command.result.set_result({"accepted": receipt["accepted"], "reason": receipt["reason"]})
        return receipt["accepted"]
