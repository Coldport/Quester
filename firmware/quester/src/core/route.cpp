#include "route.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <queue>
#include "mvt.h"

namespace route {
namespace {
constexpr int Z = 15;                       // positions are whole numbers: 4096 steps per zoom 15 tile, about 0.25 m
constexpr double kWorld = 4096.0 * (1 << Z);
constexpr uint32_t kNone = ~0u;
constexpr float kInf = 1e30f, kUnasked = -20000, kNoHeight = -9000;

struct Pos { int32_t x, y; };
struct Pt2 { float x, y; };
struct Node { Pos p; uint32_t first = kNone, sameCell = kNone; float h = kUnasked; bool border = false; };
// Edges are stored as pairs: e and e^1 are the two directions. Bends between the ends are kept once, in the even one's order.
struct Edge { uint32_t to, next, bends; uint16_t count; uint8_t kind; float len, cost, time; uint32_t name; };

enum Kind : uint8_t { Street, Big, Motorway, Ramp, Trail, Cycleway, Stairs, Cross };
struct Way { Kind kind = Street; float speed = 0, dislike = 1, back = 0; };  // metres per second; back: speed against a one-way
constexpr float kFoot = 1.3f, kPush = 1.2f;

// How a way suits a mode of travel; speed 0 means not at all.
Way judge(Mode m, std::string_view k, std::string_view d, std::string_view access) {
  Way w;
  if (access == "no" || d == "via_ferrata" || k == "rail" || k == "ferry" || k == "aerialway" || k == "aeroway") return w;
  const bool link = d.size() > 5 && d.substr(d.size() - 5) == "_link";
  if (link) d.remove_suffix(5);
  const bool living = d == "living_street";
  if (k != "path" && k != "minor_road" && k != "major_road" && k != "highway" && !living) return w;
  // 0 motorway, 1 trunk, 2 primary, 3 secondary, 4 tertiary, 5 small, 6 service
  const int c = d == "motorway" ? 0 : d == "trunk" ? 1 : d == "primary" ? 2 : d == "secondary" ? 3 : d == "tertiary" ? 4 : d == "service" ? 6 : k == "highway" ? 0 : k == "major_road" ? 3 : 5;
  if (k == "path") {
    if (d == "sidewalk") return w;  // repeats the street beside it
    w.kind = d == "steps" ? Stairs : d == "cycleway" ? Cycleway : Trail;
    if (m == Drive) return w;
    if (m == Bike) {
      if (d == "cycleway") w.speed = 5;
      else if (d == "track") { w.speed = 3.6f; w.dislike = 1.15f; }
      else if (d == "path" || d == "bridleway" || d.empty()) { w.speed = 2.8f; w.dislike = 1.2f; }
      else if (d == "steps") { w.speed = .45f; w.dislike = 1.5f; }
      else { w.speed = kPush; w.dislike = 1.2f; }  // get off and push
      w.back = w.speed;
    } else {
      w.speed = d == "steps" ? .8f : kFoot;
      w.dislike = m == Hike && d == "cycleway" ? 1.2f : 1;
      w.back = w.speed;
    }
  } else {
    w.kind = link ? Ramp : c == 0 ? Motorway : c <= 3 ? Big : Street;
    if (m == Drive) {
      static const float kph[] = {100, 80, 50, 45, 40, 28, 12};
      w.speed = (living ? 10 : link ? std::min(kph[c], 50.f) : kph[c]) / 3.6f;
      w.dislike = c == 6 ? 1.3f : 1;
    } else {
      if (c == 0) return w;
      if (m == Bike) { static const float bad[] = {0, 2.5f, 1.7f, 1.35f, 1.1f, 1, 1.15f}; w.speed = 4.6f; w.dislike = bad[c]; w.back = kPush; }
      else {
        static const float walk[] = {0, 2, 1.35f, 1.25f, 1.15f, 1.1f, 1.1f}, hike[] = {0, 4, 3, 2.4f, 1.9f, 1.5f, 1.4f};
        w.speed = w.back = kFoot; w.dislike = m == Hike ? hike[c] : walk[c];
      }
    }
  }
  if (access == "private" || access == "customers" || access == "delivery") w.dislike *= access == "private" ? 4 : 2;
  return w;
}
// Seconds lost per metre climbed.
float climbCost(Mode m) { return m == Drive ? 0 : m == Bike ? 9 : 6; }
float topSpeed(Mode m) { return m == Drive ? 24 : m == Bike ? 5 : kFoot; }  // for the estimate that steers the search

// A growing list in pieces of about 32 KB. A vector would need one free block of twice its size each time it grows.
template <class T, int Bits> struct Pool {
  std::vector<std::unique_ptr<T[]>> part;
  size_t n = 0;
  size_t size() const { return n; }
  T& operator[](size_t i) { return part[i >> Bits][i & ((1u << Bits) - 1)]; }
  const T& operator[](size_t i) const { return part[i >> Bits][i & ((1u << Bits) - 1)]; }
  void push_back(const T& v) { if (n >> Bits == part.size()) part.emplace_back(new T[1u << Bits]); (*this)[n] = v; n++; }
};

struct Graph {
  const Tools& tools;
  Mode mode;
  bool wide;       // long trip: only larger roads away from both ends
  bool allRoads;   // but keep small ones too if that found nothing
  Pos ends[2];
  double unit;  // metres per step
  std::vector<char> text = std::vector<char>(1);  // road names, one after the other; 0 is no name
  Pool<Node, 10> nodes;
  Pool<Edge, 10> edges;
  Pool<Pos, 12> bends;
  std::vector<uint32_t> cells = std::vector<uint32_t>(4096, kNone);  // first node per hashed cell; one block, because small ones would use up internal memory
  std::vector<uint64_t> asked, loaded;
  bool full = false;

  float meters(Pos a, Pos b) const { return (float)(std::hypot((double)a.x - b.x, (double)a.y - b.y) * unit); }
  static uint32_t cell(int32_t x, int32_t y) { uint32_t h = (uint32_t)(x >> 4) * 73856093u ^ (uint32_t)(y >> 4) * 19349663u; return (h ^ h >> 15) & 4095; }
  // The two halves of a way can meet up to a few metres apart on a tile edge, so there the reach is wider.
  uint32_t node(Pos p, int reach, bool border) {
    uint32_t best = kNone;
    double bd = 1e9;
    const double r0 = reach * (double)reach + 0.5, r1 = std::max(r0, 16.0 * 16 + 0.5);
    for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
      for (uint32_t n = cells[cell(p.x + i * 16, p.y + j * 16)]; n != kNone; n = nodes[n].sameCell) {
        double dx = nodes[n].p.x - p.x, dy = nodes[n].p.y - p.y, d = dx * dx + dy * dy;
        if (d < bd && d <= (border && nodes[n].border ? r1 : r0)) { bd = d; best = n; }
      }
    }
    if (best != kNone) return best;
    uint32_t& head = cells[cell(p.x, p.y)];
    nodes.push_back({p, kNone, head});
    head = (uint32_t)nodes.size() - 1;
    return (uint32_t)nodes.size() - 1;
  }
  // Rates are per metre, each way.
  struct Rate { float cost[2], time[2]; uint8_t kind; uint32_t name; };
  Rate rate(const Way& w, int oneway, uint32_t nm) const {
    Rate r{};
    for (int i = 0; i < 2; i++) {
      const float v = oneway && (oneway > 0) == (i == 1) ? w.back : w.speed;
      r.time[i] = v > 0 ? 1 / v : 0;
      r.cost[i] = v > 0 ? w.dislike / v : kInf;
    }
    r.kind = w.kind; r.name = nm;
    return r;
  }
  void connect(uint32_t a, uint32_t b, const Pos* mid, uint32_t n, const Rate& r) {
    n = std::min<uint32_t>(n, 65535);
    float len = 0;
    Pos q = nodes[a].p;
    for (uint32_t i = 0; i < n; i++) { len += meters(q, mid[i]); q = mid[i]; }
    len += meters(q, nodes[b].p);
    const uint32_t at = (uint32_t)bends.size(), e = (uint32_t)edges.size();
    for (uint32_t i = 0; i < n; i++) bends.push_back(mid[i]);
    auto cost = [&](int i) { return r.cost[i] >= kInf ? kInf : len * r.cost[i]; };
    edges.push_back({b, nodes[a].first, at, (uint16_t)n, r.kind, len, cost(0), len * r.time[0], r.name});
    nodes[a].first = e;
    edges.push_back({a, nodes[b].first, at, (uint16_t)n, r.kind, len, cost(1), len * r.time[1], r.name});
    nodes[b].first = e + 1;
  }
  float height(uint32_t n) {
    Node& x = nodes[n];
    if (x.h == kUnasked) { auto l = geo::toLatLon(x.p.x / kWorld, x.p.y / kWorld); x.h = tools.height ? tools.height(l.lat, l.lon) : kNoHeight; }
    return x.h;
  }

  struct Line { uint32_t first, count; Rate rate; int8_t level; };
  struct Seg { float ax, ay, bx, by; uint32_t line, index; };
  struct Cut { uint32_t line; float pos; uint32_t node; };

  void load(int x15, int y15) {
    if (x15 < 0 || y15 < 0 || x15 >= 1 << Z || y15 >= 1 << Z) return;
    const uint64_t want = (uint64_t)x15 << 32 | (uint32_t)y15;
    if (std::find(asked.begin(), asked.end(), want) != asked.end()) return;
    asked.push_back(want);
    if (full || !tools.room(nodes.size() * 24 + 150000))  // the search keeps two smaller lists that do grow by doubling
      { full = true; return; }
    int dz = 0;
    const bool coarse = wide && !fine(x15, y15);
    auto data = coarse ? tools.tile(Z - 1, (uint32_t)x15 >> 1, (uint32_t)y15 >> 1, dz) : tools.tile(Z, (uint32_t)x15, (uint32_t)y15, dz);
    if (coarse) dz++;
    if (!data || dz > 2) return;  // coarser tiles leave out most paths
    const uint32_t tx = (uint32_t)x15 >> dz, ty = (uint32_t)y15 >> dz;
    const uint64_t key = (uint64_t)dz << 60 | (uint64_t)tx << 30 | ty;
    if (std::find(loaded.begin(), loaded.end(), key) != loaded.end()) return;
    loaded.push_back(key);
    std::vector<mvt::Layer> layers;
    mvt::parseTile(data->data(), data->size(), layers);
    for (auto& l : layers) if (l.name == "roads") roads(l, dz, tx, ty, coarse && !allRoads);
  }
  // Whole zoom 14 tiles within about 2 km of either end are read in detail.
  bool fine(int x15, int y15) const {
    for (auto& e : ends) if (std::abs((e.x >> 13) - (x15 >> 1)) <= near14 && std::abs((e.y >> 13) - (y15 >> 1)) <= near14) return true;
    return false;
  }
  static constexpr int near14 = 1;

  void roads(const mvt::Layer& l, int dz, uint32_t tx, uint32_t ty, bool bigOnly) {
    const float E = (float)l.extent, near = 3.5f;  // tile simplification moves points by up to about two units
    const double scale = 4096.0 * (1 << dz) / l.extent, ox = tx * 4096.0 * (1 << dz), oy = ty * 4096.0 * (1 << dz);
    const int reach = (int)std::ceil((wide ? 4 : 3) * scale);
    std::vector<Pt2> pts;
    std::vector<Line> lines;
    const int kk = l.key("kind"), dk = l.key("kind_detail"), bk = l.key("is_bridge"), tk = l.key("is_tunnel"), ak = l.key("access"), ok = l.key("oneway"), nk = l.key("name"), rk = l.key("ref"), sk = l.key("shield_text");
    std::vector<std::pair<const char*, uint32_t>> known;  // names of this tile already stored
    mvt::eachFeature(l, [&](const mvt::Feature& f) {
      if (f.type != 2) return;
      auto s = [&](int k) { auto* v = f.get(l, k); return v ? v->s : std::string_view(); };
      auto on = [&](int k) { auto* v = f.get(l, k); return v && (v->n != 0 || v->s == "true" || v->s == "yes"); };
      const Way w = judge(mode, s(kk), s(dk), s(ak));
      if (w.speed == 0) return;
      if (bigOnly && (w.kind == Street || w.kind == Trail || w.kind == Stairs) && s(dk) != "tertiary" && s(dk) != "unclassified") return;
      auto called = s(w.kind == Motorway ? rk : nk);
      if (called.empty()) called = s(w.kind == Motorway ? nk : rk);
      if (called.empty()) called = s(sk);
      uint32_t nm = 0;
      if (!called.empty()) {
        for (auto& q : known) if (q.first == called.data()) nm = q.second;
        if (!nm) { nm = (uint32_t)text.size(); text.insert(text.end(), called.begin(), called.end()); text.push_back(0); known.push_back({called.data(), nm}); }
      }
      const auto one = s(ok);
      const Rate rt = rate(w, one == "yes" || one == "1" || one == "true" ? 1 : one == "-1" || one == "reverse" ? -1 : 0, nm);
      const int8_t level = on(bk) ? 1 : on(tk) ? -1 : 0;
      float px = 0, py = 0;
      bool open = false;
      auto start = [&](float x, float y) { lines.push_back({(uint32_t)pts.size(), 1, rt, level}); pts.push_back({x, y}); open = true; };
      mvt::eachCommand(f.geom, [&](int x, int y) { px = (float)x; py = (float)y; open = false; }, [&](int xi, int yi) {
        // Keep the part inside the tile, so neighbouring tiles meet exactly on their shared edge.
        const float x = (float)xi, y = (float)yi, dx = x - px, dy = y - py;
        float t0 = 0, t1 = 1;
        const float p[4] = {-dx, dx, -dy, dy}, q[4] = {px, E - px, py, E - py};
        bool in = dx != 0 || dy != 0;
        for (int i = 0; i < 4 && in; i++) {
          if (p[i] == 0) { if (q[i] < 0) in = false; continue; }
          float r = q[i] / p[i];
          if (p[i] < 0) t0 = std::max(t0, r); else t1 = std::min(t1, r);
        }
        in = in && t0 < t1;
        if (in) {
          if (!open || t0 > 0) start(px + dx * t0, py + dy * t0);
          pts.push_back({px + dx * t1, py + dy * t1});
          lines.back().count++;
          if (t1 < 1) open = false;
        } else if (dx != 0 || dy != 0) open = false;
        px = x; py = y;
      }, [] {});
    });

    // Which pieces come close to each other? Sort them into a 32 x 32 grid.
    std::vector<Seg> segs;
    for (uint32_t i = 0; i < lines.size(); i++)
      for (uint32_t k = 0; k + 1 < lines[i].count; k++) { auto &a = pts[lines[i].first + k], &b = pts[lines[i].first + k + 1]; segs.push_back({a.x, a.y, b.x, b.y, i, k}); }
    std::vector<std::pair<uint16_t, uint32_t>> grid;
    const float g = E / 32;
    auto clampCell = [](float v) { return std::min(std::max((int)v, 0), 31); };
    for (uint32_t i = 0; i < segs.size(); i++) {
      const Seg& s = segs[i];
      const int c0 = clampCell((std::min(s.ax, s.bx) - near) / g), c1 = clampCell((std::max(s.ax, s.bx) + near) / g);
      for (int c = c0; c <= c1; c++) {
        float y0 = std::min(s.ay, s.by), y1 = std::max(s.ay, s.by);
        if (c1 > c0 && std::fabs(s.bx - s.ax) > 1) {
          auto yAt = [&](float x) { float t = std::min(std::max((x - s.ax) / (s.bx - s.ax), 0.f), 1.f); return s.ay + (s.by - s.ay) * t; };
          float a = yAt(c * g - near), b = yAt((c + 1) * g + near);
          y0 = std::min(a, b); y1 = std::max(a, b);
        }
        for (int r = clampCell((y0 - near) / g); r <= clampCell((y1 + near) / g); r++) grid.push_back({(uint16_t)(r * 32 + c), i});
      }
    }
    std::sort(grid.begin(), grid.end());

    std::vector<Cut> cuts;
    auto global = [&](float x, float y) { return Pos{(int32_t)std::lround(ox + x * scale), (int32_t)std::lround(oy + y * scale)}; };
    auto place = [&](float x, float y) {
      const bool border = x <= 0.01f || y <= 0.01f || x >= E - 0.01f || y >= E - 0.01f;
      uint32_t n = node(global(x, y), reach, border);
      if (border) nodes[n].border = true;
      return n;
    };
    auto cut = [&](const Seg& s, float t, uint32_t n) { cuts.push_back({s.line, s.index + std::min(std::max(t, 0.f), 1.f), n}); };
    for (uint32_t i = 0; i < lines.size(); i++) {
      auto &a = pts[lines[i].first], &b = pts[lines[i].first + lines[i].count - 1];
      cuts.push_back({i, 0, place(a.x, a.y)});
      cuts.push_back({i, (float)(lines[i].count - 1), place(b.x, b.y)});
    }
    // A corner or end of b that lies on a joins them. Ends always join; passing over a bridge does not.
    auto touch = [&](const Seg& a, const Seg& b) {
      bool any = false;
      for (int e = 0; e < 2; e++) {
        const uint32_t k = b.index + e;
        const bool end = k == 0 || k + 1 == lines[b.line].count;
        if (!end && lines[a.line].level != lines[b.line].level) continue;
        const float x = e ? b.bx : b.ax, y = e ? b.by : b.ay, dx = a.bx - a.ax, dy = a.by - a.ay, l2 = dx * dx + dy * dy;
        const float t = l2 > 0 ? std::min(std::max(((x - a.ax) * dx + (y - a.ay) * dy) / l2, 0.f), 1.f) : 0;
        if (std::hypot(a.ax + dx * t - x, a.ay + dy * t - y) > near) continue;
        uint32_t n = place(x, y);
        cut(a, t, n); cut(b, (float)e, n);
        any = true;
      }
      return any;
    };
    for (size_t i = 0; i < grid.size(); i++)
      for (size_t j = i + 1; j < grid.size() && grid[j].first == grid[i].first; j++) {
        const Seg &a = segs[grid[i].second], &b = segs[grid[j].second];
        if (a.line == b.line) continue;
        if (std::max(a.ax, a.bx) + near < std::min(b.ax, b.bx) || std::max(b.ax, b.bx) + near < std::min(a.ax, a.bx) || std::max(a.ay, a.by) + near < std::min(b.ay, b.by) ||
            std::max(b.ay, b.by) + near < std::min(a.ay, a.by)) continue;
        const bool ab = touch(a, b), ba = touch(b, a);
        if (ab || ba || lines[a.line].level != lines[b.line].level) continue;
        const float rx = a.bx - a.ax, ry = a.by - a.ay, sx = b.bx - b.ax, sy = b.by - b.ay, den = rx * sy - ry * sx;
        if (std::fabs(den) < 1e-6f) continue;
        const float t = ((b.ax - a.ax) * sy - (b.ay - a.ay) * sx) / den, u = ((b.ax - a.ax) * ry - (b.ay - a.ay) * rx) / den;
        if (t < 0 || t > 1 || u < 0 || u > 1) continue;
        uint32_t n = place(a.ax + rx * t, a.ay + ry * t);
        cut(a, t, n); cut(b, u, n);
      }
    std::sort(cuts.begin(), cuts.end(), [](const Cut& a, const Cut& b) { return a.line != b.line ? a.line < b.line : a.pos < b.pos; });
    std::vector<Pos> mid;
    for (size_t i = 0; i + 1 < cuts.size(); i++) {
      const Cut &a = cuts[i], &b = cuts[i + 1];
      if (a.line != b.line || a.node == b.node) continue;
      mid.clear();
      const Line& ln = lines[a.line];
      for (uint32_t k = (uint32_t)std::floor(a.pos) + 1; k < b.pos; k++) { auto& p = pts[ln.first + k]; mid.push_back(global(p.x, p.y)); }
      connect(a.node, b.node, mid.data(), (uint32_t)mid.size(), ln.rate);
    }
  }
  // Joins a position to the closest ways around it. Several, because the closest may be a path that leads nowhere.
  // With island set, only ways outside that patch count, and me is the node to join.
  uint32_t attach(Pos p, const std::vector<char>* island = nullptr, uint32_t me = kNone) {
    bool joined = false;
    const int tx = p.x >> 12, ty = p.y >> 12, fx = p.x & 4095, fy = p.y & 4095;
    for (int r = 0; r <= (island ? 0 : 2) && !joined; r++) {
      for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) load(tx + i, ty + j);
      if (!r) { const int sx = fx < 800 ? -1 : fx > 3296 ? 1 : 0, sy = fy < 800 ? -1 : fy > 3296 ? 1 : 0; load(tx + sx, ty); load(tx, ty + sy); load(tx + sx, ty + sy); }
      struct Hit { float d; uint32_t edge, leg; Pos at; };
      std::vector<Hit> hits;
      for (uint32_t e = 0; e < edges.size(); e += 2) {
        if ((edges[e].cost >= kInf && edges[e + 1].cost >= kInf) || edges[e].kind == Motorway || edges[e].kind == Ramp || edges[e].kind == Cross) continue;
        if (island) { auto in = [&](uint32_t n) { return n < island->size() && (*island)[n]; }; if (in(edges[e].to) || in(edges[e + 1].to)) continue; }
        Hit h{kInf, e, 0, {}};
        Pos a = nodes[edges[e + 1].to].p;
        for (uint32_t k = 0; k <= edges[e].count; k++) {
          Pos b = k < edges[e].count ? bends[edges[e].bends + k] : nodes[edges[e].to].p;
          const double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy, t = l2 > 0 ? std::min(std::max(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0), 1.0) : 0;
          Pos q{(int32_t)std::lround(a.x + dx * t), (int32_t)std::lround(a.y + dy * t)};
          float d = meters(p, q);
          if (d < h.d) { h.d = d; h.leg = k; h.at = q; }
          a = b;
        }
        if (h.d < (island ? 120 : 1500)) hits.push_back(h);  // never a leap from a bridge to the road below
      }
      if (hits.empty()) continue;
      std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.d < b.d; });
      if (me == kNone) { nodes.push_back({p}); me = (uint32_t)nodes.size() - 1; }  // not in the lookup table: nothing else may join here by accident
      joined = true;
      const float limit = hits[0].d + 60;
      for (size_t i = 0; i < hits.size() && i < 8 && hits[i].d <= limit; i++) {
        const uint32_t e = hits[i].edge, a = edges[e + 1].to, b = edges[e].to;
        const float len = std::max(edges[e].len, .01f);
        auto per = [&](uint32_t k) { return edges[k].cost >= kInf ? kInf : edges[k].cost / len; };
        const Rate r{{per(e), per(e + 1)}, {edges[e].time / len, edges[e + 1].time / len}, edges[e].kind, edges[e].name};
        std::vector<Pos> m;
        for (uint32_t k = 0; k < edges[e].count; k++) m.push_back(bends[edges[e].bends + k]);
        nodes.push_back({hits[i].at});
        const uint32_t n = (uint32_t)nodes.size() - 1;
        connect(a, n, m.data(), hits[i].leg, r);
        connect(n, b, m.data() + hits[i].leg, (uint32_t)m.size() - hits[i].leg, r);
        edges[e].cost = edges[e + 1].cost = kInf;  // replaced by its two halves
        const Rate walk{{3 / kFoot, 3 / kFoot}, {1 / kFoot, 1 / kFoot}, Cross, 0};  // cross-country, so keep it short
        connect(me, n, nullptr, 0, walk);
      }
    }
    return joined ? me : kNone;
  }
  // A square or courtyard may be mapped without its link to the streets. If all that hangs on n is such a small patch, link it to the ways around it.
  void leaveIsland(uint32_t n) {
    for (int go = 0; go < 3; go++) {
      std::vector<char> seen(nodes.size(), 0);
      std::vector<uint32_t> todo{n};
      seen[n] = 1;
      for (size_t i = 0; i < todo.size(); i++) {
        if (todo.size() > 400) return;
        const uint32_t k = todo[i];
        if (nodes[k].border) { const Pos p = nodes[k].p; for (int b = -1; b <= 1; b += 2) for (int a = -1; a <= 1; a += 2) load((p.x + a * 8) >> 12, (p.y + b * 8) >> 12); seen.resize(nodes.size(), 0); }
        for (uint32_t e = nodes[k].first; e != kNone; e = edges[e].next) if (!seen[edges[e].to] && (edges[e].cost < kInf || edges[e ^ 1].cost < kInf)) { seen[edges[e].to] = 1; todo.push_back(edges[e].to); }
      }
      if (attach(nodes[n].p, &seen, n) == kNone) return;
    }
  }
};
Pos toPos
(geo::LatLon l) { auto w = geo::toWorld(l.lat, l.lon); return {(int32_t)(w.x * kWorld), (int32_t)(w.y * kWorld)}; }

const char* kindName(uint8_t k) { return k == Trail ? "the path" : k == Cycleway ? "the cycle path" : k == Stairs ? "the steps" : k == Ramp ? "the ramp" : k == Motorway ? "the highway" : "the road"; }
Turn turnFor(float deg) {
  const float a = std::fabs(deg);
  if (a < 22) return Straight;
  if (a > 168) return Back;
  if (deg < 0) return a < 50 ? SlightLeft : a < 125 ? Left : SharpLeft;
  return a < 50 ? SlightRight : a < 125 ? Right : SharpRight;
}
const char* turnText(Turn t) {
  switch (t) {
    case SlightLeft: return "Bear left"; case Left: return "Turn left"; case SharpLeft: return "Turn sharp left"; case SlightRight: return "Bear right";
    case Right: return "Turn right"; case SharpRight: return "Turn sharp right"; case Back: return "Turn around"; default: return "Continue";
  }
}
struct Leg { std::vector<Pos> pts; float len; uint8_t kind; const char* name; bool choice; };  // choice: other ways lead on from its start

float lean(const std::vector<Pos>& p, bool fromEnd, float reach) {  // heading over the first or last few metres, in steps
  const size_t n = p.size();
  Pos a = fromEnd ? p[n - 1] : p[0], b = a;
  for (size_t i = 1; i < n; i++) { b = fromEnd ? p[n - 1 - i] : p[i]; if (std::hypot((double)b.x - a.x, (double)b.y - a.y) > reach) break; }
  return (float)((fromEnd ? std::atan2((double)a.x - b.x, -((double)a.y - b.y)) : std::atan2((double)b.x - a.x, -((double)b.y - a.y))) * 180 / geo::kPi);
}
std::vector<Step> describe(const std::vector<Leg>& legs, Mode m, double unit) {
  std::vector<Step> out;
  float at = 0;
  const char* on = "";   // the way we are on
  uint8_t onKind = Cross;
  float before = 0;      // heading ahead of the last instruction
  const float tight = m == Drive ? 30 : 12;
  std::string told;      // the way last named
  const float reach = (float)((m == Drive ? 30 : 15) / unit);
  static const char* const winds[] = {"north", "northeast", "east", "southeast", "south", "southwest", "west", "northwest"};
  for (size_t i = 0; i < legs.size(); i++) {
    const Leg& l = legs[i];
    if (l.kind == Cross) { at += l.len; continue; }
    const bool same = l.name[0] ? !strcmp(l.name, on) : !on[0] && l.kind == onKind;
    const std::string way = l.name[0] ? l.name : kindName(l.kind);
    if (out.empty()) {
      const float h = lean(l.pts, false, reach);
      out.push_back({at, Go, std::string("Head ") + winds[(int)std::lround((h + 360) / 45) & 7] + " on " + way});
      told = way;
    } else {
      const float came = lean(legs[i - 1].pts, true, reach), goes = lean(l.pts, false, reach);
      auto wrap = [](float v) { while (v > 180) v -= 360; while (v <= -180) v += 360; return v; };
      const float d = wrap(goes - came);
      const Turn t = turnFor(d);
      // Short unnamed links, as between a street and the next one, are not worth a line of their own.
      float run = l.len;
      for (size_t k = i + 1; k < legs.size() && legs[k].kind == l.kind && !strcmp(legs[k].name, l.name); k++) run += legs[k].len;
      const bool link = !l.name[0] && run < 25 && i + 1 < legs.size() && l.kind != Stairs;
      const bool real = t != Straight && (l.choice || t == Back) && (!same || std::fabs(d) > 50);
      if (link) { at += l.len; continue; }
      const bool rename = !real && !same && (l.name[0] || l.kind == Stairs) && l.kind != Motorway && (run > (m == Drive ? 400 : 60) || l.kind == Stairs);
      if (real || rename) {
        // Two in quick succession, as on a roundabout or a staggered crossing, read better as one.
        const bool join = out.size() > 1 && at - out.back().at < tight;
        const float whole = join ? wrap(goes - before) : d;
        const Turn u = join ? turnFor(whole) : t;
        Step s{join ? out.back().at : at, u, ""};
        const bool stay = told == way;
        s.text = u == Straight ? "Continue on " + way : stay ? std::string(turnText(u)) + " to stay on " + way : std::string(turnText(u)) + " onto " + way;
        if (join) out.pop_back(); else before = came;
        if (!(u == Straight && stay)) { out.push_back(s); told = way; }
      }
    }
    on = l.name; onKind = l.kind;
    at += l.len;
  }
  return out;
}

Result attempt(const Tools& tools, Mode mode, geo::LatLon from, geo::LatLon to, bool allRoads, float haste = 1) {
  Result res;
  res.mode = mode;
  res.points = {from, to};
  res.meters = geo::distance(from.lat, from.lon, to.lat, to.lon);
  res.seconds = res.meters / topSpeed(mode);
  if (res.meters > kMaxMeters[mode]) return res;
  Graph g{tools, mode, res.meters > (mode == Drive ? 6000 : 15000) && mode >= Bike, allRoads, {toPos(from), toPos(to)}, geo::kEquator * std::cos((from.lat + to.lat) / 2 * geo::kPi / 180) / kWorld};
  const uint32_t a = g.attach(toPos(from)), b = a == kNone ? kNone : g.attach(toPos(to));
  if (b == kNone) { res.stopped = g.full; return res; }
  g.leaveIsland(b);
  g.leaveIsland(a);
  const Pos goal = g.nodes[b].p;
  const float whole = std::max(1.f, g.meters(g.nodes[a].p, goal)), quick = haste / topSpeed(mode), climb = climbCost(mode);
  struct State { float cost = kInf; uint32_t via = kNone; bool done = false; };
  Pool<State, 11> st;
  while (st.size() < g.nodes.size()) st.push_back({});
  using Item = std::pair<float, uint32_t>;
  std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
  st[a].cost = 0;
  open.push({whole * quick, a});
  uint32_t steps = 0;
  float closest = whole;
  while (!open.empty()) {
    const uint32_t n = open.top().second;
    open.pop();
    if (st[n].done) continue;
    st[n].done = true;
    if (n == b) break;
    closest = std::min(closest, g.meters(g.nodes[n].p, goal));
    if (++steps % 64 == 0 && !tools.more(1 - closest / whole)) { res.stopped = true; return res; }
    if (g.nodes[n].border) {  // the way goes on in the next tile
      const Pos p = g.nodes[n].p;
      for (int j = -1; j <= 1; j += 2) for (int i = -1; i <= 1; i += 2) g.load((p.x + i * 8) >> 12, (p.y + j * 8) >> 12);
      while (st.size() < g.nodes.size()) st.push_back({});
    }
    int ways = 0;
    if (mode == Drive) for (uint32_t e = g.nodes[n].first; e != kNone; e = g.edges[e].next) ways += g.edges[e].kind != Motorway && g.edges[e].kind != Ramp && g.edges[e].kind != Cross;
    for (uint32_t e = g.nodes[n].first; e != kNone; e = g.edges[e].next) {
      const Edge& x = g.edges[e];
      if (x.cost >= kInf || st[x.to].done || (st[n].via != kNone && e == (st[n].via ^ 1))) continue;
      float c = st[n].cost + x.cost + (ways > 2 ? 4 : 0);  // lights, signs, turning
      if (climb > 0 && tools.height) {
        const float h0 = g.height(n), h1 = g.height(x.to);
        if (h0 > kNoHeight && h1 > kNoHeight) c += climb * std::max(0.f, h1 - h0 - .02f * x.len);  // the terrain grid is too rough for less
      }
      if (c >= st[x.to].cost) continue;
      st[x.to].cost = c; st[x.to].via = e;
      open.push({c + g.meters(g.nodes[x.to].p, goal) * quick, x.to});
    }
  }
  if (!st[b].done) { res.stopped = g.full; return res; }
  std::vector<uint32_t> way;
  for (uint32_t n = b; n != a; n = g.edges[st[n].via ^ 1].to) way.push_back(st[n].via);
  std::reverse(way.begin(), way.end());
  std::vector<Leg> legs;
  res.meters = res.seconds = 0;
  res.points.clear();
  Pos was = g.nodes[a].p;
  auto add = [&](Pos p) { if (res.points.empty() || p.x != was.x || p.y != was.y) res.points.push_back(geo::toLatLon(p.x / kWorld, p.y / kWorld)); was = p; };
  add(was);
  uint32_t at = a;
  for (size_t i = 0; i < way.size(); i++) {
    const uint32_t e = way[i];
    const Edge& x = g.edges[e];
    int ways = 0, exits = 0;
    for (uint32_t k = g.nodes[at].first; k != kNone; k = g.edges[k].next) if (g.edges[k].cost < kInf || g.edges[k ^ 1].cost < kInf) { ways++; exits += g.edges[k].cost < kInf && g.edges[k].kind != Cross; }
    legs.push_back({{g.nodes[at].p}, x.len, x.kind, &g.text[x.name], ways > 2 && exits > 1});
    for (uint32_t k = 0; k < x.count; k++) legs.back().pts.push_back(g.bends[x.bends + (e & 1 ? x.count - 1 - k : k)]);
    legs.back().pts.push_back(g.nodes[x.to].p);
    for (auto& p : legs.back().pts) add(p);
    res.meters += x.len;
    res.seconds += x.time + (mode == Drive && ways > 2 && x.kind != Motorway && x.kind != Ramp ? 4 : 0);
    if (x.kind == Cross) res.offPath += x.len;
    at = x.to;
  }
  res.steps = describe(legs, mode, g.unit);
  res.steps.push_back({res.meters, Arrive, "Arrive"});
  if (tools.height) {  // climbing along the way, ignoring wiggles of a few metres
    float since = 1e9f, ref = kNoHeight;
    for (size_t i = 0; i < res.points.size(); i++) {
      if (i) since += geo::distance(res.points[i - 1].lat, res.points[i - 1].lon, res.points[i].lat, res.points[i].lon);
      if (since < 40 && i + 1 < res.points.size()) continue;
      since = 0;
      const float h = tools.height(res.points[i].lat, res.points[i].lon);
      if (h <= kNoHeight) continue;
      if (ref <= kNoHeight) ref = h;
      else if (std::fabs(h - ref) >= 4) { (h > ref ? res.up : res.down) += std::fabs(h - ref); ref = h; }
    }
    res.seconds += climb * res.up;
  }
  res.found = true;
  return res;
}
}  // namespace

const char* name(Mode m) { static const char* const n[] = {"Walk", "Hike", "Bike", "Drive", "Transit"}; return n[m < Modes ? m : 0]; }
const char* key(Mode m) { static const char* const n[] = {"walk", "hike", "bike", "drive", "transit"}; return n[m < Modes ? m : 0]; }
float bearing(geo::LatLon a, geo::LatLon b) {
  auto p = geo::toWorld(a.lat, a.lon), q = geo::toWorld(b.lat, b.lon);
  return (float)(std::atan2(q.x - p.x, p.y - q.y) * 180 / geo::kPi);
}
Result find(const Tools& t, Mode m, geo::LatLon from, geo::LatLon to) {
  auto r = attempt(t, m, from, to, false, t.haste);
  // Out of memory: head straighter for the target. The way may be a little longer than the best one, but far less map is read.
  if (r.stopped && t.more(0)) r = attempt(t, m, from, to, false, 1.7f);
  if (!r.found && !r.stopped && m >= Bike && r.meters > (m == Drive ? 6000 : 15000) && r.meters <= kMaxMeters[m]) r = attempt(t, m, from, to, true, t.haste);
  return r;
}
}  // namespace route
