#include "route.h"
#include <algorithm>
#include <cmath>
#include <queue>
#include "mvt.h"

namespace route {
namespace {
constexpr int Z = 15;                       // positions are whole numbers: 4096 steps per zoom 15 tile, about 0.25 m
constexpr double kWorld = 4096.0 * (1 << Z);
constexpr uint32_t kNone = ~0u;
constexpr float kInf = 1e30f;

struct Pos { int32_t x, y; };
struct Pt2 { float x, y; };
struct Node { Pos p; uint32_t first = kNone, sameCell = kNone; bool border = false; };
// Edges are stored as pairs: e and e^1 are the two directions. Bends between the ends are kept once, in the even one's order.
struct Edge { uint32_t to, next, bends; uint32_t count; float len, cost; };

// Walking preference for a kind of way; 0 means not on foot.
float effort(std::string_view k, std::string_view d, std::string_view access) {
  if (access == "no") return 0;
  float f = 0;
  if (k == "path") f = d == "sidewalk" || d == "crossing" ? 0 : d == "via_ferrata" ? 0 : d == "steps" ? 1.3f : 1.f;  // sidewalks repeat the street beside them
  else if (k == "minor_road") f = 1.1f;
  else if (k == "major_road") f = 1.3f;
  else if (k == "highway" && d == "trunk") f = 2.f;
  return access == "private" ? f * 3 : f;
}

struct Graph {
  const TileFn& tile;
  const std::function<bool()>& room;
  double unit;  // metres per step
  std::vector<Node> nodes;
  std::vector<Edge> edges;
  std::vector<Pos> bends;
  std::vector<uint32_t> cells = std::vector<uint32_t>(4096, kNone);  // first node per hashed cell; one block, because small ones would use up internal memory
  std::vector<uint64_t> asked, loaded;
  bool full = false;

  float meters(Pos a, Pos b) const { return (float)(std::hypot((double)a.x - b.x, (double)a.y - b.y) * unit); }
  static uint32_t cell(int32_t x, int32_t y) { uint32_t h = (uint32_t)(x >> 4) * 73856093u ^ (uint32_t)(y >> 4) * 19349663u; return (h ^ h >> 15) & 4095; }
  uint32_t node(Pos p, int reach) {
    uint32_t best = kNone;
    double bd = reach * (double)reach + 0.5;
    for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
      for (uint32_t n = cells[cell(p.x + i * 16, p.y + j * 16)]; n != kNone; n = nodes[n].sameCell) {
        double dx = nodes[n].p.x - p.x, dy = nodes[n].p.y - p.y, d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best = n; }
      }
    }
    if (best != kNone) return best;
    uint32_t& head = cells[cell(p.x, p.y)];
    nodes.push_back({p, kNone, head});
    head = (uint32_t)nodes.size() - 1;
    return (uint32_t)nodes.size() - 1;
  }
  void connect(uint32_t a, uint32_t b, const Pos* mid, uint32_t n, float factor) {
    float len = 0;
    Pos q = nodes[a].p;
    for (uint32_t i = 0; i < n; i++) { len += meters(q, mid[i]); q = mid[i]; }
    len += meters(q, nodes[b].p);
    const uint32_t at = (uint32_t)bends.size(), e = (uint32_t)edges.size();
    bends.insert(bends.end(), mid, mid + n);
    edges.push_back({b, nodes[a].first, at, n, len, len * factor});
    nodes[a].first = e;
    edges.push_back({a, nodes[b].first, at, n, len, len * factor});
    nodes[b].first = e + 1;
  }

  struct Line { uint32_t first, count; float factor; int8_t level; };
  struct Seg { float ax, ay, bx, by; uint32_t line, index; };
  struct Cut { uint32_t line; float pos; uint32_t node; };

  void load(int x15, int y15) {
    if (x15 < 0 || y15 < 0 || x15 >= 1 << Z || y15 >= 1 << Z) return;
    const uint64_t want = (uint64_t)x15 << 32 | (uint32_t)y15;
    if (std::find(asked.begin(), asked.end(), want) != asked.end()) return;
    asked.push_back(want);
    if (full || !room()) { full = true; return; }
    int dz = 0;
    auto data = tile(Z, (uint32_t)x15, (uint32_t)y15, dz);
    if (!data || dz > 2) return;  // coarser tiles leave out most paths
    const uint32_t tx = (uint32_t)x15 >> dz, ty = (uint32_t)y15 >> dz;
    const uint64_t key = (uint64_t)dz << 60 | (uint64_t)tx << 30 | ty;
    if (std::find(loaded.begin(), loaded.end(), key) != loaded.end()) return;
    loaded.push_back(key);
    std::vector<mvt::Layer> layers;
    mvt::parseTile(data->data(), data->size(), layers);
    for (auto& l : layers) if (l.name == "roads") roads(l, dz, tx, ty);
  }

  void roads(const mvt::Layer& l, int dz, uint32_t tx, uint32_t ty) {
    const float E = (float)l.extent, near = 3.5f;  // tile simplification moves points by up to about two units
    const double scale = 4096.0 * (1 << dz) / l.extent, ox = tx * 4096.0 * (1 << dz), oy = ty * 4096.0 * (1 << dz);
    const int reach = (int)std::ceil(3 * scale);
    std::vector<Pt2> pts;
    std::vector<Line> lines;
    const int kk = l.key("kind"), dk = l.key("kind_detail"), bk = l.key("is_bridge"), tk = l.key("is_tunnel"), ak = l.key("access");
    mvt::eachFeature(l, [&](const mvt::Feature& f) {
      if (f.type != 2) return;
      auto s = [&](int k) { auto* v = f.get(l, k); return v ? v->s : std::string_view(); };
      auto on = [&](int k) { auto* v = f.get(l, k); return v && (v->n != 0 || v->s == "true" || v->s == "yes"); };
      const float factor = effort(s(kk), s(dk), s(ak));
      if (factor == 0) return;
      const int8_t level = on(bk) ? 1 : on(tk) ? -1 : 0;
      float px = 0, py = 0;
      bool open = false;
      auto start = [&](float x, float y) { lines.push_back({(uint32_t)pts.size(), 1, factor, level}); pts.push_back({x, y}); open = true; };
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
      uint32_t n = node(global(x, y), reach);
      if (x <= 0.01f || y <= 0.01f || x >= E - 0.01f || y >= E - 0.01f) nodes[n].border = true;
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
      connect(a.node, b.node, mid.data(), (uint32_t)mid.size(), ln.factor);
    }
  }
  // Joins a position to the closest ways around it. Several, because the closest may be a path that leads nowhere.
  uint32_t attach(Pos p) {
    const int tx = p.x >> 12, ty = p.y >> 12, fx = p.x & 4095, fy = p.y & 4095;
    uint32_t me = kNone;
    for (int r = 0; r <= 2 && me == kNone; r++) {
      for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) load(tx + i, ty + j);
      if (!r) { const int sx = fx < 800 ? -1 : fx > 3296 ? 1 : 0, sy = fy < 800 ? -1 : fy > 3296 ? 1 : 0; load(tx + sx, ty); load(tx, ty + sy); load(tx + sx, ty + sy); }
      struct Hit { float d; uint32_t edge, leg; Pos at; };
      std::vector<Hit> hits;
      for (uint32_t e = 0; e < edges.size(); e += 2) {
        if (edges[e].cost >= kInf) continue;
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
        if (h.d < 1500) hits.push_back(h);
      }
      if (hits.empty()) continue;
      std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.d < b.d; });
      nodes.push_back({p});  // not in the lookup table: nothing else may join here by accident
      me = (uint32_t)nodes.size() - 1;
      const float limit = hits[0].d + 60;
      for (size_t i = 0; i < hits.size() && i < 8 && hits[i].d <= limit; i++) {
        const uint32_t e = hits[i].edge, a = edges[e + 1].to, b = edges[e].to;
        const float factor = edges[e].len > 0 ? edges[e].cost / edges[e].len : 1;
        std::vector<Pos> m(bends.begin() + edges[e].bends, bends.begin() + edges[e].bends + edges[e].count);
        nodes.push_back({hits[i].at});
        const uint32_t n = (uint32_t)nodes.size() - 1;
        connect(a, n, m.data(), hits[i].leg, factor);
        connect(n, b, m.data() + hits[i].leg, (uint32_t)m.size() - hits[i].leg, factor);
        edges[e].cost = edges[e + 1].cost = kInf;  // replaced by its two halves
        connect(me, n, nullptr, 0, 3);             // cross-country, so keep it short
      }
    }
    return me;
  }
};
Pos toPos(geo::LatLon l) { auto w = geo::toWorld(l.lat, l.lon); return {(int32_t)(w.x * kWorld), (int32_t)(w.y * kWorld)}; }
}  // namespace

Result find(const TileFn& tile, geo::LatLon from, geo::LatLon to, const std::function<bool(float)>& more, const std::function<bool()>& room) {
  Result res;
  res.points = {from, to};
  res.meters = geo::distance(from.lat, from.lon, to.lat, to.lon);
  if (res.meters > 60000) return res;
  Graph g{tile, room, geo::kEquator * std::cos((from.lat + to.lat) / 2 * geo::kPi / 180) / kWorld};
  const uint32_t a = g.attach(toPos(from)), b = a == kNone ? kNone : g.attach(toPos(to));
  if (b == kNone) { res.stopped = g.full; return res; }
  const Pos goal = g.nodes[b].p;
  const float whole = std::max(1.f, g.meters(g.nodes[a].p, goal));
  struct State { float cost = kInf; uint32_t via = kNone; bool done = false; };
  std::vector<State> st(g.nodes.size());
  using Item = std::pair<float, uint32_t>;
  std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
  st[a].cost = 0;
  open.push({whole, a});
  uint32_t steps = 0;
  float closest = whole;
  while (!open.empty()) {
    const uint32_t n = open.top().second;
    open.pop();
    if (st[n].done) continue;
    st[n].done = true;
    if (n == b) break;
    closest = std::min(closest, g.meters(g.nodes[n].p, goal));
    if (++steps % 64 == 0 && !more(1 - closest / whole)) { res.stopped = true; return res; }
    if (g.nodes[n].border) {  // the way goes on in the next tile
      const Pos p = g.nodes[n].p;
      for (int j = -1; j <= 1; j += 2) for (int i = -1; i <= 1; i += 2) g.load((p.x + i * 8) >> 12, (p.y + j * 8) >> 12);
      st.resize(g.nodes.size());
    }
    for (uint32_t e = g.nodes[n].first; e != kNone; e = g.edges[e].next) {
      const Edge& x = g.edges[e];
      const float c = st[n].cost + x.cost;
      if (x.cost >= kInf || c >= st[x.to].cost) continue;
      st[x.to].cost = c; st[x.to].via = e; st[x.to].done = false;
      open.push({c + g.meters(g.nodes[x.to].p, goal), x.to});
    }
  }
  if (!st[b].done) { res.stopped = g.full; return res; }
  std::vector<Pos> back;
  res.meters = 0;
  for (uint32_t n = b; n != a;) {
    const uint32_t e = st[n].via;
    const Edge& x = g.edges[e];
    back.push_back(g.nodes[n].p);
    for (uint32_t k = 0; k < x.count; k++) back.push_back(g.bends[x.bends + (e & 1 ? k : x.count - 1 - k)]);
    res.meters += x.len;
    if (n == b || g.edges[e ^ 1].to == a) res.offPath += x.len;
    n = g.edges[e ^ 1].to;
  }
  back.push_back(g.nodes[a].p);
  res.points.clear();
  for (size_t i = back.size(); i--;) if (res.points.empty() || back[i].x != back[i + 1].x || back[i].y != back[i + 1].y) res.points.push_back(geo::toLatLon(back[i].x / kWorld, back[i].y / kWorld));
  res.found = true;
  return res;
}
}  // namespace route
