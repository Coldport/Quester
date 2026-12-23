#!/bin/bash
# Fetch the one third-party library (LVGL). Everything else ships in this repo or the ESP32 core.
set -e
cd "$(dirname "$0")/.."
[ -d library/lvgl ] || git clone -q --depth 1 -b v9.4.0 https://github.com/lvgl/lvgl.git library/lvgl
# Arduino compiles every folder in a library; drop the parts the firmware never uses.
rm -rf library/lvgl/{demos,examples,tests,docs,.git}
arduino-cli core list | grep -q esp32:esp32 || arduino-cli core install esp32:esp32
echo "ready"
