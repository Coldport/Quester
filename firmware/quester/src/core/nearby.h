// Finds the closest places of one kind in the installed maps, without a network.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// A decoded map tile, or null. dz says how many levels up it was found, as in TileProvider.
using TileFn = std::function<std::shared_ptr<std::vector<uint8_t>>(int z, uint32_t x, uint32_t y, int& dz)>;

namespace nearby {
enum Kind : uint8_t { Water, Trails, Roads, Towns, Shelter, Food, Medical, Toilets, Parking, Transit, Parks, Peaks, Views, Count };
struct Place { std::string name, what; double lat, lon; float dist, bearing; };  // roads, trails and shores: their nearest point
constexpr size_t kMax = 20;
// Closest first. Searches outwards; more() sees the list so far after every ring and returns false to stop.
std::vector<Place> find(const TileFn& tile, Kind kind, double lat, double lon, const std::function<bool(const std::vector<Place>&)>& more);
const char* direction(float bearing);  // "N", "NE", ...
}
