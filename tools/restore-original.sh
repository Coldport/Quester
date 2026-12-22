#!/bin/bash
# Put back the firmware the board shipped with. This erases Quester and any maps in internal storage.
set -e
cd "$(dirname "$0")/../backups"
shasum -a 256 -c original-firmware-2026-12-22-16MB.bin.sha256
ET=$(ls ~/Library/Arduino15/packages/esp32/tools/esptool_py/*/esptool | tail -1)
if pgrep -qx Quester; then echo "Quit the Quester app first: it is using the USB port."; exit 1; fi
"$ET" --port "${1:-$(ls /dev/cu.usbmodem* | head -1)}" write-flash 0 original-firmware-2026-12-22-16MB.bin
