from collections.abc import AsyncIterator, Callable
from contextlib import asynccontextmanager
from typing import Any

from .config import HostConfig

Telemetry = dict[str, Any]


class FeederSessions:
    """Track independently verified USB sessions by immutable hardware ID."""

    def __init__(self):
        self._live: dict[str, Telemetry] = {}

    def snapshot(self, config: HostConfig) -> list[dict]:
        return [
            {
                "name": feeder.name,
                "hardware_id": feeder.hardware_id,
                "connected": feeder.hardware_id in self._live,
                "telemetry": self._live.get(feeder.hardware_id),
            }
            for feeder in config.feeders
        ]

    @asynccontextmanager
    async def verified_session(self, hardware_id: str) -> AsyncIterator[Callable[[Telemetry], None]]:
        """Enter after the serial worker verifies identity. Exit on disconnect or heartbeat loss."""
        if hardware_id in self._live:
            raise ValueError(f"Hardware ID already has a USB session: {hardware_id}")
        telemetry: Telemetry = {}
        self._live[hardware_id] = telemetry

        def replace_telemetry(update: Telemetry) -> None:
            if self._live.get(hardware_id) is telemetry:
                telemetry.clear()
                telemetry.update(update)

        try:
            yield replace_telemetry
        finally:
            self._live.pop(hardware_id, None)
