# Install BFF Host Instructions

Use this guide to install the Panda-BFF host on the Klipper printer SBC. The host runs separately from Klipper and Moonraker in **`~/panda-bff`**.

## 1. Check the printer

SSH into the printer using the account that runs Klipper. Replace the example user and address with the target printer.

~~~sh
ssh sovol@192.168.1.92
python3 --version
uname -m
id
ip -4 -brief address
ss -ltn 'sport = :8080'
curl -fsS 'http://127.0.0.1:7125/printer/objects/query?webhooks=state&print_stats=state'
~~~

Use Python **3.10 or newer**. On older Sovol images with Python 3.9, install an app-local Python 3.12 as described below. The USB serial devices are normally accessible to the `dialout` group on Debian-based SBCs. If the account needs to be added, use `sudo usermod -aG dialout "$(id -un)"` and start a new login before running the service.

The examples bind the dashboard to the LAN address on port 8080. This works alongside software bound only to `127.0.0.1:8080`, such as a webcam service. If another service listens on `0.0.0.0:8080` or on the same LAN address and port, choose a free port for Panda-BFF.

## 2. Build and transfer the host package

On the SBC, create the application folder and a private data folder.

~~~sh
mkdir -p ~/panda-bff
install -d -m 700 ~/panda-bff/data
~~~

From the repository root on the Windows computer, run the following in PowerShell. The helper is transferred in Linux line-ending format.

~~~powershell
Set-Location panda-bff
$dist = Join-Path (Get-Location).Path 'dist'
py -3 -m pip wheel --no-deps --wheel-dir $dist .
if ($LASTEXITCODE -ne 0) { throw 'Host wheel build failed.' }
$wheel = Get-ChildItem -LiteralPath $dist -Filter 'panda_bff-*.whl' |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
$target = 'sovol@192.168.1.92'
$helper = Join-Path $dist 'pbf-usb-action.sh'
$script = [IO.File]::ReadAllText((Resolve-Path 'pbf-usb-action.sh').Path)
[IO.File]::WriteAllText($helper, $script.Replace([string][char]13, ''))
scp $wheel.FullName $helper "${target}:panda-bff/"
scp bamboo_feeder.cfg "${target}:panda-bff/bamboo_feeder.usb.cfg"
scp pbf-pause-recovery.cfg "${target}:panda-bff/"
~~~

You can use a prebuilt `panda_bff-*.whl` from the desired release in place of building it. Transfer the corresponding helper and macro file from the same checkout.

## 3. Install the wheel in a private Python environment

On the SBC, start in the app directory and choose the exact wheel you uploaded. The example version can be replaced with the one you built.

~~~sh
cd ~/panda-bff
wheel=panda_bff-0.2.53-py3-none-any.whl
~~~

**SBC with Python 3.10+**

~~~sh
python3 -m venv .venv
.venv/bin/python -m pip install "./$wheel"
.venv/bin/python -m pip check
~~~

**SBC with an older system Python**

Install uv if it is missing, then provision a separate Python and install the wheel. These commands keep the runtime under the app directory. [uv installation](https://docs.astral.sh/uv/getting-started/installation/) · [Managing Python with uv](https://docs.astral.sh/uv/guides/install-python/)

~~~sh
curl -LsSf https://astral.sh/uv/install.sh | sh
export PATH="$HOME/.local/bin:$PATH"
export UV_PYTHON_INSTALL_DIR="$HOME/panda-bff/.python"
uv python install 3.12
uv venv --python 3.12 .venv
uv pip install --python .venv/bin/python "./$wheel"
uv pip check --python .venv/bin/python
~~~

With limited internet on the SBC, prepare the compatible Python runtime and dependencies on a machine with the same Linux architecture and Python version. Transfer a local wheelhouse and use `uv pip install --offline --no-index --find-links "$HOME/panda-bff/wheels" --python .venv/bin/python "./$wheel"` after the venv has been created.

Verify the package and make the macro helper executable.

~~~sh
.venv/bin/python -c 'from importlib.metadata import version; print(version("panda-bff"))'
chmod 700 pbf-usb-action.sh
~~~

## 4. Configure and start the service

Set `printer_ip` to the SBC’s LAN address. The unquoted heredocs below expand `$app`, `$printer_ip`, and `$port` when writing the files.

~~~sh
app="$HOME/panda-bff"
printer_ip=192.168.1.92
port=8080
umask 077

cat > "$app/service.env" <<EOF
PANDA_BFF_MOONRAKER_URL=ws://127.0.0.1:7125/websocket
PANDA_BFF_USB_ENABLED=1
PANDA_BFF_CONTROL_SOCKET=$app/data/control.sock
PANDA_BFF_KLIPPER_SOCKET=$HOME/printer_data/comms/klippy.sock
PANDA_BFF_ALLOWED_HOSTS=$printer_ip
PANDA_BFF_CONFIG=$app/data/host.json
EOF

cat > "$app/panda-bff.service" <<EOF
[Unit]
Description=Panda-BFF feeder host

[Service]
Type=exec
WorkingDirectory=$app
EnvironmentFile=$app/service.env
ExecStart=$app/.venv/bin/python -m uvicorn panda_bff.app:app --host $printer_ip --port $port --workers 1 --no-access-log
Restart=on-failure
RestartSec=3
NoNewPrivileges=true

[Install]
WantedBy=default.target
EOF

sudo loginctl enable-linger "$(id -un)"
systemctl --user enable --now "$app/panda-bff.service"
systemctl --user status panda-bff --no-pager
curl -fsS "http://$printer_ip:$port/api/state"
~~~

If local Moonraker requires authentication, add `PANDA_BFF_MOONRAKER_API_KEY` to the private `service.env` file and restart the user service. Use one worker so all USB sessions share one host state and one Moonraker subscription. The dashboard has no sign-in, so keep it on a trusted network.

If Klipper uses a different Unix socket, set `PANDA_BFF_KLIPPER_SOCKET` to the path passed to Klipper with its `-a` option. The account running Panda-BFF must have permission to connect. This setting keeps feeder telemetry writes out of Moonraker's console history.

## 5. Install the USB macros

The dashboard can scan without the macros. Install the macros while the printer is idle before testing Klipper control. The USB file uses Klipper’s `gcode_shell_command` extension. Check that the printer already has it installed before reloading the config.

~~~sh
test -r ~/klipper/klippy/extras/gcode_shell_command.py
~~~

If that check fails, install the G-Code Shell Command extension for the printer’s Klipper installation before continuing. Then back up the relevant config files and install the USB definitions.

~~~sh
app="$HOME/panda-bff"
config="$HOME/printer_data/config"
backup="$(mktemp -d "$app/klipper-backup.XXXXXX")"
cp -p "$config/printer.cfg" "$backup/"
if [ -e "$config/bamboo_feeder.cfg" ]; then
    cp -p "$config/bamboo_feeder.cfg" "$backup/bamboo_feeder.previous.cfg"
fi
~~~

For a fresh installation, copy the sample as `bamboo_feeder.cfg`. For an existing Wi-Fi setup, edit the current `bamboo_feeder.cfg` first. Comment out the old feeder definitions, add the USB file’s definitions, and preserve printer-specific routines you still use. Review any custom macros that call Wi-Fi-only commands such as `PBF_SET` or depend on the old Wi-Fi load/unload sequences.

~~~sh
# Fresh installation only
install -m 644 "$app/bamboo_feeder.usb.cfg" "$config/bamboo_feeder.cfg"
install -m 644 "$app/pbf-pause-recovery.cfg" "$config/pbf-pause-recovery.cfg"
~~~

Add this line to `printer.cfg` if it is missing. Keep the BFF macro definitions in `bamboo_feeder.cfg`.

~~~ini
[include bamboo_feeder.cfg]
~~~

For an existing configuration, copy `pbf-pause-recovery.cfg` beside `bamboo_feeder.cfg` and merge the pause, resume, and cancel hooks into the printer's existing macros. See [Heater targets during pause and resume](../../panda-bff/README.md#heater-targets-during-pause-and-resume).

When no print is active, send `RESTART` from the Klipper console. Confirm Klipper reports **Ready** before continuing.

## 6. Discover and verify the feeders

1. Connect the feeders to the printer SBC using USB data cables. Use `lsusb -d 1a86:` and `ls -l /dev/ttyUSB* /dev/serial/by-path/` to confirm Linux has created the ports.
2. Open the LAN dashboard on the port you chose, for example `http://192.168.1.92:8080/`. Check that Moonraker is connected and select **Scan USB**.
3. Match each discovered MAC to a feeder, enter its name, and save. New assignments start disabled. Turn on **Enabled** for the feeders this printer should control.
4. In the Klipper console, select a feeder and read back its status before trying any motion.

~~~gcode
PBF_SELECT NAME=primary
_PBF_STATUS NAME=primary
~~~

If the dashboard fails to start, inspect `journalctl --user -u panda-bff -n 50 --no-pager`. The [host README](../../panda-bff/README.md) describes the USB controls, runout behavior, and remote hub settings.
