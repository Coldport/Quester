// Finds places near the user and guides them between a start and a target, on a route worked out from the installed maps.
#pragma once
#include <string>
#include <vector>
#include "../core/nearby.h"
#include "../core/route.h"
namespace guide {
bool begin();
void search(nearby::Kind k);
std::vector<nearby::Place> results();
uint32_t version();          // changes with the results
bool searching();
bool fromGps();              // false: distances are from the middle of the map

struct End { bool set = false; std::string name; geo::LatLon at; };
extern End start, target;    // UI task; start not set means the current position
void go(route::Mode m);      // from start to target
bool follow(const std::string& gpx);  // a route planned on the laptop
int routing();               // percent, or -1 when no route is being worked out
void cancel();               // stops a search or a route that is not ready yet

struct Info {
  bool active = false, mapped = false, arrived = false, gps = false;
  route::Mode mode = route::Walk;
  std::string name, note;    // note: why the route is not what was asked for
  float left = 0, seconds = 0, up = 0, offPath = 0;  // left and seconds: still to go
  route::Turn turn = route::Go;
  std::string step;          // the next instruction, and how far it is
  float stepIn = 0;
};
Info info();
geo::LatLon goalAt();         // where it leads; only while active
size_t nextStep();                            // index into steps()
const std::vector<route::Step>& steps();      // UI task
uint32_t spareStack();
void again(route::Mode m);   // new route from here to the same target
void stop();
void loop();                 // UI task
}
