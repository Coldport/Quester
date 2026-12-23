#include "nearby.h"
#include <algorithm>
#include <cmath>
#include "geo.h"
#include "mvt.h"

namespace nearby {
namespace {
struct Row { const char* kind; Kind group; const char* what; };
const Row kPois[] = {
    {"drinking_water", Water, "Drinking water"}, {"water_point", Water, "Drinking water"}, {"spring", Water, "Spring, treat before drinking"},
    {"alpine_hut", Shelter, "Hut"}, {"wilderness_hut", Shelter, "Wilderness hut"}, {"shelter", Shelter, "Shelter"}, {"camp_site", Shelter, "Campsite"},
    {"hotel", Shelter, "Hotel"}, {"hostel", Shelter, "Hostel"}, {"guest_house", Shelter, "Guest house"}, {"motel", Shelter, "Motel"},
    {"supermarket", Food, "Supermarket"}, {"convenience", Food, "Shop"}, {"deli", Food, "Deli"}, {"greengrocer", Food, "Greengrocer"}, {"bakery", Food, "Bakery"},
    {"restaurant", Food, "Restaurant"}, {"cafe", Food, "Cafe"}, {"fast_food", Food, "Fast food"}, {"pub", Food, "Pub"},
    {"hospital", Medical, "Hospital"}, {"clinic", Medical, "Clinic"}, {"doctors", Medical, "Doctor"}, {"pharmacy", Medical, "Pharmacy"},
    {"ranger_station", Medical, "Ranger station"}, {"fire_station", Medical, "Fire station"}, {"police", Medical, "Police"}, {"defibrillator", Medical, "Defibrillator"},
    {"toilets", Toilets, "Toilets"}, {"parking", Parking, "Parking"}, {"trailhead", Parking, "Trailhead"},
    {"station", Transit, "Station"}, {"subway_entrance", Transit, "Station entrance"}, {"bus_stop", Transit, "Bus stop"}, {"halt", Transit, "Station"}, {"ferry_terminal", Transit, "Ferry"},
    {"park", Parks, "Park"}, {"national_park", Parks, "National park"}, {"nature_reserve", Parks, "Nature reserve"}, {"garden", Parks, "Garden"},
    {"peak", Peaks, "Peak"}, {"volcano", Peaks, "Volcano"}, {"saddle", Peaks, "Saddle"},
    {"viewpoint", Views, "Viewpoint"}, {"waterfall", Views, "Waterfall"}, {"attraction", Views, "Sight"}};

std::string_view text(const mvt::Value* v) { return v ? v->s : std::string_view(); }

struct Finder {
  Kind kind;
  double lat, lon;
  std::vector<Place> found;
  // The tile being read: where the user is in its units, and metres per unit.
  double ux = 0, uy = 0, unit = 0;
  int z = 0;
  uint32_t tx = 0, ty = 0;
  double extent = 4096;

  void add(std::string_view name, const char* what, double x, double y) {
    float d = (float)(std::hypot(x - ux, y - uy) * unit);
    if (found.size() >= kMax && d >= found.back().dist) return;
    std::string n = name.empty() ? what : std::string(name.substr(0, 60));
    if (name.empty()) if (auto c = n.find(','); c != std::string::npos) n.resize(c);
    const bool line = kind == Roads || kind == Trails;
    for (auto it = found.begin(); it != found.end(); ++it) {
      if (it->name != n) continue;
      // A long road or stream is one entry; two unnamed taps are two places.
      auto g = at(x, y);
      bool same = line || (!name.empty() && (kind == Water || geo::distance(g.lat, g.lon, it->lat, it->lon) < 200)) || geo::distance(g.lat, g.lon, it->lat, it->lon) < 25;
      if (!same) continue;
      if (it->dist <= d) return;
      found.erase(it);
      break;
    }
    auto g = at(x, y);
    Place p{n, what, g.lat, g.lon, d, geo::bearing(lat, lon, g.lat, g.lon)};
    found.insert(std::upper_bound(found.begin(), found.end(), d, [](float v, const Place& q) { return v < q.dist; }), std::move(p));
    if (found.size() > kMax) found.pop_back();
  }
  geo::LatLon at(double x, double y) const { double n = (double)(1u << z); return geo::toLatLon((tx + x / extent) / n, (ty + y / extent) / n); }

  // Nearest point on a line or shore. Only the part inside the tile counts: polygons are cut off along the tile's edge.
  bool nearest(const mvt::Feature& f, double& bx, double& by) const {
    double best = 1e30, px = 0, py = 0, sx = 0, sy = 0;
    auto seg = [&](double ax, double ay, double cx, double cy) {
      double dx = cx - ax, dy = cy - ay, t0 = 0, t1 = 1;
      const double p[4] = {-dx, dx, -dy, dy}, q[4] = {ax, extent - ax, ay, extent - ay};
      for (int i = 0; i < 4; i++) {
        if (p[i] == 0) { if (q[i] < 0) return; continue; }
        double r = q[i] / p[i];
        if (p[i] < 0) t0 = std::max(t0, r); else t1 = std::min(t1, r);
      }
      if (t0 > t1) return;
      double l = dx * dx + dy * dy, t = l > 0 ? ((ux - ax) * dx + (uy - ay) * dy) / l : 0;
      t = std::min(std::max(t, t0), t1);
      double x = ax + dx * t, y = ay + dy * t, d = (x - ux) * (x - ux) + (y - uy) * (y - uy);
      if (d < best) { best = d; bx = x; by = y; }
    };
    mvt::eachCommand(f.geom, [&](int x, int y) { px = sx = x; py = sy = y; }, [&](int x, int y) { seg(px, py, x, y); px = x; py = y; }, [&] { seg(px, py, sx, sy); });
    return best < 1e30;
  }
  void point(const mvt::Layer& l, const mvt::Feature& f, std::string_view name, const char* what) {
    mvt::eachCommand(f.geom, [&](int x, int y) { if (x >= 0 && y >= 0 && x < extent && y < extent) add(name, what, x, y); }, [](int, int) {}, [] {});
    (void)l;
  }

  void read(const std::vector<uint8_t>& data, int tz, uint32_t x, uint32_t y) {
    z = tz; tx = x; ty = y;
    std::vector<mvt::Layer> layers;
    mvt::parseTile(data.data(), data.size(), layers);
    auto w = geo::toWorld(lat, lon);
    const double n = (double)(1u << z);
    for (auto& l : layers) {
      const bool pois = l.name == "pois", roads = l.name == "roads" && (kind == Roads || kind == Trails), water = l.name == "water" && kind == Water, places = l.name == "places" && kind == Towns;
      if (!(pois && kind != Roads && kind != Trails && kind != Towns) && !roads && !water && !places) continue;
      extent = l.extent;
      ux = (w.x * n - tx) * extent; uy = (w.y * n - ty) * extent;
      unit = geo::kEquator * std::cos(lat * geo::kPi / 180) / n / extent;
      const int kk = l.key("kind"), dk = l.key("kind_detail"), nk = l.key("name"), rk = l.key("ref");
      mvt::eachFeature(l, [&](const mvt::Feature& f) {
        auto k = text(f.get(l, kk)), d = text(f.get(l, dk)), name = text(f.get(l, nk));
        double bx = 0, by = 0;
        if (pois) {
          if (f.type != 1) return;
          for (auto& r : kPois) if (r.group == kind && k == r.kind) return point(l, f, name, r.what);
        } else if (places) {
          if (f.type != 1 || name.empty()) return;
          const char* what = k == "neighbourhood" || k == "macrohood" ? "Neighbourhood" : d == "city" ? "City" : d == "town" ? "Town" : d == "village" ? "Village" : d == "hamlet" ? "Hamlet" : nullptr;
          if (what) point(l, f, name, what);
        } else if (water) {
          if (f.type == 1 || k == "ocean" || k == "swimming_pool" || k == "fountain" || k == "basin" || d == "salt") return;
          const char* what = f.type == 3 ? "Lake or river, treat before drinking" : k == "river" ? "River, treat before drinking" : "Stream, treat before drinking";
          if (nearest(f, bx, by)) add(name, what, bx, by);
        } else {
          if (f.type != 2) return;
          if (name.empty()) name = text(f.get(l, rk));
          const bool path = k == "path";
          if (kind == Trails) {
            if (!path || d == "via_ferrata" || d == "sidewalk" || d == "crossing" || d == "driveway" || d == "service" || d == "pedestrian" || (d == "steps" && name.empty()) || (d == "footway" && name.empty())) return;
            if (nearest(f, bx, by)) add(name, d == "track" ? "Track" : d == "cycleway" ? "Cycle path" : "Trail", bx, by);
          } else if (k == "minor_road" || k == "major_road" || k == "highway") {
            if (d == "service" && name.empty()) return;
            if (nearest(f, bx, by)) add(name, k == "minor_road" ? "Road" : k == "major_road" ? "Main road" : "Highway", bx, by);
          }
        }
      });
    }
  }
};
}  // namespace

std::vector<Place> find(const TileFn& tile, Kind kind, double lat, double lon, const std::function<bool(const std::vector<Place>&)>& more) {
  Finder f{kind, lat, lon, {}};
  const int z = kind == Towns ? 12 : kind == Peaks ? 14 : 15;  // peaks are all in the coarser tiles too; small parks are not
  const int rings = z == 15 ? 12 : 6;
  auto w = geo::toWorld(lat, lon);
  const double n = (double)(1 << z), size = geo::kEquator * std::cos(lat * geo::kPi / 180) / n;
  const int cx = (int)(w.x * n), cy = (int)(w.y * n);
  const double fx = w.x * n - cx, fy = w.y * n - cy, edge = std::min(std::min(fx, 1 - fx), std::min(fy, 1 - fy));
  std::vector<uint64_t> seen;  // a coarser tile answers for several of ours
  for (int r = 0; r <= rings; r++) {
    for (int y = cy - r; y <= cy + r; y++) for (int x = cx - r; x <= cx + r; x += (y == cy - r || y == cy + r || !r) ? 1 : 2 * r) {
      if (x < 0 || y < 0 || x >= (int)n || y >= (int)n) continue;
      int dz = 0;
      auto d = tile(z, (uint32_t)x, (uint32_t)y, dz);
      if (!d) continue;
      const uint32_t tx = (uint32_t)x >> dz, ty = (uint32_t)y >> dz;
      const uint64_t key = (uint64_t)(z - dz) << 58 | (uint64_t)tx << 29 | ty;
      if (std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
      seen.push_back(key);
      f.read(*d, z - dz, tx, ty);
      if (r && !more(f.found)) return f.found;
    }
    if (!more(f.found)) break;
    // Enough, and nothing unseen can be closer than these?
    if (f.found.size() >= 8 && f.found[7].dist <= (r + edge) * size) break;
  }
  return f.found;
}
const char* direction(float b) {
  static const char* n[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  return n[(int)std::floor(b / 45 + 0.5f) & 7];
}
}  // namespace nearby
