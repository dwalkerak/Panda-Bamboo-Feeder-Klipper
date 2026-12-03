import asyncio
import json
import logging
from typing import Any

from websockets.asyncio.client import connect
from websockets.exceptions import WebSocketException

LOGGER = logging.getLogger(__name__)

SUBSCRIPTION = {
    "jsonrpc": "2.0",
    "id": 1,
    "method": "printer.objects.subscribe",
    "params": {
        "objects": {
            "webhooks": ["state", "state_message"],
            "print_stats": ["state", "filename"],
        },
    },
}


class MoonrakerMonitor:
    def __init__(self, url: str | None, api_key: str | None):
        self.url = url
        self._headers = {"X-Api-Key": api_key} if api_key else None
        self.connection = "connecting" if url else "unconfigured"
        self.objects: dict[str, dict[str, Any]] = {}

    def snapshot(self) -> dict:
        return {"connection": self.connection, "objects": self.objects}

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
                    proxy=None,
                ) as socket:
                    await socket.send(json.dumps(SUBSCRIPTION))
                    deadline = asyncio.get_running_loop().time() + 5
                    while True:
                        remaining = max(0, deadline - asyncio.get_running_loop().time())
                        reply = json.loads(await asyncio.wait_for(socket.recv(), remaining))
                        if reply.get("id") == SUBSCRIPTION["id"]:
                            break
                    if "error" in reply:
                        raise ValueError("Moonraker rejected the printer subscription")
                    self.objects = reply["result"]["status"]
                    self.connection = "connected"

                    async for message in socket:
                        notification = json.loads(message)
                        if notification.get("method") == "notify_status_update":
                            for name, fields in notification["params"][0].items():
                                self.objects.setdefault(name, {}).update(fields)
            except (
                OSError, TimeoutError, asyncio.TimeoutError, WebSocketException,
                ValueError, KeyError, TypeError, AttributeError,
            ) as exc:
                LOGGER.warning("Moonraker connection ended (%s)", type(exc).__name__)
            finally:
                self.objects = {}
                self.connection = "disconnected"

            await asyncio.sleep(3)
