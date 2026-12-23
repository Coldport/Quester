// Place search and routing on small hand-made maps.
#include <cmath>
#include <cstring>
#include <cstdio>
#include <map>
#include "../../firmware/quester/src/core/transit.h"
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
static route::Result go(geo::LatLon a, geo::LatLon b, route::Mode m = route::Walk, route::HeightFn h = nullptr) { return route::find({get, [](float) { return true; }, [](size_t) { return true; }, h}, m, a, b); }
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
  auto c = route::find({get, [](float) { return true; }, [](size_t) { return false; }, nullptr}, route::Walk, at(500, 2050), at(3500, 2000));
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
  // A block: the direct street is one-way against us, the way around is open.
  world.clear();
  const std::pair<std::string, std::string> one{"oneway", "yes"};
  auto named = [](const char* n) { return std::pair<std::string, std::string>{"name", n}; };
  world[0].add("roads", 2, {{3000, 2000}, {1000, 2000}}, {road, one, named("Mill Street")});
  world[0].add("roads", 2, {{1000, 2000}, {1000, 1000}}, {road, named("West Street")});
  world[0].add("roads", 2, {{1000, 1000}, {3000, 1000}}, {road, named("North Street")});
  world[0].add("roads", 2, {{3000, 1000}, {3000, 2000}}, {road, named("East Street")});
  world[0].add("roads", 2, {{3000, 2000}, {3000, 3000}}, {road, named("East Street")});
  world[0].add("roads", 2, {{1000, 2000}, {1000, 3000}}, {road, named("West Street")});
  auto foot = go(at(1000, 2900), at(3000, 2900)), car = go(at(1000, 2900), at(3000, 2900), route::Drive), home = go(at(3000, 2900), at(1000, 2900), route::Drive);
  CHECK(foot.found); CHECK(near(foot.meters, 3800 * unit));
  CHECK(car.found); CHECK(near(car.meters, 5800 * unit));
  CHECK(home.found); CHECK(near(home.meters, 3800 * unit));
  CHECK(car.seconds < foot.seconds);
  CHECK(foot.steps.size() == 4);
  if (foot.steps.size() == 4) {
    CHECK(foot.steps[0].text == "Head north on West Street"); CHECK(foot.steps[1].text == "Turn right onto Mill Street"); CHECK(foot.steps[1].turn == route::Right);
    CHECK(foot.steps[2].text == "Turn right onto East Street"); CHECK(near(foot.steps[1].at, 900 * unit)); CHECK(foot.steps[3].turn == route::Arrive);
  }
  if (home.steps.size() > 1) CHECK(home.steps[1].text == "Turn left onto Mill Street");
  // Cars keep off paths and private ground; bikes prefer the cycle path; nobody but cars takes the motorway.
  world.clear();
  world[0].add("roads", 2, {{500, 2000}, {3500, 2000}}, {path});
  CHECK(go(at(600, 2000), at(3400, 2000), route::Hike).found); CHECK(!go(at(600, 2000), at(3400, 2000), route::Drive).found);
  world.clear();
  world[0].add("roads", 2, {{500, 2000}, {3500, 2000}}, {{"kind", "major_road"}, {"kind_detail", "primary"}, named("Highway 1")});
  world[0].add("roads", 2, {{500, 2000}, {500, 1700}, {3500, 1700}, {3500, 2000}}, {{"kind", "path"}, {"kind_detail", "cycleway"}, named("Greenway")});
  auto bike = go(at(505, 2000), at(3495, 2000), route::Bike), big = go(at(505, 2000), at(3495, 2000), route::Drive);
  CHECK(bike.found); CHECK(bike.meters > 3400 * unit); CHECK(big.found); CHECK(near(big.meters, 2990 * unit));
  world.clear();
  world[0].add("roads", 2, {{500, 2000}, {3500, 2000}}, {{"kind", "highway"}, {"kind_detail", "motorway"}});
  world[0].add("roads", 2, {{500, 2000}, {500, 2300}}, {road}); world[0].add("roads", 2, {{3500, 2000}, {3500, 2300}}, {road});
  CHECK(!go(at(500, 2250), at(3500, 2250)).found); CHECK(!go(at(500, 2250), at(3500, 2250), route::Bike).found); CHECK(go(at(500, 2250), at(3500, 2250), route::Drive).found);
  // A plaza whose paths do not touch the street beside it.
  world.clear();
  world[0].add("roads", 2, {{500, 2000}, {3500, 2000}}, {road});
  for (int k = 0; k < 12; k++) world[0].add("roads", 2, {{2900 + k * 10, 2100}, {2900 + k * 10, 2300}}, {path});
  world[0].add("roads", 2, {{2900, 2200}, {3010, 2200}}, {path});
  auto plaza = go(at(600, 2000), at(2955, 2250));
  CHECK(plaza.found); CHECK(plaza.meters < 3200 * unit);
  // The halves of a road meet a little apart on the edge between two tiles.
  world.clear();
  world[0].add("roads", 2, {{1000, 2000}, {4096, 2000}}, {road});
  world[1].add("roads", 2, {{0, 2009}, {3000, 2009}}, {road});
  CHECK(go(at(1100, 2000), at(2900, 2009, 1), route::Drive).found);
  // Over the hill or around it.
  world.clear();
  world[0].add("roads", 2, {{500, 2000}, {2000, 2000}}, {path}); world[0].add("roads", 2, {{2000, 2000}, {3500, 2000}}, {path});
  world[0].add("roads", 2, {{500, 2000}, {500, 2600}, {3500, 2600}, {3500, 2000}}, {path});
  const geo::LatLon top = at(2000, 2000);
  auto hill = [&](double la, double lo) { return std::max(0.f, 300 - geo::distance(la, lo, top.lat, top.lon) * 1.5f); };
  auto flat = go(at(505, 2000), at(3495, 2000), route::Hike), around = go(at(505, 2000), at(3495, 2000), route::Hike, hill), over = go(at(505, 2000), at(2000, 2000), route::Hike, hill);
  CHECK(near(flat.meters, 2990 * unit)); CHECK(around.meters > 4000 * unit); CHECK(over.up > 200); CHECK(over.seconds > over.meters / 1.3f + 1000);
  // Public transport: a metro that is worth taking, with a change to a bus, and a trip too short for it.
  {
    transit::Data d;
    d.text.push_back(0);
    auto put = [&](const char* s) { uint32_t o = (uint32_t)d.text.size(); while (*s) d.text.push_back(*s++); d.text.push_back(0); return o; };
    auto stop = [&](int tx, const char* n) { d.stops.push_back({transit::toPos(at(2000, 2000, tx)), put(n)}); };
    stop(0, "Oak"); stop(2, "Elm"); stop(4, "Ash"); stop(6, "Fir"); stop(8, "Yew");
    d.calls = {{0, 0, 0, 0}, {1, 0, 0, 150}, {2, 0, 0, 150}, {2, 0, 0, 0}, {3, 0, 0, 200}, {4, 0, 0, 200}};
    d.lines = {{put("M1"), put("Ash"), 0, 3, transit::Metro, 5}, {put("7"), put("Yew"), 3, 3, transit::Bus, 10}};
    transit::Trip t;
    CHECK(transit::plan(d, at(2000, 2300), at(2000, 2300, 8), [] { return true; }, t));
    int rides = 0; for (auto& l : t.legs) rides += l.ride;
    CHECK(rides == 2); CHECK(t.seconds > 700 && t.seconds < 2400);
    CHECK(!transit::plan(d, at(2000, 2300, 8), at(2000, 2300), [] { return true; }, t));  // nothing runs back
    CHECK(!transit::plan(d, at(2000, 2000), at(2300, 2000), [] { return true; }, t));
    world.clear();
    auto r = transit::find(d, {get, [](float) { return true; }, [](size_t) { return true; }, nullptr}, at(2000, 2300), at(2000, 2300, 8));
    CHECK(r.found); bool a = false, b = false, c = false;
    for (auto& s : r.steps) { a |= s.text == "Take metro M1 toward Ash"; b |= s.text == "Take bus 7 toward Yew"; c |= s.text == "Get off at Ash, 2 stops"; }
    CHECK(a); CHECK(b); CHECK(c);
    FILE* f = tmpfile(); transit::Data e; CHECK(d.save(f)); rewind(f); CHECK(e.load(f, 100000)); CHECK(e.calls.size() == 6 && !strcmp(e.str(e.stops[4].name), "Yew")); rewind(f); CHECK(!e.load(f, 50)); rewind(f); CHECK(e.load(f, 100000, false)); CHECK(e.shapes.empty() && e.shapeAt > 0 && e.calls.size() == 6); fclose(f);
    f = tmpfile(); auto bad2 = d; bad2.calls[1].stop = 99; bad2.save(f); rewind(f); CHECK(!e.load(f, 100000)); fclose(f);
  }
  puts(bad ?
 "FAILED" : "ALL PASS");
  return bad != 0;
}
