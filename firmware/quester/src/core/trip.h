// A planned route as a GPX file any program can open, with the turns kept as waypoints.
#pragma once
#include <cstdio>
#include "route.h"
namespace trip {
bool save(FILE* f, const std::string& name, const route::Result& r);
bool load(FILE* f, std::string& name, route::Result& r);  // false when the file is a plain track or not one of ours
}
