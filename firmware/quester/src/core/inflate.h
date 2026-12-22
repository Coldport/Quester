// Inflate for gzip and zlib streams. Uses the ESP32 ROM decoder on device, zlib on host.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
bool gunzip(const uint8_t* in, size_t n, std::vector<uint8_t>& out, size_t maxOut = 6u << 20);
bool zlibInflate(const uint8_t* in, size_t n, uint8_t* out, size_t outLen);
