// Walking routes along the roads and paths in the installed maps. Tiles are read as the search reaches them.
#pragma once
#include <cstddef>
#include <functional>
#include <vector>
#include "geo.h"
#include "nearby.h"

namespace route {
struct Result {
  std::vector<geo::LatLon> points;  // from start to goal
  float meters = 0;
  float offPath = 0;    // part of meters that leads to the first and from the last mapped way
  bool found = false;   // false: points is just the straight line
  bool stopped = false; // cancelled, or out of memory
};
// more(done) reports 0..1 now and then and returns false to stop. room() is asked before each tile is read.
Result find(const TileFn& tile, geo::LatLon from, geo::LatLon to, const std::function<bool(float)>& more, const std::function<bool()>& room);
}
