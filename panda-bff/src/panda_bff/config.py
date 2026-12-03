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


class HostConfig(BaseModel):
    model_config = ConfigDict(extra="forbid", frozen=True)

    feeders: tuple[FeederAssignment, ...] = Field(default=(), max_length=20)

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
        return HostConfig.model_validate_json(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        return HostConfig()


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
