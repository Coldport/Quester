# Cross-compiles for 64-bit Windows. SDL, curl and zlib are linked in, so the result is a single exe.
FROM debian:12-slim
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends g++-mingw-w64-x86-64-posix binutils-mingw-w64-x86-64 libz-mingw-w64-dev cmake ninja-build git ca-certificates zip
RUN printf 'set(CMAKE_SYSTEM_NAME Windows)\nset(CMAKE_SYSTEM_PROCESSOR AMD64)\nset(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc-posix)\nset(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++-posix)\nset(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)\nset(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32 /win)\nset(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)\nset(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)\nset(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)\nset(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)\n' > /mingw.cmake
RUN git clone -q --depth 1 -b release-3.4.12 https://github.com/libsdl-org/SDL.git /sdl && cmake -S /sdl -B /sdl/out -G Ninja -DCMAKE_TOOLCHAIN_FILE=/mingw.cmake -DCMAKE_BUILD_TYPE=Release \
  -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DCMAKE_INSTALL_PREFIX=/win && cmake --build /sdl/out && cmake --install /sdl/out && rm -rf /sdl
RUN git clone -q --depth 1 -b curl-8_17_0 https://github.com/curl/curl.git /curl && cmake -S /curl -B /curl/out -G Ninja -DCMAKE_TOOLCHAIN_FILE=/mingw.cmake -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_CURL_EXE=OFF -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_TESTING=OFF -DBUILD_LIBCURL_DOCS=OFF -DBUILD_MISC_DOCS=OFF -DENABLE_CURL_MANUAL=OFF -DHTTP_ONLY=ON -DCURL_USE_SCHANNEL=ON \
  -DCURL_USE_LIBPSL=OFF -DCURL_USE_LIBSSH2=OFF -DUSE_NGHTTP2=OFF -DUSE_LIBIDN2=OFF -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DCMAKE_INSTALL_PREFIX=/win && cmake --build /curl/out && cmake --install /curl/out && rm -rf /curl
