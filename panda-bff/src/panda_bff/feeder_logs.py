import asyncio
import hashlib
import logging
import re
import time
from collections import deque
from collections.abc import Callable, Iterable
from dataclasses import dataclass, field
from datetime import date, datetime, timezone
from pathlib import Path

from .config import FeederLogSettings, HostConfig

LOGGER = logging.getLogger(__name__)
DEFAULT_SETTINGS = FeederLogSettings()


@dataclass
class FeederLog:
    cursor: int = 0
    boot_time: float | None = None
    lines: deque[str] = field(default_factory=lambda: deque(maxlen=500))


class FeederLogs:
    def __init__(self, directory: Path, config: Callable[[], HostConfig]):
        self.directory = directory
        self.config = config
        self.history: dict[str, FeederLog] = {}
        self.pending: dict[str, deque[tuple[datetime, str]]] = {}
        self.storage_errors: dict[str, str] = {}

    def settings(self, hardware_id: str) -> FeederLogSettings:
        return self.config().feeder_logs.get(hardware_id, DEFAULT_SETTINGS)

    def snapshot(self, hardware_id: str) -> dict:
        settings = self.settings(hardware_id)
        log = self.history.get(hardware_id)
        return {
            **settings.model_dump(),
            "lines": list(log.lines)[-settings.display_lines:] if log else [],
            "storage_error": self.storage_errors.get(hardware_id) if settings.retention_days else None,
        }

    def clear(self, hardware_id: str) -> None:
        if log := self.history.get(hardware_id):
            log.lines.clear()

    def cursor(self, hardware_id: str, uptime: int | None) -> int:
        log = self.history.setdefault(hardware_id, FeederLog())
        if type(uptime) is int:
            boot_time = time.monotonic() - uptime
            if log.boot_time is not None and boot_time - log.boot_time > 3:
                self._append(hardware_id, log, ["[Feeder restarted]"])
                log.cursor = 0
            log.boot_time = boot_time
        return log.cursor

    def receive(self, hardware_id: str, next_cursor: int, lines: list[str]) -> None:
        log = self.history[hardware_id]
        first = next_cursor - len(lines)
        if next_cursor < log.cursor or first < log.cursor:
            lines = ["[Feeder log cursor reset]", *lines]
        elif log.cursor and first > log.cursor:
            lines = [f"[{first - log.cursor} feeder log entries missed]", *lines]
        log.cursor = next_cursor
        if lines:
            self._append(hardware_id, log, lines)

    def _append(self, hardware_id: str, log: FeederLog, lines: list[str]) -> None:
        log.lines.extend(lines)
        if self.settings(hardware_id).retention_days:
            pending = self.pending.setdefault(hardware_id, deque(maxlen=1000))
            received_at = datetime.now(timezone.utc)
            pending.extend((received_at, line) for line in lines)

    async def archive(self) -> None:
        next_prune = 0.0
        previous_retention: dict[str, int] = {}
        while True:
            config = self.config()
            assigned = {feeder.hardware_id: feeder.name for feeder in config.feeders}
            for key in self.history.keys() - assigned.keys():
                del self.history[key]
            for key in self.storage_errors.keys() - assigned.keys():
                del self.storage_errors[key]
            retention = {key: value.retention_days for key, value in config.feeder_logs.items()
                         if key in assigned and value.retention_days}
            if time.monotonic() >= next_prune:
                prune = set(retention)
                next_prune = time.monotonic() + 3600
            else:
                prune = {key for key, days in retention.items() if previous_retention.get(key) != days}
            previous_retention = retention
            batches, self.pending = self.pending, {}
            for key in batches.keys() | prune:
                if key not in retention:
                    self.storage_errors.pop(key, None)
                    continue
                try:
                    await asyncio.to_thread(
                        self._write, key, assigned[key], batches.get(key, ()), retention[key], key in prune,
                    )
                except OSError as exc:
                    if key not in self.storage_errors:
                        LOGGER.warning("Unable to archive feeder log %s: %s", key, exc)
                    self.storage_errors[key] = "Could not write or expire the feeder log archive."
                else:
                    self.storage_errors.pop(key, None)
            await asyncio.sleep(1)

    def _write(self, key: str, name: str, entries: Iterable[tuple[datetime, str]], retention_days: int, prune: bool) -> None:
        # Firmware IDs are hexadecimal MACs. Encode other IDs before using them as paths.
        if re.fullmatch(r"(?:[0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}|[0-9a-fA-F]{12}", key):
            safe_key = key.lower().replace(":", "")
        else:
            safe_key = "id-" + hashlib.sha256(key.encode()).hexdigest()
        if entries:
            self.directory.mkdir(parents=True, exist_ok=True)
            daily: dict[date, list[str]] = {}
            for received_at, line in entries:
                daily.setdefault(received_at.date(), []).append(f"{received_at.isoformat(timespec='seconds')} {line}\n")
            for day, lines in daily.items():
                path = self.directory / f"{day.isoformat()}-{safe_key}-{name}.log"
                with path.open("a", encoding="utf-8") as archive:
                    archive.writelines(lines)
        if prune:
            today = datetime.now(timezone.utc).date()
            # Match this MAC regardless of feeder renames, including archives from older builds.
            archives = list(self.directory.glob(f"????-??-??-{safe_key}-*.log"))
            archives.extend((self.directory / safe_key).glob("????-??-??.log"))
            for path in archives:
                try:
                    day = date.fromisoformat(path.name[:10])
                except ValueError:
                    continue
                if (today - day).days >= retention_days:
                    path.unlink(missing_ok=True)
