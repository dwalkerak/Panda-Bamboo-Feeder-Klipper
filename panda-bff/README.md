# Panda-BFF host

A Python 3.10+ service for running Panda - Bamboo Force Feeder on a Klipper Linux host. The dashboard shows Moonraker status and manages name-to-hardware-ID assignments for up to 20 feeders. Assignments are saved to JSON and loaded when the service starts.

## Run locally

From the panda-bff directory on Linux:

~~~sh
python3 -m venv .venv
.venv/bin/python -m pip install -e .
.venv/bin/python -m uvicorn panda_bff.app:app --host 127.0.0.1 --port 8080
~~~

On Windows PowerShell:

~~~powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -e .
.\.venv\Scripts\python.exe -m uvicorn panda_bff.app:app --host 127.0.0.1 --port 8080
~~~

Open <http://127.0.0.1:8080>. Keep a single Uvicorn worker so the host has one in-memory state and one Moonraker subscription. To open the dashboard from another machine while it runs on the printer host, use an SSH tunnel such as ssh -L 8080:127.0.0.1:8080 user@printer-host.

| Environment variable | Purpose |
| --- | --- |
| PANDA_BFF_MOONRAKER_URL | Full WebSocket URL, for example ws://127.0.0.1:7125/websocket. Leave unset to run without Moonraker. |
| PANDA_BFF_MOONRAKER_API_KEY | Optional Moonraker API key for the WebSocket handshake. |
| PANDA_BFF_CONFIG | Host assignment file path. Defaults to data/host.json relative to the working directory. The file is created on the first save. |

## Host and firmware

The Moonraker monitor subscribes to Klipper and print state once and reconnects automatically. Each future serial worker gets its own verified session and publishes snapshots keyed by hardware ID. Disconnecting a session clears only that feeder's live data.

USB discovery, the firmware handshake and heartbeat, feeder settings over USB, and routing motion or selected telemetry through Klipper still require the wire protocol. Moving a feeder and temporarily disabling its Wi-Fi will require a verified live session. The dashboard currently edits host assignments only.
