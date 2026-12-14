import json
import os
import tempfile
from pathlib import Path
from typing import Annotated

from pydantic import BaseModel, ConfigDict, Field, StringConstraints, model_validator

FeederName = Annotated[
    str,
    StringConstraints(strip_whitespace=True, to_lower=True, pattern=r"^[a-zA-Z][a-zA-Z0-9_]{0,31}$"),
]
HardwareId = Annotated[
    str,
    StringConstraints(strip_whitespace=True, min_length=1, max_length=128),
]


class FeederAssignment(BaseModel):
    model_config = ConfigDict(extra="forbid", frozen=True)

    name: FeederName
    hardware_id: HardwareId
    enabled: bool = False


class FeederLogSettings(BaseModel):
    model_config = ConfigDict(extra="forbid", frozen=True)

    display_lines: int = Field(default=80, strict=True, ge=50, le=500)
    retention_days: int = Field(default=0, strict=True, ge=0)


class HostConfig(BaseModel):
    model_config = ConfigDict(extra="forbid", frozen=True)

    feeders: tuple[FeederAssignment, ...] = Field(default=(), max_length=20)
    pause_on_runout: dict[HardwareId, bool] = Field(default_factory=dict)
    usb_hub_sources: dict[HardwareId, HardwareId] = Field(default_factory=dict)
    feeder_logs: dict[HardwareId, FeederLogSettings] = Field(default_factory=dict)
    handoff_feeders: dict[HardwareId, HardwareId] = Field(default_factory=dict)

    def with_feeders(self, feeders: list[FeederAssignment]) -> "HostConfig":
        hardware_ids = {feeder.hardware_id for feeder in feeders}
        return HostConfig(
            feeders=feeders,
            pause_on_runout={
                feeder.hardware_id: self.pause_on_runout[feeder.hardware_id]
                for feeder in feeders if feeder.hardware_id in self.pause_on_runout
            },
            usb_hub_sources={
                recipient: source for recipient, source in self.usb_hub_sources.items()
                if recipient in hardware_ids and source in hardware_ids
            },
            feeder_logs={key: value for key, value in self.feeder_logs.items() if key in hardware_ids},
            handoff_feeders={key: value for key, value in self.handoff_feeders.items() if key in hardware_ids},
        )

    @model_validator(mode="after")
    def validate_assignments(self):
        names = {feeder.name for feeder in self.feeders}
        hardware_ids = {feeder.hardware_id for feeder in self.feeders}
        if len(names) != len(self.feeders):
            raise ValueError("Feeder names must be unique, regardless of case.")
        if len(hardware_ids) != len(self.feeders):
            raise ValueError("Each hardware ID can be assigned only once.")
        return self


def load_config(path: Path) -> HostConfig:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        return HostConfig()
    if isinstance(data, dict) and isinstance(data.get("feeders"), list):
        for feeder in data["feeders"]:
            if isinstance(feeder, dict):
                # Feeder assignments saved before this option were always enabled.
                feeder.setdefault("enabled", True)
    if isinstance(data, dict) and type(data.get("pause_on_runout")) is bool:
        enabled = data["pause_on_runout"]
        entries = data.get("feeders", [])
        data["pause_on_runout"] = {
            feeder["hardware_id"]: True
            for feeder in (entries if isinstance(entries, list) else [])
            if enabled and isinstance(feeder, dict) and isinstance(feeder.get("hardware_id"), str)
        }
    return HostConfig.model_validate(data)


def save_config(path: Path, config: HostConfig) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    pending = tempfile.NamedTemporaryFile(
        mode="w", encoding="utf-8", dir=path.parent, delete=False
    )
    try:
        with pending:
            json.dump(config.model_dump(), pending, indent=2)
            pending.write("\n")
            pending.flush()
            os.fsync(pending.fileno())
        os.replace(pending.name, path)
    finally:
        Path(pending.name).unlink(missing_ok=True)
