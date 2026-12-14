"""One bounded manual calibration step using the installed Panda-BFF host."""

import argparse
import asyncio
import json
import math
import time
from pathlib import Path
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen

from panda_bff.control import send_command

IDLE_STATES = {"standby", "complete", "cancelled"}
MIN_STEP = 0.5
MAX_STEP = 2.0
MAX_HOME_PUSH = 5.0
POSITION_TOLERANCE = 0.25
STATUS_INTERVAL = 0.6


def request_json(base, path, data=None):
    request = Request(base.rstrip("/") + path)
    if data is not None:
        request = Request(
            request.full_url, json.dumps(data).encode(),
            {"Content-Type": "application/json"}, method="POST",
        )
    with urlopen(request, timeout=5) as response:
        return json.load(response)


def read_snapshot(args):
    status = request_json(args.host, "/api/state")
    feeder = next((item for item in status["feeders"] if item["name"] == args.feeder), None)
    if feeder is None or not feeder["connected"] or not feeder["telemetry"]:
        raise ValueError(f"USB feeder {args.feeder} is not connected.")
    return feeder["telemetry"], status["printer"]


def extruder_position(printer):
    position = printer["objects"].get("motion_report", {}).get("live_position", [])
    if len(position) < 4 or not math.isfinite(position[3]):
        raise ValueError("Klipper live extruder position is unavailable.")
    return float(position[3])


def check_step(args, snapshot, *, before_move):
    telemetry, printer = snapshot
    objects = printer["objects"]
    if (printer["connection"] != "connected" or objects.get("webhooks", {}).get("state") != "ready"
            or objects.get("print_stats", {}).get("state") not in IDLE_STATES):
        raise ValueError("Klipper must be ready with no active or paused print.")
    if (objects.get("gcode_macro _PBF_STATUS", {}).get("selected") != args.feeder
            or telemetry.get("macro_link_motion_locked") is not False):
        raise ValueError(f"Select {args.feeder} in Klipper before moving filament.")
    if (telemetry["state"] != "STAGED" or not telemetry["in2"] or not telemetry["driver"]
            or telemetry["moving"] or telemetry.get("test") or telemetry.get("alarm")):
        raise ValueError("The feeder must be idle in STAGED with filament at the gear and motor power.")
    if abs(objects.get("motion_report", {}).get("live_extruder_velocity", 0)) > 0.1:
        raise ValueError("Wait for the printer extruder to stop.")
    extruder_position(printer)
    if not before_move:
        return
    if telemetry["buf_rest"] and (args.test == "extruder" or args.mm < 0):
        raise ValueError("The carriage is home. Park it before drawing, or stop retracting.")
    if args.test == "buffer" and args.mm > MAX_STEP and not telemetry["buf_rest"]:
        raise ValueError("Use at most 2.00 mm once the carriage leaves home.")
    if args.test == "extruder" and objects.get("extruder", {}).get("can_extrude") is not True:
        raise ValueError("Preheat the nozzle for the extruder test.")


def move_once(args):
    if args.test == "buffer":
        command = argparse.Namespace(
            socket=args.socket, action="move", mm=args.mm, selected=args.feeder,
        )
        reply = asyncio.run(send_command(command))
        if reply.get("accepted") is not True:
            raise ValueError(reply.get("reason") or "Feeder refused the step.")
        return

    script = "\n".join((
        "SAVE_GCODE_STATE NAME=pbf_manual_calibration",
        "M83", "M220 S100", "M221 S100", f"G1 E{args.mm:.2f} F120",
        "M400", "RESTORE_GCODE_STATE NAME=pbf_manual_calibration",
    ))
    reply = request_json(args.moonraker, "/printer/gcode/script", {"script": script})
    if reply.get("result") != "ok":
        raise ValueError("Moonraker did not confirm the extruder step.")


def report_step(args, before):
    before_telemetry, before_printer = before
    feeder_start = before_telemetry["pos"]
    extruder_start = extruder_position(before_printer)
    edge_start = before_telemetry["comb_edges"]
    expected_feed = args.mm if args.test == "buffer" else 0.0
    expected_draw = args.mm if args.test == "extruder" else 0.0
    # USB status is polled every half second. Allow both position readings to settle.
    for _ in range(5):
        time.sleep(STATUS_INTERVAL)
        after = read_snapshot(args)
        telemetry, printer = after
        if telemetry["moving"]:
            continue
        check_step(args, after, before_move=False)
        feeder_mm = telemetry["pos"] - feeder_start
        extruder_mm = extruder_position(printer) - extruder_start
        if (abs(feeder_mm - expected_feed) <= POSITION_TOLERANCE
                and abs(extruder_mm - expected_draw) <= POSITION_TOLERANCE):
            break
    else:
        raise ValueError("The settled positions did not match the requested step. Check the feeder before retrying.")

    edges = telemetry["comb_edges"] - edge_start
    if edges < 0:
        raise ValueError("The comb counter reset during the step. Discard this reading.")
    if args.test == "extruder" and telemetry["buf_rest"]:
        print("The carriage reached home. Exclude this step from the interior calibration.")
    print(f"{args.feeder} {args.test}: feeder {feeder_mm:+.2f} mm, extruder {extruder_mm:+.2f} mm, "
          f"comb {edge_start} -> {telemetry['comb_edges']} (+{edges}), "
          f"home {'yes' if before_telemetry['buf_rest'] else 'no'} -> "
          f"{'yes' if telemetry['buf_rest'] else 'no'}.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", required=True, help="Panda-BFF dashboard URL")
    parser.add_argument("--moonraker", default="http://127.0.0.1:7125")
    parser.add_argument("--socket", type=Path, default=Path.home() / "panda-bff/data/control.sock")
    parser.add_argument("feeder", help="Assigned feeder name")
    commands = parser.add_subparsers(dest="test", required=True)
    commands.add_parser("sample", help="Read the selected feeder sensors and positions without moving")
    commands.add_parser("buffer", help="Move only the feeder gear").add_argument(
        "mm", type=float, help="Signed 0.50 to 2.00 mm, or up to +5.00 mm from home",
    )
    commands.add_parser("extruder", help="Draw filament with the printer extruder").add_argument("mm", type=float)
    args = parser.parse_args()
    try:
        snapshot = read_snapshot(args)
        telemetry, printer = snapshot
        if args.test == "sample":
            print(f"{args.feeder}: {telemetry['state']}, feeder {telemetry['pos']:.2f} mm, "
                  f"extruder {extruder_position(printer):.2f} mm, comb {telemetry['comb_edges']}, "
                  f"home {'yes' if telemetry['buf_rest'] else 'no'}.")
            return
        max_step = MAX_HOME_PUSH if args.test == "buffer" and args.mm > 0 else MAX_STEP
        if (not math.isfinite(args.mm) or not MIN_STEP <= abs(args.mm) <= max_step
                or (args.test == "extruder" and args.mm < 0)
                or abs(args.mm - round(args.mm, 2)) > 1e-9):
            raise ValueError("Use 0.50 to 2.00 mm per step, with up to two decimals. "
                             "Buffer accepts negative moves and forward moves up to 5.00 mm from home.")
        check_step(args, snapshot, before_move=True)
        move_once(args)
        report_step(args, snapshot)
    except HTTPError as exc:
        parser.exit(1, f"Request rejected (HTTP {exc.code}). Check positions before retrying.\n")
    except (OSError, URLError, ValueError, KeyError, TypeError, TimeoutError) as exc:
        parser.exit(1, f"{exc}\n")


if __name__ == "__main__":
    main()
