// The online world map: planet archive, terrain, place search and the offline map builder.
#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "../../firmware/quester/src/core/dem.h"
#include "../../firmware/quester/src/core/geo.h"
#include "../../firmware/quester/src/core/pmtiles.h"
#include "../../firmware/quester/src/core/render.h"
namespace world {
using Bytes = std::shared_ptr<std::vector<uint8_t>>;
using Grid = std::shared_ptr<std::vector<uint16_t>>;
void init(const std::string& cacheDir);
std::string cacheDir();

// One per render thread. failed is set when something could not be fetched, so the tile should be retried.
struct Source : TileProvider, dem::Provider {
  Bytes tile(int z, uint32_t x, uint32_t y, int& dz) override;
  const uint16_t* tile(uint32_t x, uint32_t y) override;
  bool failed = false;
 private:
  std::vector<std::pair<uint64_t, Grid>> held_;
};

struct Area { double s = 0, w = 0, n = 0, e = 0; };
struct Place { std::string name, detail; double lat, lon; Area box; bool park; };
bool search(const std::string& q, std::vector<Place>& out);
bool parks(const Area& view, std::vector<Place>& out);

// With along, only tiles near that line are taken in detail.
using Along = std::vector<geo::LatLon>;
struct Plan { uint64_t bytes = 0; uint32_t tiles = 0; std::string error; };
struct Progress { std::atomic<uint64_t> done{0}, total{0}; std::atomic<bool> cancel{false}; };
Plan measure(const Area& a, int maxZoom, bool relief, std::atomic<bool>& cancel, const Along& along = {});
// Writes base.pmtiles and base.qdem. Returns an error, or empty on success.
std::string build(const Area& a, int maxZoom, bool relief, const std::string& name, const std::string& base, Progress& p, const Along& along = {});
std::string cleanName(const std::string& s);  // same rule as the device
}
