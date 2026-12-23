#include "transit.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>

namespace transit {
namespace {
constexpr double kWorld = 4096.0 * 32768;
constexpr float kInf = 1e30f, kDetour = 1.3f, kPace = 1.3f;  // real ways are longer than the straight line
constexpr uint32_t kNone = ~0u;
constexpr float kChange = 150;  // dislike of one more vehicle, seconds
template <class T> bool put(FILE* f, const std::vector<T>& v) { return v.empty() || fwrite(v.data(), sizeof(T), v.size(), f) == v.size(); }
template <class T> bool get(FILE* f, std::vector<T>& v, uint32_t n) { v.resize(n); return !n || fread(v.data(), sizeof(T), n, f) == n; }
float walkTime(float m) { return m * kDetour / kPace; }
float waitFor(const Line& l) { return std::min(std::max(l.every * 30.f, 90.f), 1200.f); }  // half the interval
}
const char* noun(uint8_t k) { static const char* const n[] = {"bus", "tram", "metro", "train", "ferry", "cable car"}; return n[k < 6 ? k : 0]; }
Pos toPos(geo::LatLon l) { auto w = geo::toWorld(l.lat, l.lon); return {(int32_t)(w.x * kWorld), (int32_t)(w.y * kWorld)}; }
geo::LatLon toLatLon(Pos p) { return geo::toLatLon(p.x / kWorld, p.y / kWorld); }

bool Data::save(FILE* f) const {
  const uint32_t n[5] = {(uint32_t)stops.size(), (uint32_t)lines.size(), (uint32_t)calls.size(), (uint32_t)shapes.size(), (uint32_t)text.size()};
  return f && fwrite("QTR1", 1, 4, f) == 4 && fwrite(n, 4, 5, f) == 5 && put(f, stops) && put(f, lines) && put(f, calls) && put(f, shapes) && put(f, text);
}
bool Data::load(FILE* f, uint32_t limit, bool withShapes) {
  char m[4];
  uint32_t n[5];
  if (!f || fread(m, 1, 4, f) != 4 || memcmp(m, "QTR1", 4) || fread(n, 4, 5, f) != 5) return false;
  const uint64_t need = (uint64_t)n[0] * sizeof(Stop) + (uint64_t)n[1] * sizeof(Line) + (uint64_t)n[2] * sizeof(Call) + (withShapes ? (uint64_t)n[3] * sizeof(Pos) : 0) + n[4];
  if (need > limit || !get(f, stops, n[0]) || !get(f, lines, n[1]) || !get(f, calls, n[2]) ) return false;
  shapes.clear();
  shapeAt = ftell(f);
  if (withShapes ? !get(f, shapes, n[3]) : fseek(f, (long)(n[3] * sizeof(Pos)), SEEK_CUR) != 0) return false;
  if (!get(f, text, n[4])) return false;
  if (text.empty() || text.back()) return false;
  for (auto& l : lines) if ((uint64_t)l.first + l.calls > calls.size()) return false;
  for (auto& c : calls) if (c.stop >= stops.size() || (uint64_t)c.shape + c.bends > n[3]) return false;
  return true;
}

bool plan(const Data& d, geo::LatLon from, geo::LatLon to, const std::function<bool()>& more, Trip& out) {
  out = {};
  const size_t n = d.stops.size();
  if (!n) return false;
  const Pos A = toPos(from), B = toPos(to);
  const float unit = (float)(geo::kEquator * std::cos((from.lat + to.lat) / 2 * geo::kPi / 180) / kWorld);
  auto gap = [&](Pos a, Pos b) { return (float)std::hypot((double)a.x - b.x, (double)a.y - b.y) * unit; };
  // Which calls happen at each stop.
  std::vector<uint32_t> head(n + 1, 0), callAt(d.calls.size()), lineOf(d.calls.size());
  for (auto& c : d.calls) head[c.stop + 1]++;
  for (size_t i = 0; i < n; i++) head[i + 1] += head[i];
  { std::vector<uint32_t> fill(head.begin(), head.end() - 1); for (uint32_t l = 0; l < d.lines.size(); l++) for (uint32_t k = 0; k < d.lines[l].calls; k++) { const uint32_t c = d.lines[l].first + k; lineOf[c] = l; callAt[fill[d.calls[c].stop]++] = c; } }
  // cost includes the dislike of changing. prev: the stop we came from, or kNone for the start. a, b: the ride, or kNone for a walk.
  struct Best { float cost = kInf, time = 0, wait = 0; uint32_t prev = kNone, a = kNone, b = kNone; bool done = false; };
  std::vector<Best> st(n);
  using Item = std::pair<float, uint32_t>;
  std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
  auto access = [&](Pos p, auto fn) {  // stops within walking range; further out only if there are none
    for (float r : {1200.f, 2500.f, 5000.f}) { bool any = false; for (uint32_t i = 0; i < n; i++) { float g = gap(p, d.stops[i].p); if (g <= r) { any = true; fn(i, g); } } if (any) return; }
  };
  access(A, [&](uint32_t i, float g) { st[i].cost = walkTime(g); st[i].time = walkTime(g); open.push({st[i].cost, i}); });
  std::vector<float> last(n, kInf);
  access(B, [&](uint32_t i, float g) { last[i] = walkTime(g); });
  float best = walkTime(gap(A, B));  // on foot all the way
  uint32_t end = kNone, steps = 0;
  const int32_t near = (int32_t)(250 / unit);
  while (!open.empty()) {
    auto [c, s] = open.top();
    open.pop();
    if (st[s].done) continue;
    if (c >= best) break;
    st[s].done = true;
    if (++steps % 32 == 0 && !more()) return false;
    const bool walked = st[s].a == kNone;
    if (!walked && c + last[s] < best) { best = c + last[s]; end = s; }
    for (uint32_t q = head[s]; q < head[s + 1]; q++) {
      const uint32_t at = callAt[q];
      const Line& l = d.lines[lineOf[at]];
      const float w = waitFor(l) + (l.kind == Metro ? 60 : l.kind == Train || l.kind == Ferry ? 90 : 0);  // getting to the platform
      float ride = 0;
      for (uint32_t k = at + 1; k < l.first + l.calls; k++) {
        ride += d.calls[k].ride;
        Best& x = st[d.calls[k].stop];
        const float t = c + w + ride + kChange;
        if (x.done || t >= x.cost) continue;
        x.cost = t; x.time = w + ride; x.wait = w; x.prev = s; x.a = at; x.b = k;
        open.push({t, d.calls[k].stop});
      }
    }
    if (walked) continue;  // no two walks in a row
    const Pos p = d.stops[s].p;
    for (auto i = std::lower_bound(d.stops.begin(), d.stops.end(), p.x - near, [](const Stop& a, int32_t x) { return a.p.x < x; }); i != d.stops.end() && i->p.x <= p.x + near; ++i) {
      const float g = gap(p, i->p);
      const uint32_t k = (uint32_t)(i - d.stops.begin());
      if (g > 250 || k == s || st[k].done || c + walkTime(g) + 20 >= st[k].cost) continue;
      st[k] = {c + walkTime(g) + 20, walkTime(g) + 20, 0, s, kNone, kNone, false};
      open.push({st[k].cost, k});
    }
  }
  if (end == kNone) return false;
  out.legs.push_back({false, 0, 0, 0, d.stops[end].p, B, last[end], 0});
  for (uint32_t s = end; s != kNone; s = st[s].prev) {
    const Best& x = st[s];
    const bool ride = x.a != kNone;
    out.legs.push_back({ride, ride ? lineOf[x.a] : 0, x.a, x.b, x.prev == kNone ? A : d.stops[x.prev].p, d.stops[s].p, x.time, x.wait});
  }
  std::reverse(out.legs.begin(), out.legs.end());
  for (auto& l : out.legs) out.seconds += l.seconds;
  return true;
}

route::Result find(Data d, const route::Tools& t, geo::LatLon from, geo::LatLon to, FILE* file) {
  using namespace route;
  Trip trip;
  bool halted = false;
  if (geo::distance(from.lat, from.lon, to.lat, to.lon) > kMaxMeters[Transit] || !plan(d, from, to, [&] { halted = !t.more(0.05f); return !halted; }, trip)) {
    Result r;
    if (halted) { r.stopped = true; r.points = {from, to}; } else r = route::find(t, Walk, from, to);
    r.mode = Transit;
    return r;
  }
  Result r;
  r.mode = Transit;
  r.found = true;
  float done = 0;
  // Keep only what the chosen rides need; the rest is large, and the walks need the memory.
  struct Ride { std::string on, off, boardAt; std::vector<Pos> way; };
  std::vector<Ride> rides(trip.legs.size());
  for (size_t i = 0; i < trip.legs.size(); i++) {
    const Leg& l = trip.legs[i];
    if (!l.ride) continue;
    const Line& ln = d.lines[l.line];
    const uint32_t n = l.b - l.a;
    Ride& q = rides[i];
    q.on = std::string("Take ") + noun(ln.kind) + " " + d.str(ln.name);
    if (*d.str(ln.to)) q.on += std::string(" toward ") + d.str(ln.to);
    q.boardAt = d.str(d.stops[d.calls[l.a].stop].name);
    const char* name = d.str(d.stops[d.calls[l.b].stop].name);
    q.off = std::string("Get off at ") + (*name ? name : "the stop") + ", " + std::to_string(n) + (n == 1 ? " stop" : " stops");
    q.way.push_back(l.from);
    for (uint32_t k = l.a + 1; k <= l.b; k++) {
      const Call& c = d.calls[k];
      std::vector<Pos> bit(c.bends);
      if (!d.shapes.empty()) bit.assign(d.shapes.begin() + c.shape, d.shapes.begin() + c.shape + c.bends);
      else if (c.bends && (!file || fseek(file, d.shapeAt + (long)(c.shape * sizeof(Pos)), SEEK_SET) || fread(bit.data(), sizeof(Pos), c.bends, file) != c.bends)) bit.clear();
      q.way.insert(q.way.end(), bit.begin(), bit.end());
      q.way.push_back(d.stops[c.stop].p);
    }
  }
  d = Data();
  auto extend = [&](geo::LatLon p) { if (!r.points.empty()) r.meters += geo::distance(r.points.back().lat, r.points.back().lon, p.lat, p.lon); r.points.push_back(p); };
  for (size_t i = 0; i < trip.legs.size(); i++) {
    const Leg& l = trip.legs[i];
    if (l.ride) {
      r.steps.push_back({r.meters, Board, rides[i].on});
      for (auto& p : rides[i].way) extend(toLatLon(p));
      r.steps.push_back({r.meters, Leave, rides[i].off});
      r.seconds += l.seconds;
    } else {
      const geo::LatLon a = i ? toLatLon(l.from) : from, b = i + 1 < trip.legs.size() ? toLatLon(l.to) : to;
      Result w;
      if (geo::distance(a.lat, a.lon, b.lat, b.lon) > 60) {
        Tools sub = t;
        const float base = done, part = 1.f / trip.legs.size();
        sub.more = [&, base, part](float f) { return t.more(base + f * part); };
        w = route::find(sub, Walk, a, b);
        if (w.stopped && !t.more(base)) { r.stopped = true; r.found = false; r.points = {from, to}; r.steps.clear(); return r; }
      }
      const std::string next = i + 1 < trip.legs.size() ? rides[i + 1].boardAt : "";
      const float at = r.meters;
      if (!w.found) { extend(a); extend(b); r.seconds += l.seconds; }
      else {
        for (auto& s : w.steps) if (s.turn != Arrive) r.steps.push_back({at + s.at, s.turn, s.text});
        for (auto& p : w.points) extend(p);
        r.seconds += w.seconds; r.up += w.up; r.down += w.down; r.offPath += w.offPath;
      }
      if (!next.empty() && w.found) r.steps.push_back({r.meters, Straight, std::string("Go to ") + next});
    }
    done += 1.f / trip.legs.size();
  }
  r.steps.push_back({r.meters, Arrive, "Arrive"});
  return r;
}
}  // namespace transit
