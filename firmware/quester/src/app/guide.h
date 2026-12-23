// Finds places near the user and guides them there on a path worked out from the installed maps.
#pragma once
#include <string>
#include <vector>
#include "../core/nearby.h"
namespace guide {
bool begin();
void search(nearby::Kind k);
std::vector<nearby::Place> results();
uint32_t version();          // changes with the results
bool searching();
bool fromGps();              // false: distances are from the middle of the map
void go(const nearby::Place& p);
int routing();               // percent, or -1 when no path is being worked out
void cancel();               // stops a search or a path that is not ready yet
struct Info { bool active = false, mapped = false, arrived = false, gps = false; std::string name; float left = 0, offPath = 0; };
Info info();
uint32_t spareStack();
void again();                // new path from here to the same place
void stop();
void loop();                 // UI task
}
