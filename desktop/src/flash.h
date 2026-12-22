// Quester firmware files, and writing them to a board over USB with the ESP32-S3's built-in ROM loader.
// The ROM loader cannot be erased, so this also works on a new board or one that no longer starts.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "world.h"
namespace flash {
constexpr size_t kAppAt = 0x10000;
struct Firmware { std::string version, error; std::vector<uint8_t> image; };  // image starts at flash address 0
Firmware load(const std::string& path);
int compare(const std::string& a, const std::string& b);  // versions, like strcmp
// Writes everything except the settings area. Returns an error, or empty on success; the board then restarts.
std::string install(const std::string& port, const Firmware& fw, world::Progress* p);
}
