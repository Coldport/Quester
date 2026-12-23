#!/bin/bash
# Build the firmware; "tools/build.sh flash [port]" also writes it to the board.
set -e
cd "$(dirname "$0")/.."
[ -d library/lvgl ] || tools/setup.sh
FQBN=esp32:esp32:esp32s3:PSRAM=opi,FlashMode=qio,FlashSize=16M,PartitionScheme=custom,CDCOnBoot=cdc,USBMode=hwcdc,CPUFreq=240,DebugLevel=error
# Source paths end up in error messages; keep the names of this computer out of them.
MAP="-ffile-prefix-map=$HOME/Library/Arduino15=arduino -ffile-prefix-map=$PWD=quester"
arduino-cli compile -b $FQBN --library library/lvgl --build-path build/quester --warnings default -j 0 \
  --build-property "compiler.optimization_flags=-O2" --build-property "compiler.c.extra_flags=$MAP -DLV_CONF_PATH=\"$PWD/library/lv_conf.h\"" \
  --build-property "compiler.cpp.extra_flags=$MAP -DLV_CONF_PATH=\"$PWD/library/lv_conf.h\"" --build-property "upload.maximum_size=3145728" firmware/quester
# One file for everything: write it at address 0, or let the Quester app install it. The app inside starts at 0x10000.
head -c $((65536 + $(stat -f %z build/quester/quester.ino.bin))) build/quester/quester.ino.merged.bin > build/quester-firmware.bin
cmp <(tail -c +65537 build/quester-firmware.bin) build/quester/quester.ino.bin
if [ "$1" = flash ]; then
  if pgrep -qx Quester; then echo "Quit the Quester app first: it is using the USB port."; exit 1; fi
  arduino-cli upload -b $FQBN -p "${2:-$(ls /dev/cu.usbmodem* | head -1)}" --input-dir build/quester firmware/quester
fi
