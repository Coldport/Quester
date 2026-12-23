#include "gpx.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include "geo.h"
#include "nmea.h"

void TrackStats::add(const TrackPoint& p) {
  points++;
  if (p.t) { if (!start) start = p.t; end = p.t; }
  if (p.ele < minEle) minEle = p.ele;
  if (p.ele > maxEle) maxEle = p.ele;
  if (!have_) { ref_ = smooth_ = p.ele; have_ = true; }
  else if (!p.gap) {
    float d = geo::distance(last_.lat, last_.lon, p.lat, p.lon);
    dist += d;
    uint32_t dt = p.t > last_.t ? p.t - last_.t : 0;
    if (dt && dt < 120) {
      float v = d / dt;
      if (v > 0.25f) moving += dt;
      if (v > maxSpeed && v < 60) maxSpeed = v;
    }
  }
  // GPS altitude is noisy: smooth it, then count only moves beyond a 4 m deadband.
  smooth_ += (p.ele - smooth_) * 0.3f;
  if (smooth_ > ref_ + 4) { up += smooth_ - ref_; ref_ = smooth_; }
  else if (smooth_ < ref_ - 4) { down += ref_ - smooth_; ref_ = smooth_; }
  last_ = p;
}

namespace gpx {
static bool attr(const char* tag, const char* name, double& v) {
  const char* p = tag;
  size_t n = strlen(name);
  while ((p = strstr(p, name))) {
    if (p > tag && (p[-1] == ' ' || p[-1] == '\n' || p[-1] == '\t') && p[n] == '=' && (p[n + 1] == '"' || p[n + 1] == '\'')) {
      v = atof(p + n + 2);
      return true;
    }
    p += n;
  }
  return false;
}

bool Parser::feed(char c, TrackPoint& out) {
  if (!in) {
    if (c == '<') { in = true; n = 0; txt[tn] = 0; }
    else if ((wantEle || wantTime) && tn < (int)sizeof txt - 1) txt[tn++] = c;
    return false;
  }
  if (c != '>') { if (n < (int)sizeof tag - 1) tag[n++] = c; return false; }
  in = false;
  tag[n] = 0;
  bool done = false, selfClose = n && tag[n - 1] == '/';
  if (!strncmp(tag, "trkpt", 5) || !strncmp(tag, "rtept", 5)) {
    p = TrackPoint{};
    open = attr(tag, "lat", p.lat) && attr(tag, "lon", p.lon);
    if (open && selfClose) done = true;
  } else if (!strcmp(tag, "/trkpt") || !strcmp(tag, "/rtept")) {
    done = open;
  } else if (!strncmp(tag, "trkseg", 6) || !strcmp(tag, "rte")) {
    gap = true;
  } else if (open && !strcmp(tag, "ele")) { wantEle = true; tn = 0; return false;
  } else if (open && !strcmp(tag, "time")) { wantTime = true; tn = 0; return false;
  } else if (wantEle && !strcmp(tag, "/ele")) { p.ele = (float)atof(txt);
  } else if (wantTime && !strcmp(tag, "/time") && tn >= 19) {
    p.t = unixTime(atoi(txt), atoi(txt + 5), atoi(txt + 8), atoi(txt + 11), atoi(txt + 14), atoi(txt + 17));
  }
  wantEle = wantTime = false;
  if (done) { open = false; p.gap = gap; gap = false; out = p; }
  return done;
}
}  // namespace gpx
