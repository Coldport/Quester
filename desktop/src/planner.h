// Works out routes on the laptop from the online map, on its own thread.
#pragma once
#include <atomic>
#include <memory>
#include <string>
#include "../../firmware/quester/src/core/transit.h"
#include "world.h"
namespace planner {
struct State {
  bool busy = false;
  int percent = 0;
  uint32_t version = 0;                   // changes with the result
  std::string error;
  std::shared_ptr<const route::Result> route;
  std::shared_ptr<const transit::Data> lines;  // set for public transport
};
void go(route::Mode m, geo::LatLon from, geo::LatLon to);
void clear();
State state();
}
