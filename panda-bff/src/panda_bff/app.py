import asyncio
import os
from contextlib import AsyncExitStack, asynccontextmanager
from importlib.metadata import PackageNotFoundError, version
from pathlib import Path
from typing import Annotated, Literal
from urllib.parse import urlsplit

from fastapi import FastAPI, HTTPException
from fastapi.responses import FileResponse
from pydantic import BaseModel, Field, StrictBool, ValidationError
from fastapi.staticfiles import StaticFiles
from starlette.middleware.trustedhost import TrustedHostMiddleware

from .config import FeederAssignment, FeederLogSettings, FeederName, HardwareId, HostConfig, load_config, save_config
from .control import local_control
from .feeder_logs import FeederLogs
from .feeder_settings import ALT_SETTING_GROUPS, SETTING_GROUPS, validate_settings, visible_settings
from .feeders import FeederSessions
from .feedback import publish_status
from .moonraker import MoonrakerMonitor
from .usb import DISTANCE_ACTIONS, ProtocolError, UsbFeederService

UI = Path(__file__).with_name("ui")
try:
    HOST_VERSION = version("panda-bff")
except PackageNotFoundError:
    HOST_VERSION = "unknown"


@asynccontextmanager
async def lifespan(app: FastAPI):
    url = os.getenv("PANDA_BFF_MOONRAKER_URL")
    if url:
        endpoint = urlsplit(url)
        if endpoint.scheme not in {"ws", "wss"} or not endpoint.hostname:
            raise ValueError("PANDA_BFF_MOONRAKER_URL must be a ws:// or wss:// URL.")
    app.state.config_path = Path(os.getenv("PANDA_BFF_CONFIG", "data/host.json"))
    app.state.config = load_config(app.state.config_path)
    app.state.config_lock = asyncio.Lock()
    app.state.feeders = FeederSessions()
    app.state.feeder_logs = FeederLogs(app.state.config_path.parent / "logs", lambda: app.state.config)
    app.state.usb = None
    app.state.moonraker = MoonrakerMonitor(url, os.getenv("PANDA_BFF_MOONRAKER_API_KEY"))
    tasks = [asyncio.create_task(app.state.moonraker.run())]
    try:
        async with AsyncExitStack() as stack:
            if os.getenv("PANDA_BFF_USB_ENABLED") == "1":
                usb = UsbFeederService(lambda: app.state.config, app.state.feeders, app.state.moonraker, app.state.feeder_logs)
                app.state.usb = usb
                tasks.append(asyncio.create_task(usb.run()))
                tasks.append(asyncio.create_task(app.state.feeder_logs.archive()))
                klipper_socket = os.getenv("PANDA_BFF_KLIPPER_SOCKET")
                tasks.append(asyncio.create_task(
                    publish_status(
                        app.state.moonraker, app.state.feeders, lambda: app.state.config,
                        klipper_socket=Path(klipper_socket).expanduser() if klipper_socket else None,
                    )
                ))
                socket_path = os.getenv("PANDA_BFF_CONTROL_SOCKET")
                if socket_path:
                    await stack.enter_async_context(local_control(Path(socket_path), usb))
            yield
    finally:
        for task in tasks:
            task.cancel()
        await asyncio.gather(*tasks, return_exceptions=True)


app = FastAPI(title="Panda-BFF", lifespan=lifespan)
configured_hosts = [
    host.strip()
    for host in os.getenv("PANDA_BFF_ALLOWED_HOSTS", "").split(",")
    if host.strip()
]
app.add_middleware(
    TrustedHostMiddleware, allowed_hosts=["localhost", "127.0.0.1", *configured_hosts]
)
app.mount("/assets", StaticFiles(directory=UI), name="assets")


@app.get("/", include_in_schema=False)
async def dashboard():
    return FileResponse(UI / "index.html")


@app.get("/api/state")
async def state():
    return {
        "host_version": HOST_VERSION,
        "printer": app.state.moonraker.snapshot(),
        "feeders": app.state.feeders.snapshot(app.state.config),
        "usb": {
            "enabled": app.state.usb is not None,
            "discovered": app.state.usb.discovered() if app.state.usb is not None else [],
        },
    }


async def persist(config: HostConfig) -> list[dict]:
    previous = app.state.config
    next_feeders = {feeder.hardware_id: feeder for feeder in config.feeders}
    usb = app.state.usb
    if usb is not None:
        selected = app.state.moonraker.selected_name()
        for feeder in app.state.feeders.snapshot(previous):
            hardware_id = feeder["hardware_id"]
            entry = next_feeders.get(hardware_id)
            changed = entry is None or not entry.enabled or entry.name != feeder["name"]
            telemetry = feeder["telemetry"] or {}
            if feeder["enabled"] and changed and (
                selected == feeder["name"] or usb.owns_selection(hardware_id) or telemetry.get("moving")
            ):
                raise HTTPException(status_code=409, detail="Stop and deselect this feeder before changing its assignment.")
    try:
        await asyncio.to_thread(save_config, app.state.config_path, config)
    except OSError as exc:
        raise HTTPException(status_code=500, detail="Host settings could not be saved.") from exc
    app.state.config = config
    return app.state.feeders.snapshot(config)


def usb_service() -> UsbFeederService:
    if app.state.usb is None:
        raise HTTPException(status_code=503, detail="USB discovery is disabled on this host.")
    return app.state.usb


@app.post("/api/usb/scan")
async def scan_usb():
    return {"discovered": await usb_service().scan()}


@app.put("/api/feeders")
async def replace_assignments(config: HostConfig):
    async with app.state.config_lock:
        existing = {feeder.hardware_id: feeder.enabled for feeder in app.state.config.feeders}
        feeders = [
            feeder if "enabled" in feeder.model_fields_set else
            feeder.model_copy(update={"enabled": existing.get(feeder.hardware_id, False)})
            for feeder in config.feeders
        ]
        return await persist(app.state.config.with_feeders(feeders))


class FeederOrder(BaseModel):
    hardware_ids: list[HardwareId] = Field(max_length=20)


@app.put("/api/feeders/order")
async def reorder_feeders(order: FeederOrder):
    async with app.state.config_lock:
        config = app.state.config
        assignments = {feeder.hardware_id: feeder for feeder in config.feeders}
        if len(order.hardware_ids) != len(assignments) or set(order.hardware_ids) != set(assignments):
            raise HTTPException(status_code=409, detail="Feeder assignments changed. Refresh and try again.")
        feeders = tuple(assignments[hardware_id] for hardware_id in order.hardware_ids)
        if feeders != config.feeders:
            await persist(config.model_copy(update={"feeders": feeders}))
        return order


class AssignmentName(BaseModel):
    name: FeederName


@app.put("/api/feeders/{hardware_id}/assignment")
async def assign_feeder(hardware_id: str, assignment: AssignmentName):
    usb = usb_service()
    async with app.state.config_lock:
        feeders = list(app.state.config.feeders)
        known = any(entry.hardware_id == hardware_id for entry in feeders)
        if not known and not any(entry["hardware_id"] == hardware_id for entry in usb.discovered()):
            raise HTTPException(status_code=404, detail="Scan for this feeder before assigning it.")
        feeder = FeederAssignment(hardware_id=hardware_id, name=assignment.name)
        for position, entry in enumerate(feeders):
            if entry.hardware_id == hardware_id:
                feeders[position] = entry.model_copy(update={"name": assignment.name})
                break
        else:
            feeders.append(feeder)
        try:
            updated = app.state.config.with_feeders(feeders)
        except ValidationError as exc:
            raise HTTPException(status_code=422, detail="Use a unique feeder name and assign up to 20 feeders.") from exc
        return await persist(updated)


class AssignmentEnabled(BaseModel):
    enabled: StrictBool


@app.patch("/api/feeders/{hardware_id}/assignment")
async def set_feeder_enabled(hardware_id: str, update: AssignmentEnabled):
    async with app.state.config_lock:
        feeders = list(app.state.config.feeders)
        for position, feeder in enumerate(feeders):
            if feeder.hardware_id == hardware_id:
                feeders[position] = feeder.model_copy(update={"enabled": update.enabled})
                return await persist(app.state.config.with_feeders(feeders))
        raise HTTPException(status_code=404, detail="Name this feeder before enabling it.")


class FeederRunoutSettings(BaseModel):
    pause_on_runout: StrictBool


class SimulatedRunout(BaseModel):
    stop: Literal["HUB", "IN2"]


@app.post("/api/feeders/{hardware_id}/simulate-runout", status_code=202)
async def simulate_feeder_runout(hardware_id: str, test: SimulatedRunout):
    try:
        await usb_service().simulate_runout(hardware_id, test.stop)
    except ProtocolError as exc:
        raise HTTPException(status_code=409, detail=str(exc)) from exc
    return {"accepted": True}


@app.patch("/api/feeders/{hardware_id}/runout")
async def update_feeder_runout(hardware_id: str, update: FeederRunoutSettings):
    async with app.state.config_lock:
        config = app.state.config
        if not any(feeder.hardware_id == hardware_id for feeder in config.feeders):
            raise HTTPException(status_code=404, detail="Name this feeder before configuring runout.")
        settings = dict(config.pause_on_runout)
        if update.pause_on_runout:
            settings[hardware_id] = True
        else:
            settings.pop(hardware_id, None)
        await persist(config.model_copy(update={"pause_on_runout": settings}))
        return update


@app.delete("/api/feeders/{hardware_id}/assignment")
async def remove_feeder(hardware_id: str):
    async with app.state.config_lock:
        feeders = [entry for entry in app.state.config.feeders if entry.hardware_id != hardware_id]
        return await persist(app.state.config.with_feeders(feeders))


class UsbHubSource(BaseModel):
    source: HardwareId | None


@app.patch("/api/feeders/{hardware_id}/usb-hub")
async def update_usb_hub(hardware_id: str, update: UsbHubSource):
    async with app.state.config_lock:
        config = app.state.config
        assigned = {feeder.hardware_id for feeder in config.feeders}
        if hardware_id not in assigned:
            raise HTTPException(status_code=404, detail="Name this feeder before configuring a USB hub.")
        feeder = next(entry for entry in app.state.feeders.snapshot(config) if entry["hardware_id"] == hardware_id)
        if (feeder["telemetry"] or {}).get("moving") or (
            app.state.moonraker.selected_name() == feeder["name"]
            and app.state.moonraker.objects.get("print_stats", {}).get("state") in {"printing", "paused"}
        ):
            raise HTTPException(status_code=409, detail="Stop feeder motion and finish the print before changing its hub source.")
        sources = dict(config.usb_hub_sources)
        if update.source is None:
            sources.pop(hardware_id, None)
        elif update.source == hardware_id or update.source not in assigned:
            raise HTTPException(status_code=422, detail="Choose a different assigned feeder as the USB hub source.")
        else:
            sources[hardware_id] = update.source
        await persist(config.model_copy(update={"usb_hub_sources": sources}))
        return update


class HandoffFeeder(BaseModel):
    target: HardwareId | None


@app.patch("/api/feeders/{hardware_id}/handoff")
async def update_handoff_feeder(hardware_id: str, update: HandoffFeeder):
    async with app.state.config_lock:
        config = app.state.config
        assigned = {feeder.hardware_id for feeder in config.feeders}
        if hardware_id not in assigned:
            raise HTTPException(status_code=404, detail="Name this feeder before configuring a handoff.")
        targets = dict(config.handoff_feeders)
        if update.target is None:
            targets.pop(hardware_id, None)
        else:
            usb = app.state.usb
            discovered = {feeder["hardware_id"] for feeder in usb.discovered()} if usb else set()
            if update.target == hardware_id or update.target not in assigned | discovered:
                raise HTTPException(status_code=422, detail="Choose a different discovered feeder for handoff.")
            targets[hardware_id] = update.target
        await persist(config.model_copy(update={"handoff_feeders": targets}))
        return update


@app.get("/api/feeder-settings")
async def settings_catalog(view: str = "classic"):
    return ALT_SETTING_GROUPS if view == "alt" else SETTING_GROUPS


async def exchange_settings(hardware_id: str, changes: dict | None = None) -> dict:
    try:
        return visible_settings(await usb_service().settings(hardware_id, changes))
    except ProtocolError as exc:
        raise HTTPException(status_code=409, detail=str(exc)) from exc


@app.get("/api/feeders/{hardware_id}/settings")
async def get_feeder_settings(hardware_id: str):
    return await exchange_settings(hardware_id)


@app.patch("/api/feeders/{hardware_id}/settings")
async def save_feeder_settings(hardware_id: str, changes: dict):
    try:
        validate_settings(changes)
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc
    return await exchange_settings(hardware_id, changes)


@app.get("/api/feeders/{hardware_id}/log")
async def feeder_log(hardware_id: str):
    require_log_feeder(hardware_id)
    return app.state.feeder_logs.snapshot(hardware_id)


def require_log_feeder(hardware_id: str) -> None:
    if not any(feeder.hardware_id == hardware_id for feeder in app.state.config.feeders):
        raise HTTPException(status_code=404, detail="Name this feeder before configuring its log.")


@app.patch("/api/feeders/{hardware_id}/log")
async def update_feeder_log(hardware_id: str, settings: FeederLogSettings):
    async with app.state.config_lock:
        require_log_feeder(hardware_id)
        config = app.state.config
        updated = {**config.feeder_logs, hardware_id: settings}
        await persist(config.model_copy(update={"feeder_logs": updated}))
    return app.state.feeder_logs.snapshot(hardware_id)


@app.delete("/api/feeders/{hardware_id}/log")
async def clear_feeder_log(hardware_id: str):
    require_log_feeder(hardware_id)
    app.state.feeder_logs.clear(hardware_id)
    return app.state.feeder_logs.snapshot(hardware_id)

class DashboardAction(BaseModel):
    action: str
    mm: Annotated[int, Field(strict=True, ge=1, le=10000)] | None = None


@app.post("/api/feeders/{hardware_id}/action")
async def dashboard_action(hardware_id: str, command: DashboardAction):
    if (command.action in DISTANCE_ACTIONS) != (command.mm is not None):
        raise HTTPException(status_code=422, detail="Specify a distance only for Load or Unload.")
    try:
        return await usb_service().dashboard_action(hardware_id, command.action, command.mm)
    except ProtocolError as exc:
        raise HTTPException(status_code=409, detail=str(exc)) from exc


class RestartFeeder(BaseModel):
    wait_for_session: StrictBool = False


@app.post("/api/feeders/{hardware_id}/restart")
async def restart_feeder(hardware_id: str, command: RestartFeeder):
    try:
        return await usb_service().restart(hardware_id, command.wait_for_session)
    except ProtocolError as exc:
        raise HTTPException(status_code=409, detail=str(exc)) from exc
