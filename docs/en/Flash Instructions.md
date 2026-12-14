# Flash Instructions

Use these instructions for the Panda-BFF ESP32-S3 feeder. Both methods write the firmware over its USB data cable at **115200 baud**. In the SSH method, the printer SBC runs the flasher and writes to the feeder attached to its USB port.

## 1. Prepare the four images

Use the four matching files from one firmware build.

| Address | File |
| --- | --- |
| `0x0` | `bootloader.bin` |
| `0x8000` | `partitions.bin` |
| `0xe000` | `boot_app0.bin` |
| `0x10000` | `firmware.bin` |

To build locally, run the following in Windows PowerShell from the repository root. The paths assume a default PlatformIO installation.

~~~powershell
$root = (Get-Location).Path
$firmware = Join-Path $root 'firmware/pbf-custom'
$build = Join-Path $firmware '.pio/build/pbf_custom'
$bundle = Join-Path $root 'flash-bundle'
$pio = Join-Path $env:USERPROFILE '.platformio/penv/Scripts/pio.exe'
$bootApp = Join-Path $env:USERPROFILE '.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin'

Push-Location $firmware
& $pio run -e pbf_custom
$buildExit = $LASTEXITCODE
Pop-Location
if ($buildExit -ne 0) { throw 'Firmware build failed.' }

New-Item -ItemType Directory -Force -Path $bundle | Out-Null
Copy-Item -LiteralPath (Join-Path $build 'bootloader.bin'), (Join-Path $build 'partitions.bin'), (Join-Path $build 'firmware.bin'), $bootApp -Destination $bundle
Get-FileHash -Algorithm SHA256 (Join-Path $bundle '*.bin')
~~~

## 2. Flash locally over USB on Windows

1. Make sure the feeder is idle. Connect one feeder to the computer with a USB data cable. Close any serial monitor using the port.
2. Find the port and install esptool **4.11.0** in a local virtual environment. The commands below use the version 4 spelling `read_mac` and `write_flash`.

~~~powershell
Get-CimInstance Win32_SerialPort | Select-Object DeviceID, Name
$flashVenv = Join-Path $env:TEMP 'pbf-esptool-411'
py -3 -m venv $flashVenv
$flashPython = Join-Path $flashVenv 'Scripts/python.exe'
& $flashPython -m pip install 'esptool==4.11.0'
~~~

3. From the folder containing the four images, replace `COM4` with the actual port. Read the MAC and confirm it belongs to the intended feeder before writing.

~~~powershell
Set-Location $bundle
$port = 'COM4'
& $flashPython -m esptool --chip esp32s3 --port $port --baud 115200 --after hard_reset read_mac
~~~

~~~powershell
& $flashPython -m esptool --chip esp32s3 --port $port --baud 115200 --after hard_reset write_flash `
  0x0 bootloader.bin 0x8000 partitions.bin 0xe000 boot_app0.bin 0x10000 firmware.bin
~~~

4. Wait for the final **Hash of data verified** and **Hard resetting via RTS pin** messages. Open a serial monitor at **115200 baud** and look for the firmware boot line, or check the feeder’s version from its dashboard. A USB-only power connection can boot the ESP32 for flashing while leaving the motor driver unpowered.

## 3. Flash from a printer SBC over SSH

1. Wait for the printer and its feeders to be idle. If Panda-BFF is running on this SBC and owns the target serial ports, close its USB sessions by stopping its user service. Restart that service after the flashes.

~~~sh
systemctl --user is-active panda-bff
systemctl --user stop panda-bff
~~~

2. On the SBC, enumerate the adapters and verify the serial ports are free.

~~~sh
lsusb -d 1a86:
ls -l /dev/ttyUSB* /dev/serial/by-path/
fuser /dev/ttyUSB0 /dev/ttyUSB1
~~~

If the port is missing, try a known USB data cable and connect each feeder individually to identify its port. If permission is denied, check `id` and the device’s group with `ls -l`. On Debian-based hosts this is normally `dialout`.

3. Prepare the flasher on the SBC. From the computer, copy the four images to the SBC after creating the destination. Replace the example login and IP with the target printer.

~~~sh
mkdir -p ~/pbf-flash
python3 -m venv ~/pbf-flash/.venv
~/pbf-flash/.venv/bin/python -m pip install 'esptool==4.11.0'
~~~

~~~powershell
$images = Get-ChildItem -LiteralPath $bundle -Filter '*.bin' | Select-Object -ExpandProperty FullName
scp @images 'sovol@192.168.1.92:pbf-flash/'
~~~

If the SBC cannot create a system Python virtual environment, use the separate Python environment described in [Install BFF Host Instructions](Install%20BFF%20Host%20Instructions.md). A compatible, already provisioned esptool environment is also sufficient when the SBC has limited internet access.

4. On the SBC, compare the four hashes with the source bundle. Read each MAC before writing and record the mapping. Use the stable `/dev/serial/by-path/...` name if you expect USB device numbers to change.

~~~sh
cd ~/pbf-flash
sha256sum bootloader.bin partitions.bin boot_app0.bin firmware.bin
flash_python="$HOME/pbf-flash/.venv/bin/python"
port=/dev/ttyUSB0
"$flash_python" -m esptool --chip esp32s3 --port "$port" --baud 115200 --after hard_reset read_mac
~~~

5. Flash the verified port. Repeat the MAC check and write for the other feeder after setting `port=/dev/ttyUSB1`, or use its verified by-path name.

~~~sh
"$flash_python" -m esptool --chip esp32s3 --port "$port" --baud 115200 --after hard_reset write_flash \
  0x0 bootloader.bin 0x8000 partitions.bin 0xe000 boot_app0.bin 0x10000 firmware.bin
~~~

6. Verify the final hash for each write. If a flash disconnects, reconnect, recheck the MAC, and retry the same four files at 115200. If you stopped Panda-BFF, start it again and use **Scan USB** to confirm each feeder responds with its expected MAC and firmware version.

~~~sh
systemctl --user start panda-bff
systemctl --user is-active panda-bff
~~~

These commands write the indicated images without a whole-chip erase. The [firmware installation guide](installation.md) explains how to make a flash backup if you want a rollback image.
