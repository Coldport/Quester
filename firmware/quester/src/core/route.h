// Routes along the roads and paths in the installed maps, by foot, bike or car. Tiles are read as the search reaches them.
#pragma once
#include <cstddef>
#include <functional>
#include <string>
#include <vector>
#include "geo.h"
#include "nearby.h"

namespace route {
enum Mode : uint8_t { Walk, Hike, Bike, Drive, Transit, Modes };
const char* name(Mode m);  // "Walk"
const char* key(Mode m);   // "walk", as stored in files
enum Turn : uint8_t { Go, Straight, SlightLeft, Left, SharpLeft, SlightRight, Right, SharpRight, Back, Board, Leave, Arrive };
struct Step {
  float at = 0;         // metres from the start
  Turn turn = Go;
  std::string text;     // "Turn left onto Main Street"
};
struct Result {
  std::vector<geo::LatLon> points;  // from start to goal
  std::vector<Step> steps;
  Mode mode = Walk;
  float meters = 0, seconds = 0;
  float up = 0, down = 0;  // climbing, when heights are known
  float offPath = 0;    // part of meters that leads to the first and from the last mapped way
  bool found = false;   // false: points is just the straight line
  bool stopped = false; // cancelled, or out of memory
};
using HeightFn = std::function<float(double lat, double lon)>;  // metres, below -9000 when unknown
struct Tools {
  TileFn tile;
  std::function<bool(float)> more;  // told 0..1 now and then, returns false to stop
  std::function<bool(size_t)> room; // asked before each tile is read: is there a free block of this many bytes?
  HeightFn height;                  // may be empty
  float haste = 1;                  // above 1 heads straighter for the target: reads less map, may miss the very best way
};
constexpr float kMaxMeters[] = {60000, 60000, 120000, 200000, 80000};
// Every mode except Transit, which is in transit.h.
Result find(const Tools& t, Mode m, geo::LatLon from, geo::LatLon to);
float bearing(geo::LatLon a, geo::LatLon b);
}
