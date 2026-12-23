// Place search and routing on small hand-made maps.
#include <cmath>
#include <cstdio>
#include <map>
#include "../../firmware/quester/src/core/route.h"
static int bad = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); bad++; } } while (0)
using Bytes = std::vector<uint8_t>;
static void var(Bytes& b, uint64_t v) { while (v > 127) { b.push_back((uint8_t)(v | 128)); v >>= 7; } b.push_back((uint8_t)v); }
static void block(Bytes& b, int field, const Bytes& d) { var(b, field << 3 | 2); var(b, d.size()); b.insert(b.end(), d.begin(), d.end()); }
static void block(Bytes& b, int field, const std::string& s) { block(b, field, Bytes(s.begin(), s.end())); }
struct P { int x, y; };
struct Maker {  // a vector tile with one layer per name
  struct L { Bytes features; std::vector<std::string> keys, values; };
  std::map<std::string, L> layers;
  void add(const std::string& layer, int type, std::vector<P> pts, std::vector<std::pair<std::string, std::string>> tags) {
    L& l = layers[layer];
    Bytes t, g, f;
    for (auto& [k, v] : tags) {
      size_t i = 0;
      while (i < l.keys.size() && l.keys[i] != k) i++;
      if (i == l.keys.size()) l.keys.push_back(k);
      l.values.push_back(v); var(t, i); var(t, l.values.size() - 1);
    }
    int x = 0, y = 0;
    auto z = [&](int v) { var(g, (uint32_t)v << 1 ^ (uint32_t)(v >> 31)); };
    for (size_t i = 0; i < pts.size(); i++) { if (i == 0) var(g, 1 << 3 | 1); if (i == 1) var(g, (pts.size() - 1) << 3 | 2); z(pts[i].x - x); z(pts[i].y - y); x = pts[i].x; y = pts[i].y; }
    block(f, 2, t); var(f, 3 << 3); var(f, type); block(f, 4, g);
    block(l.features, 2, f);
  }
  std::shared_ptr<Bytes> tile() {
    auto o = std::make_shared<Bytes>();
    for (auto& [n, l] : layers) {
      Bytes b;
      block(b, 1, n);
      for (auto& k : l.keys) block(b, 3, k);
      for (auto& v : l.values) { Bytes q; if (v == "true") { var(q, 7 << 3); var(q, 1); } else block(q, 1, v); block(b, 4, q); }
      b.insert(b.end(), l.features.begin(), l.features.end());
      block(*o, 3, b);
    }
    return o;
  }
};
static const uint32_t X = 17000, Y = 11000;
static geo::LatLon at(int x, int y, int tx = 0) { return geo::toLatLon((X + tx + x / 4096.0) / 32768, (Y + y / 4096.0) / 32768); }
static std::map<uint32_t, Maker> world;
static std::shared_ptr<Bytes> get(int z, uint32_t x, uint32_t y, int& dz) { dz = 0; return z == 15 && y == Y && world.count(x - X) ? world[x - X].tile() : nullptr; }
static route::Result go(geo::LatLon a, geo::LatLon b) { return route::find(get, a, b, [](float) { return true; }, [] { return true; }); }
static bool near(float a, float b) { return std::fabs(a - b) < b * 0.02f + 2; }
int main() {
  const std::pair<std::string, std::string> road{"kind", "minor_road"}, path{"kind", "path"};
  const float unit = geo::distance(at(0, 2000).lat, at(0, 2000).lon, at(1000, 2000).lat, at(1000, 2000).lon) / 1000;
  // Two straight streets that cross without a shared point.
  world.clear();
  world[0].add("roads", 2, {{100, 2000}, {4000, 2000}}, {road});
  world[0].add("roads", 2, {{2000, 100}, {2000, 4000}}, {road});
  auto r = go(at(500, 2000), at(2000, 3500));
  CHECK(r.found); CHECK(near(r.meters, 3000 * unit)); CHECK(r.points.size() >= 3);
  // The same crossing, but one street is a bridge: no way down.
  world.clear();
  world[0].add("roads", 2, {{100, 2000}, {4000, 2000}}, {road, {"is_bridge", "true"}});
  world[0].add("roads", 2, {{2000, 100}, {2000, 4000}}, {road});
  CHECK(!go(at(500, 2000), at(2000, 3500)).found);
  // A bridge joins the road at its end. A side path stops two units short of the street, as simplified tiles do.
  world.clear();
  world[0].add("roads", 2, {{100, 2000}, {1500, 2000}}, {road});
  world[0].add("roads", 2, {{1500, 2000}, {2500, 2000}}, {road, {"is_bridge", "true"}});
  world[0].add("roads", 2, {{2500, 2000}, {4000, 2000}}, {road});
  world[0].add("roads", 2, {{3000, 2002}, {3000, 3000}}, {path});
  r = go(at(500, 2000), at(3000, 2800));
  CHECK(r.found); CHECK(near(r.meters, 3300 * unit)); CHECK(r.offPath < 2);
  r = go(at(500, 2000), at(3400, 2800)); CHECK(r.found); CHECK(near(r.offPath, 400 * unit));
  // Over a tile border, where both tiles carry a bit of each other's roads and round differently.
  world.clear();
  world[0].add("roads", 2, {{1000, 2000}, {4096, 2000}, {4200, 2000}}, {road});
  world[1].add("roads", 2, {{-100, 2001}, {0, 2001}, {3000, 2001}}, {road});
  r = go(at(1500, 2000), at(2000, 2001, 1));
  CHECK(r.found); CHECK(near(r.meters, (4096 - 1500 + 2000) * unit));
  // Motorways and closed roads are not for walking; via ferratas are climbing routes.
  for (auto t : {std::vector<std::pair<std::string, std::string>>{{"kind", "highway"}, {"kind_detail", "motorway"}}, {{"kind", "minor_road"}, {"access", "no"}}, {{"kind", "other"}, {"kind_detail", "via_ferrata"}}}) {
    world.clear(); world[0].add("roads", 2, {{100, 2000}, {4000, 2000}}, t);
    CHECK(!go(at(500, 2000), at(3500, 2000)).found);
  }
  // Start and goal on the same stretch, in both directions, and a dead island closer than the real path.
  world.clear();
  world[0].add("roads", 2, {{100, 2000}, {2000, 2100}, {4000, 2000}}, {path});
  world[0].add("roads", 2, {{480, 2060}, {520, 2060}}, {path});
  r = go(at(500, 2050), at(3500, 2000)); CHECK(r.found); CHECK(r.meters < 3300 * unit);
  auto q = go(at(3500, 2000), at(500, 2050)); CHECK(q.found); CHECK(near(q.meters, r.meters));
  CHECK(std::fabs(r.points.front().lat - at(500, 2050).lat) < 1e-5); CHECK(std::fabs(r.points.back().lon - at(3500, 2000).lon) < 1e-5);
  // Cancel and out-of-memory give the straight line and say so.
  auto c = route::find(get, at(500, 2050), at(3500, 2000), [](float) { return true; }, [] { return false; });
  CHECK(!c.found); CHECK(c.stopped); CHECK(c.points.size() == 2);

  // Search: order, merging, and shores that are only the cut-off edge of a tile.
  world.clear();
  world[0].add("pois", 1, {{2100, 2000}}, {{"kind", "drinking_water"}});
  world[0].add("pois", 1, {{2050, 2000}}, {{"kind", "tree"}});
  world[0].add("water", 2, {{2500, 100}, {2500, 4000}}, {{"kind", "stream"}, {"name", "Mill Brook"}});
  world[0].add("water", 2, {{100, 3500}, {2500, 3500}}, {{"kind", "stream"}, {"name", "Mill Brook"}});
  world[0].add("water", 3, {{2000, -80}, {4000, -80}, {4000, -20}, {2000, -20}}, {{"kind", "water"}});
  world[0].add("water", 3, {{0, 1900}, {10, 1900}, {10, 2100}, {0, 2100}}, {{"kind", "ocean"}});
  auto me = at(2000, 2000);
  auto f = nearby::find(get, nearby::Water, me.lat, me.lon, [](auto&) { return true; });
  CHECK(f.size() == 2);
  if (f.size() == 2) { CHECK(f[0].name == "Drinking water"); CHECK(near(f[0].dist, 100 * unit)); CHECK(f[1].name == "Mill Brook"); CHECK(near(f[1].dist, 500 * unit)); CHECK(std::string(nearby::direction(f[1].bearing)) == "E"); }
  CHECK(nearby::find(get, nearby::Food, me.lat, me.lon, [](auto&) { return true; }).empty());
  puts(bad ? "FAILED" : "ALL PASS");
  return bad != 0;
}
