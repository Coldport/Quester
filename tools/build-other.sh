#!/bin/bash
# Build the laptop app for another system with Docker: tools/build-other.sh linux|windows. Results go to build/linux and build/windows.
set -e
cd "$(dirname "$0")/.."
[ -f build/quester-firmware.bin ] || { echo "run tools/build.sh first: the app carries the firmware"; exit 1; }
[ -d library/imgui ] || git clone -q --depth 1 -b v1.93.1 https://github.com/ocornut/imgui.git library/imgui
case $1 in
  linux) P="--platform linux/amd64"; T=""; X=quester;;
  windows) P=""; T="-DCMAKE_TOOLCHAIN_FILE=/mingw.cmake"; X=quester.exe;;
  *) echo "usage: tools/build-other.sh linux|windows"; exit 1;;
esac
docker image inspect quester-$1 >/dev/null 2>&1 || docker build -q $P -t quester-$1 -f tools/docker/$1.Dockerfile tools/docker
rm -rf build/$1; mkdir -p build/$1/assets
docker run --rm $P -v "$PWD:/src:ro" -v "$PWD/build/$1:/out" quester-$1 bash -c "cmake -S /src/desktop -B /tmp/b -G Ninja -DCMAKE_BUILD_TYPE=Release $T >/tmp/log && cmake --build /tmp/b && cp /tmp/b/$X /out/ || { tail -40 /tmp/log; exit 1; }"
cp desktop/assets/*.ttf build/quester-firmware.bin build/$1/assets/
cp -R licenses build/$1/licenses
echo "built build/$1/$X"
