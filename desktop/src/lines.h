// Turns OpenStreetMap line relations into the compact public transport data the planner uses.
#pragma once
#include <atomic>
#include <string>
#include "../../firmware/quester/src/core/transit.h"
#include "world.h"
namespace lines {
// Asks for a box rounded outward to 0.05 degrees and keeps the answer for a week. Returns an error, or empty on success.
std::string fetch(const world::Area& a, transit::Data& out, std::atomic<bool>& cancel);
bool convert(const std::string& json, transit::Data& out);
}
