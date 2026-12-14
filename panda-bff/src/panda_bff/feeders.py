from collections.abc import AsyncIterator, Callable
from contextlib import asynccontextmanager
from time import monotonic
from typing import Any

from .config import HostConfig

Telemetry = dict[str, Any]


class FeederSessions:
    """Track independently verified USB sessions by immutable hardware ID."""

    def __init__(self):
        self._live: dict[str, Telemetry] = {}
        self._updated: dict[str, float] = {}
        self._identity: dict[str, tuple[int | None, int | None]] = {}

    def snapshot(self, config: HostConfig) -> list[dict]:
        return [
            {
                "name": feeder.name,
                "hardware_id": feeder.hardware_id,
                "enabled": feeder.enabled,
                "pause_on_runout": config.pause_on_runout.get(feeder.hardware_id, False),
                "usb_hub_source": config.usb_hub_sources.get(feeder.hardware_id),
                "handoff_hardware_id": config.handoff_feeders.get(feeder.hardware_id),
                "connected": feeder.enabled and feeder.hardware_id in self._live,
                "telemetry": self._live.get(feeder.hardware_id) if feeder.enabled else None,
            }
            for feeder in config.feeders
        ]

    def shared_hub(self, recipient: str, source: str | None = None) -> dict | None:
        now = monotonic()
        hubs = [
            state.get("hub")
            for hardware_id, state in self._live.items()
            if hardware_id != recipient and state.get("hub_connected") is True
            and (source is None or hardware_id == source)
            and now - self._updated.get(hardware_id, 0) < 1.25
        ]
        return hubs[0] if len(hubs) == 1 else None

    def telemetry(self, hardware_id: str) -> Telemetry:
        return self._live.get(hardware_id, {})

    def recovery_identity(self, hardware_id: str) -> tuple[int | None, int | None]:
        return self._identity.get(hardware_id, (None, None))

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
                self._identity[hardware_id] = (update.get("boot_id"), update.get("manual_buffer_reset"))
                self._updated[hardware_id] = monotonic()

        try:
            yield replace_telemetry
        finally:
            self._live.pop(hardware_id, None)
            self._updated.pop(hardware_id, None)
