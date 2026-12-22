# Ubuntu 22.04, so the program runs on anything with glibc 2.35 or newer.
FROM ubuntu:22.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends g++ cmake ninja-build pkg-config git ca-certificates \
  libcurl4-openssl-dev zlib1g-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev \
  libwayland-dev wayland-protocols libegl1-mesa-dev libgl1-mesa-dev libgles2-mesa-dev libdbus-1-dev libudev-dev xvfb xauth libgl1-mesa-dri
RUN git clone -q --depth 1 -b release-3.4.12 https://github.com/libsdl-org/SDL.git /sdl && cmake -S /sdl -B /sdl/out -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_AUDIO=OFF -DSDL_CAMERA=OFF && cmake --build /sdl/out && cmake --install /sdl/out && rm -rf /sdl
