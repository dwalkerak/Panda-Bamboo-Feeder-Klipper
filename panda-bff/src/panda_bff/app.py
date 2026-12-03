import asyncio
import os
from contextlib import asynccontextmanager, suppress
from pathlib import Path
from urllib.parse import urlsplit

from fastapi import FastAPI, HTTPException
from fastapi.responses import FileResponse
from fastapi.staticfiles import StaticFiles
from starlette.middleware.trustedhost import TrustedHostMiddleware

from .config import HostConfig, load_config, save_config
from .feeders import FeederSessions
from .moonraker import MoonrakerMonitor

UI = Path(__file__).with_name("ui")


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
    app.state.moonraker = MoonrakerMonitor(url, os.getenv("PANDA_BFF_MOONRAKER_API_KEY"))
    monitor = asyncio.create_task(app.state.moonraker.run())
    try:
        yield
    finally:
        monitor.cancel()
        with suppress(asyncio.CancelledError):
            await monitor


app = FastAPI(title="Panda-BFF", lifespan=lifespan)
app.add_middleware(TrustedHostMiddleware, allowed_hosts=["localhost", "127.0.0.1"])
app.mount("/assets", StaticFiles(directory=UI), name="assets")


@app.get("/", include_in_schema=False)
async def dashboard():
    return FileResponse(UI / "index.html")


@app.get("/api/state")
async def state():
    return {
        "printer": app.state.moonraker.snapshot(),
        "feeders": app.state.feeders.snapshot(app.state.config),
    }


@app.put("/api/feeders")
async def replace_assignments(config: HostConfig):
    async with app.state.config_lock:
        try:
            await asyncio.to_thread(save_config, app.state.config_path, config)
        except OSError as exc:
            raise HTTPException(status_code=500, detail="Feeder assignments could not be saved.") from exc
        app.state.config = config
    return app.state.feeders.snapshot(config)
