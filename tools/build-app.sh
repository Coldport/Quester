#!/bin/bash
# Build the laptop app: build/Quester.app
set -e
cd "$(dirname "$0")/.."
# Our own SDL3: static, for both kinds of Mac, and for older macOS versions than Homebrew's copy supports.
if [ ! -f library/sdl/lib/libSDL3.a ]; then
  command -v cmake >/dev/null && command -v ninja >/dev/null && command -v pkg-config >/dev/null || { echo "needed: brew install cmake ninja pkgconf"; exit 1; }
  rm -rf build/sdl; git clone -q --depth 1 -b release-3.4.12 https://github.com/libsdl-org/SDL.git build/sdl
  cmake -S build/sdl -B build/sdl/out -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
    -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF "-DCMAKE_INSTALL_PREFIX=$PWD/library/sdl" >/dev/null
  cmake --build build/sdl/out >/dev/null; cmake --install build/sdl/out >/dev/null
fi
export PKG_CONFIG_PATH="$PWD/library/sdl/lib/pkgconfig"
[ -f build/quester-firmware.bin ] || { echo "run tools/build.sh first: the app carries the firmware"; exit 1; }
VERSION=$(sed -n 's/.*QUESTER_VERSION "\(.*\)".*/\1/p' firmware/quester/src/core/version.h)
if [ ! -d library/imgui ]; then git clone -q --depth 1 -b v1.93.1 https://github.com/ocornut/imgui.git library/imgui; rm -rf library/imgui/{.git,examples,docs}; fi
ARCH="-arch arm64 -arch x86_64"
O=build/desktop; mkdir -p $O
CF="-std=c++17 -O2 -mmacosx-version-min=13.0 -Ilibrary/imgui -Ilibrary/imgui/backends $(pkg-config --define-prefix --cflags sdl3) $ARCH"
SRC="desktop/src/*.cpp firmware/quester/src/core/*.cpp library/imgui/imgui.cpp library/imgui/imgui_draw.cpp library/imgui/imgui_tables.cpp library/imgui/imgui_widgets.cpp library/imgui/backends/imgui_impl_sdl3.cpp library/imgui/backends/imgui_impl_sdlrenderer3.cpp"
for f in $SRC; do
  o=$O/$(basename "$f" .cpp).o
  if [ ! -f "$o" ] || [ -n "$(find "$f" desktop/src firmware/quester/src/core -name '*.[hc]*' -newer "$o" -print -quit)" ]; then echo "$f $o"; fi
done | xargs -P 6 -L 1 sh -c 'case $0 in library/*) W=-w;; *) W="-Wall -Wno-format-security -Wno-unused-function";; esac; clang++ '"$CF"' $W -c $0 -o $1'
if pgrep -qx Quester; then echo "compiled; quit the Quester app and run this again to install it"; exit 0; fi
A=build/Quester.app/Contents; mkdir -p $A/MacOS $A/Resources
rm -rf $A/Frameworks
clang++ -mmacosx-version-min=13.0 $ARCH -o $A/MacOS/Quester $O/*.o $(pkg-config --define-prefix --static --libs sdl3) -lcurl -lz -framework IOKit -framework CoreFoundation
cp desktop/assets/*.ttf licenses/*.txt build/quester-firmware.bin $A/Resources/
cat > $A/Info.plist <<P
<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict><key>CFBundleName</key><string>Quester</string><key>CFBundleIdentifier</key><string>local.quester.desktop</string><key>CFBundleExecutable</key><string>Quester</string>
<key>CFBundlePackageType</key><string>APPL</string><key>CFBundleShortVersionString</key><string>$VERSION</string><key>CFBundleVersion</key><string>$VERSION</string><key>LSMinimumSystemVersion</key><string>13.0</string><key>NSHighResolutionCapable</key><true/>
<key>NSLocalNetworkUsageDescription</key><string>Quester uses your local network to reach your hiking device over Wi-Fi.</string>
<key>NSAppTransportSecurity</key><dict><key>NSAllowsLocalNetworking</key><true/></dict></dict></plist>
P
# A fixed requirement, so macOS can recognise the app after a rebuild and keep its Local Network permission.
codesign --force -s - -r='designated => identifier "local.quester.desktop"' build/Quester.app 2>/dev/null
echo "built build/Quester.app"
