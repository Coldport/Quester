// Streaming GPX reader plus the statistics shared by live recording and saved tracks.
#pragma once
#include <cstdint>
#include <cstdio>
#include <vector>

struct TrackPoint { double lat, lon; float ele; uint32_t t; bool gap; };  // gap: starts a new segment

struct TrackStats {
  float dist = 0, up = 0, down = 0, maxSpeed = 0, minEle = 1e9f, maxEle = -1e9f;
  uint32_t start = 0, end = 0, moving = 0, points = 0;
  void add(const TrackPoint& p);
 private:
  TrackPoint last_{};
  float ref_ = 0, smooth_ = 0;
  bool have_ = false;
};

// Calls fn for every trkpt / rtept in the file.
template <class F> bool readGpx(FILE* f, F fn);

namespace gpx {
struct Parser {
  char tag[160]; int n = 0; bool in = false, wantEle = false, wantTime = false, open = false, gap = true;
  char txt[40]; int tn = 0;
  TrackPoint p{};
  bool feed(char c, TrackPoint& out);  // true when a point is complete
};
}  // namespace gpx

template <class F> bool readGpx(FILE* f, F fn) {
  if (!f) return false;
  gpx::Parser ps;
  std::vector<char> b(4096);
  size_t n;
  TrackPoint p;
  while ((n = fread(b.data(), 1, b.size(), f)) > 0)
    for (size_t i = 0; i < n; i++) if (ps.feed(b[i], p)) fn(p);
  return true;
}
