"""Printer-local control via a private Unix socket."""

import argparse
import asyncio
import json
import math
import stat
from contextlib import asynccontextmanager, suppress
from pathlib import Path

from .usb import ACTIONS, ProtocolError, UsbFeederService


@asynccontextmanager
async def local_control(path: Path, feeders: UsbFeederService):
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    try:
        existing = path.lstat()
    except FileNotFoundError:
        pass
    else:
        if not stat.S_ISSOCK(existing.st_mode):
            raise RuntimeError("Control socket path already exists and is not a socket")
        try:
            _, writer = await asyncio.open_unix_connection(path)
        except ConnectionRefusedError:
            path.unlink()
        else:
            writer.close()
            await writer.wait_closed()
            raise RuntimeError("Panda-BFF control is already listening")

    async def handle(reader, writer):
        try:
            data = json.loads(await asyncio.wait_for(reader.readline(), 2))
            if not isinstance(data, dict):
                raise ValueError("Expected a command object")
            action, mm, selected = data.get("action"), data.get("mm"), data.get("selected")
            if not isinstance(action, str) or action not in ACTIONS:
                raise ValueError("Expected a supported action")
            if action == "move":
                if type(mm) not in (int, float) or not math.isfinite(mm) or not 0 < abs(mm) <= 10000:
                    raise ValueError("Specify a nonzero move distance up to 10000 mm")
            elif mm is not None:
                raise ValueError("Distance is only used for move")
            if selected is not None:
                if not isinstance(selected, str):
                    raise ValueError("Expected the selected feeder name")
                reply = await feeders.selected_action(selected, action, mm)
            else:
                name, hardware_id = data.get("name"), data.get("hardware_id")
                if not all(isinstance(value, str) for value in (name, hardware_id)):
                    raise ValueError("Expected a feeder name and hardware ID")
                reply = await feeders.action(name, hardware_id, action, mm)
        except (ValueError, TypeError, KeyError, OverflowError, TimeoutError, asyncio.TimeoutError, ProtocolError) as exc:
            reply = {"accepted": False, "reason": str(exc) or "Invalid command"}
        writer.write(json.dumps(reply).encode() + b"\n")
        try:
            await writer.drain()
        finally:
            writer.close()
            with suppress(ConnectionError):
                await writer.wait_closed()

    server = await asyncio.start_unix_server(handle, path, limit=2048, start_serving=False)
    try:
        path.chmod(0o600)
        await server.start_serving()
        yield
    finally:
        server.close()
        await server.wait_closed()
        path.unlink(missing_ok=True)


async def send_command(args) -> dict:
    reader, writer = await asyncio.open_unix_connection(args.socket)
    try:
        command = {"action": args.action, "mm": args.mm}
        if getattr(args, "selected", None) is not None:
            command["selected"] = args.selected.lower()
        else:
            command.update(name=args.name.lower(), hardware_id=args.hardware_id.lower())
        writer.write(json.dumps(command).encode() + b"\n")
        await writer.drain()
        return json.loads(await asyncio.wait_for(reader.readline(), 8))
    finally:
        writer.close()
        await writer.wait_closed()


def main() -> None:
    parser = argparse.ArgumentParser(description="Send a command through the printer-local Panda-BFF service.")
    parser.add_argument("target", metavar="TARGET", nargs="*", help="Feeder name and hardware ID")
    parser.add_argument("--selected", metavar="NAME", help="Expected current Klipper selection")
    parser.add_argument("action", choices=sorted(ACTIONS))
    parser.add_argument("--mm", type=float)
    parser.add_argument("--socket", type=Path, default=Path("data/control.sock"))
    args = parser.parse_args()
    if args.selected is not None:
        if args.target:
            parser.error("--selected cannot be combined with a feeder name and hardware ID")
    else:
        if len(args.target) != 2:
            parser.error("Provide a feeder name and hardware ID, or use --selected")
        args.name, args.hardware_id = args.target
    try:
        result = asyncio.run(send_command(args))
    except (OSError, TimeoutError, asyncio.TimeoutError, ValueError) as exc:
        parser.exit(1, f"Unable to confirm the command. Check feeder status before retrying. {exc}\n")
    print(result["reason"])
    raise SystemExit(0 if result["accepted"] else 1)


if __name__ == "__main__":
    main()
