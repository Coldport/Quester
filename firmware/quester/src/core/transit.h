// Public transport from line data saved with a map (.qtr). It knows lines, stops and usual intervals, not timetables.
#pragma once
#include <cstdio>
#include "route.h"

namespace transit {
enum Kind : uint8_t { Bus, Tram, Metro, Train, Ferry, Cable };
struct Pos { int32_t x, y; };  // 4096 steps per zoom 15 tile, as in the router
struct Stop { Pos p; uint32_t name; };
struct Line { uint32_t name, to, first; uint16_t calls; uint8_t kind, every; };  // every: minutes between departures
struct Call { uint32_t stop, shape; uint16_t bends, ride; };                    // shape: the way here from the stop before; ride: seconds for it
// File: "QTR1", five counts, then the arrays in this order. Stops are sorted by x. Little-endian.
struct Data {
  std::vector<Stop> stops;
  std::vector<Line> lines;
  std::vector<Call> calls;
  std::vector<Pos> shapes;
  std::vector<char> text;
  const char* str(uint32_t o) const { return o < text.size() ? &text[o] : ""; }
  bool save(FILE* f) const;
  bool load(FILE* f, uint32_t limit, bool withShapes = true);  // limit: bytes of memory it may take
  long shapeAt = 0;  // where the shapes start in the file, if they were left there
};
const char* noun(uint8_t kind);
Pos toPos(geo::LatLon l);
geo::LatLon toLatLon(Pos p);

struct Leg { bool ride; uint32_t line, a, b; Pos from, to; float seconds, wait; };  // a, b: calls of the line where the ride starts and ends
struct Trip { std::vector<Leg> legs; float seconds = 0; };
// False when no line helps, that is when walking all the way is as good.
bool plan(const Data& d, geo::LatLon from, geo::LatLon to, const std::function<bool()>& more, Trip& out);
// A complete route: the rides plus the walks between them along real paths.
// Takes the data over and frees it before the walks are worked out. file: read shapes from here if they were not loaded.
route::Result find(Data d, const route::Tools& t, geo::LatLon from, geo::LatLon to, FILE* file = nullptr);
}
