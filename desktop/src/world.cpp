#include "world.h"
#include "platform.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <list>
#include <map>
#include <set>
#include <thread>
#include "../../firmware/quester/src/core/geo.h"
#include "../../firmware/quester/src/core/inflate.h"
#include "http.h"
#include "json.h"
namespace world {
static std::string cache, build_;
struct Remote : pmtiles::Source {
  std::string url;
  std::atomic<bool>* cancel = nullptr;
  bool read(uint64_t off, uint32_t len, uint8_t* d) override {
    std::string b;
    http::Opt o; o.off = off; o.len = len; o.cancel = cancel;
    if (!http::get(url, b, o)) return false;
    memcpy(d, b.data(), len);
    return true;
  }
};
static Remote remote;
static pmtiles::Reader planet;
static std::mutex planetMx, memMx;
static bool opened = false;
static time_t lastTry = 0;

static bool readFile(const std::string& p, std::string& o) {
  FILE* f = fopen(p.c_str(), "rb");
  if (!f) return false;
  char b[65536]; size_t n; o.clear();
  while ((n = fread(b, 1, sizeof b, f))) o.append(b, n);
  fclose(f);
  return true;
}
static void writeFile(const std::string& p, const void* d, size_t n) {  // atomic: several threads may race
  std::string t = p + "." + std::to_string(std::hash<std::thread::id>()(std::this_thread::get_id()));
  if (FILE* f = fopen(t.c_str(), "wb")) { bool ok = fwrite(d, 1, n, f) == n; if (fclose(f) || !ok || !platform::replace(t, p)) unlink(t.c_str()); }
}
void init(const std::string& dir) { cache = dir; platform::makeDir(dir); }

static bool openPlanet() {  // planetMx held
  if (opened) return true;
  if (time(nullptr) - lastTry < 4) return false;
  for (int d = 0; d < 7; d++) {  // daily builds appear mid-morning UTC
    time_t t = time(nullptr) - d * 86400;
    char u[80], n[12];
    strftime(n, sizeof n, "%Y%m%d", gmtime(&t));
    snprintf(u, sizeof u, "https://build.protomaps.com/%s.pmtiles", n);
    remote.url = u;
    std::string b; http::Opt o; o.len = 127;
    long s = http::request(u, b, o);
    if (s == 206 && planet.open(&remote)) { build_ = n; platform::makeDir(cache + "/" + n); opened = true; return true; }
    if (s != 404) break;
  }
  lastTry = time(nullptr);
  return false;
}

Bytes Source::tile(int z, uint32_t x, uint32_t y, int& dz) {
  static std::list<std::pair<uint64_t, Bytes>> mem;
  dz = std::max(0, z - 15);
  z -= dz; x >>= dz; y >>= dz;
  uint64_t id = pmtiles::tileId(z, x, y), off; uint32_t len;
  {
    std::lock_guard<std::mutex> g(memMx);
    for (auto i = mem.begin(); i != mem.end(); ++i) if (i->first == id) { mem.splice(mem.begin(), mem, i); return i->second; }
  }
  std::string url, dir, raw;
  {
    std::lock_guard<std::mutex> g(planetMx);
    if (!openPlanet()) { failed = true; return nullptr; }
    if (!planet.findId(id, off, len)) { failed = failed || planet.failed(); return nullptr; }
    url = remote.url; dir = cache + "/" + build_ + "/";
  }
  std::string file = dir + std::to_string(id);
  if (!readFile(file, raw) || raw.size() != len) {
    http::Opt o; o.off = off; o.len = len;
    if (!http::get(url, raw, o)) { failed = true; return nullptr; }
    writeFile(file, raw.data(), raw.size());
  }
  auto v = std::make_shared<std::vector<uint8_t>>();
  if (!gunzip((const uint8_t*)raw.data(), raw.size(), *v)) { failed = true; return nullptr; }
  std::lock_guard<std::mutex> g(memMx);
  mem.push_front({id, v});
  if (mem.size() > 160) mem.pop_back();
  return v;
}

static bool fetchDem(uint32_t x, uint32_t y, std::string& enc, std::atomic<bool>* cancel, bool& missing) {
  std::string f = cache + "/dem-" + std::to_string(x) + "-" + std::to_string(y), png;
  missing = false;
  if (readFile(f, enc) && !enc.empty()) return true;
  http::Opt o; o.cancel = cancel;
  std::string u = "https://s3.amazonaws.com/elevation-tiles-prod/terrarium/12/" + std::to_string(x) + "/" + std::to_string(y) + ".png";
  if (!http::get(u, png, o)) { std::string t; missing = !(cancel && *cancel) && http::request(u, t, o) == 404; return false; }
  std::vector<uint16_t> g;
  if (!dem::fromTerrarium((const uint8_t*)png.data(), png.size(), g)) return false;
  auto e = dem::encode(g);
  enc.assign((const char*)e.data(), e.size());
  writeFile(f, enc.data(), enc.size());
  return true;
}
const uint16_t* Source::tile(uint32_t x, uint32_t y) {
  static std::map<uint64_t, Grid> mem;
  if (x > 4095 || y > 4095) return nullptr;
  uint64_t k = (uint64_t)x << 32 | y;
  for (auto& h : held_) if (h.first == k) return h.second ? h.second->data() : nullptr;
  Grid g;
  { std::lock_guard<std::mutex> l(memMx); auto i = mem.find(k); if (i != mem.end()) g = i->second; }
  if (!g) {
    std::string e; bool missing;
    if (fetchDem(x, y, e, nullptr, missing)) {
      g = std::make_shared<std::vector<uint16_t>>(dem::kSize * dem::kSize);
      if (!dem::decode((const uint8_t*)e.data(), e.size(), g->data())) g = nullptr;
      std::lock_guard<std::mutex> l(memMx);
      if (mem.size() > 300) mem.clear();
      if (g) mem[k] = g;
    } else if (!missing) failed = true;
  }
  held_.push_back({k, g});
  if (held_.size() > 40) held_.erase(held_.begin());
  return g ? g->data() : nullptr;
}

bool search(const std::string& q, std::vector<Place>& out) {
  std::string b;
  if (!http::get("https://nominatim.openstreetmap.org/search?format=jsonv2&limit=12&q=" + http::encode(q), b)) return false;
  Json j = Json::parse(b);
  for (auto& e : j.a) {
    Place p; p.detail = e["display_name"].s; p.name = e["name"].s;
    size_t c = p.detail.find(", ");
    if (p.name.empty()) p.name = p.detail.substr(0, c);
    p.detail = c == std::string::npos ? "" : p.detail.substr(c + 2);
    p.lat = e["lat"].num(); p.lon = e["lon"].num();
    auto& x = e["boundingbox"];
    p.box = {x.at(0).num(), x.at(2).num(), x.at(1).num(), x.at(3).num()};
    auto& t = e["type"].s;
    p.park = t == "national_park" || t == "protected_area" || t == "nature_reserve" || t == "park";
    out.push_back(p);
  }
  return true;
}
bool parks(const Area& v, std::vector<Place>& out) {
  char q[500], bb[90];
  snprintf(bb, sizeof bb, "(%.4f,%.4f,%.4f,%.4f)", v.s, v.w, v.n, v.e);
  bool wide = v.n - v.s > 2.5;
  snprintf(q, sizeof q, "[out:json][timeout:25];(relation[boundary=national_park][name]%s;%s%s%s);out tags bb 120;", bb, wide ? "" : "relation[leisure=nature_reserve][name]", wide ? "" : bb, wide ? "" : ";");
  std::string b;
  if (!http::get("https://overpass-api.de/api/interpreter?data=" + http::encode(q), b)) return false;
  Json j = Json::parse(b);
  for (auto& e : j["elements"].a) {
    Place p; auto& x = e["bounds"];
    p.name = e["tags"]["name"].s;
    p.box = {x["minlat"].num(), x["minlon"].num(), x["maxlat"].num(), x["maxlon"].num()};
    p.lat = (p.box.s + p.box.n) / 2; p.lon = (p.box.w + p.box.e) / 2; p.park = true;
    char d[60]; snprintf(d, sizeof d, "%.0f by %.0f km", geo::distance(p.lat, p.box.w, p.lat, p.box.e) / 1000, geo::distance(p.box.s, p.lon, p.box.n, p.lon) / 1000);
    p.detail = d;
    out.push_back(p);
  }
  std::sort(out.begin(), out.end(), [](const Place& a, const Place& b) { return (a.box.n - a.box.s) * (a.box.e - a.box.w) > (b.box.n - b.box.s) * (b.box.e - b.box.w); });
  if (out.size() > 40) out.resize(40);
  return true;
}

// ---- offline map builder ----
std::string cacheDir() { return cache; }
struct Blob { uint64_t remote; uint32_t len; uint64_t local; };
struct Layout { std::vector<pmtiles::Entry> entries; std::vector<Blob> blobs; std::vector<dem::IndexEntry> dems; pmtiles::Header h; uint64_t data = 0; uint32_t tiles = 0; std::string url; };
static constexpr int kMinZ = 7;
static constexpr uint64_t kDem = 17500;

static std::string survey(const Area& a, int maxZ, bool relief, std::atomic<bool>& cancel, Layout& L, const Along& along) {
  auto p = geo::toWorld(a.n, a.w), q = geo::toWorld(a.s, a.e);
  uint32_t x0, y0, x1, y1;
  auto range = [&](int z) { double n = 1u << z; auto c = [&](double v) { return (uint32_t)std::min(std::max(v * n, 0.0), n - 1); }; x0 = c(p.x); y0 = c(p.y); x1 = c(q.x); y1 = c(q.y); };
  std::vector<uint64_t> ids; uint64_t cnt = 0;
  // About 800 m to each side of the line; coarse levels are taken whole so the map has no holes when zoomed out.
  std::set<std::pair<uint32_t, uint32_t>> strip;
  if (!along.empty()) {
    const double n = 1u << maxZ, r = 800 / (geo::kEquator * std::cos((a.s + a.n) / 2 * geo::kPi / 180)) * n;
    for (size_t i = 0; i < along.size(); i++) {
      auto u = geo::toWorld(along[i ? i - 1 : 0].lat, along[i ? i - 1 : 0].lon), v = geo::toWorld(along[i].lat, along[i].lon);
      const int steps = 1 + (int)(std::hypot(v.x - u.x, v.y - u.y) * n * 2);
      for (int k = 0; k <= steps; k++) { const double x = (u.x + (v.x - u.x) * k / steps) * n, y = (u.y + (v.y - u.y) * k / steps) * n; for (int ty = (int)std::floor(y - r); ty <= (int)std::floor(y + r); ty++) for (int tx = (int)std::floor(x - r); tx <= (int)std::floor(x + r); tx++) if (tx >= 0 && ty >= 0 && tx < n && ty < n) strip.insert({(uint32_t)tx, (uint32_t)ty}); }
    }
  }
  const int whole = strip.empty() ? maxZ : 11;
  for (int z = kMinZ; z <= whole; z++) { range(z); cnt += (uint64_t)(x1 - x0 + 1) * (y1 - y0 + 1); }
  if (cnt + strip.size() * 3 / 2 > 200000) return "That area is too large. Shrink it or turn off high detail";
  for (int z = kMinZ; z <= whole; z++) { range(z); for (uint32_t x = x0; x <= x1; x++) for (uint32_t y = y0; y <= y1; y++) ids.push_back(pmtiles::tileId(z, x, y)); }
  for (int z = maxZ; z > whole; z--) { std::set<std::pair<uint32_t, uint32_t>> up; for (auto& t : strip) up.insert({t.first >> (maxZ - z), t.second >> (maxZ - z)}); for (auto& t : up) ids.push_back(pmtiles::tileId(z, t.first, t.second)); }
  std::sort(ids.begin(), ids.end());
  for (size_t i = 0; i < ids.size();) {
    std::lock_guard<std::mutex> g(planetMx);  // in short batches so the map view stays live
    if (cancel) return "Cancelled";
    if (!openPlanet()) return "The map server is not reachable. Check your internet connection";
    L.url = remote.url; L.h.tileCompression = planet.header.tileCompression; L.h.tileType = planet.header.tileType;
    for (int k = 0; k < 400 && i < ids.size(); k++, i++) {
      uint64_t off; uint32_t len;
      if (planet.findId(ids[i], off, len)) L.entries.push_back({ids[i], off, len, 1});
      else if (planet.failed()) return "Lost connection to the map server";
    }
  }
  if (L.entries.empty()) return "There is no map data here";
  for (auto& e : L.entries) L.blobs.push_back({e.off, e.len, 0});
  std::sort(L.blobs.begin(), L.blobs.end(), [](auto& m, auto& n) { return m.remote < n.remote; });
  L.blobs.erase(std::unique(L.blobs.begin(), L.blobs.end(), [](auto& m, auto& n) { return m.remote == n.remote; }), L.blobs.end());
  for (auto& b : L.blobs) { b.local = L.data; L.data += b.len; }
  for (auto& e : L.entries) e.off = std::lower_bound(L.blobs.begin(), L.blobs.end(), e.off, [](const Blob& b, uint64_t v) { return b.remote < v; })->local;
  L.tiles = (uint32_t)L.entries.size();
  L.h.minZoom = kMinZ; L.h.maxZoom = (uint8_t)maxZ; L.h.dataLen = L.data;
  L.h.minLat = a.s; L.h.maxLat = a.n; L.h.minLon = a.w; L.h.maxLon = a.e;
  if (relief) { std::set<std::pair<uint32_t, uint32_t>> on; for (auto& t : strip) on.insert({t.first >> (maxZ - dem::kZoom), t.second >> (maxZ - dem::kZoom)}); range(dem::kZoom); for (uint32_t y = y0; y <= y1; y++) for (uint32_t x = x0; x <= x1; x++) if (on.empty() || on.count({x, y})) L.dems.push_back({(uint16_t)x, (uint16_t)y, 0, 0}); }
  return "";
}
Plan measure(const Area& a, int maxZ, bool relief, std::atomic<bool>& cancel, const Along& along) {
  Layout L; Plan p;
  p.error = survey(a, maxZ, relief, cancel, L, along);
  p.tiles = L.tiles;
  p.bytes = L.data + L.entries.size() * 7 + L.dems.size() * kDem;
  return p;
}
std::string build(const Area& a, int maxZ, bool relief, const std::string& name, const std::string& base, Progress& P, const Along& along) {
  Layout L;
  std::string e = survey(a, maxZ, relief, P.cancel, L, along);
  if (!e.empty()) return e;
  auto prefix = pmtiles::buildPrefix(L.entries, L.h, "{\"name\":\"" + name + "\",\"attribution\":\"OpenStreetMap contributors, Protomaps\"}");
  P.total = prefix.size() + L.data + L.dems.size() * kDem;
  P.done = prefix.size();
  std::string mp = base + ".pmtiles", dp = base + ".qdem";
  auto bail = [&](const char* m) { unlink(mp.c_str()); unlink(dp.c_str()); return std::string(P.cancel ? "Cancelled" : m); };
  FILE* f = fopen(mp.c_str(), "wb");
  if (!f || fwrite(prefix.data(), 1, prefix.size(), f) != prefix.size()) { if (f) fclose(f); return bail("Could not write the map file"); }
  fflush(f);
  struct Run { size_t i, j; uint64_t start, end; };
  std::vector<Run> runs;
  for (size_t i = 0; i < L.blobs.size();) {
    Run r{i, i, L.blobs[i].remote, L.blobs[i].remote + L.blobs[i].len};
    while (r.j + 1 < L.blobs.size() && L.blobs[r.j + 1].remote - r.end <= 32768 && L.blobs[r.j + 1].remote + L.blobs[r.j + 1].len - r.start <= (1u << 20)) { r.j++; r.end = L.blobs[r.j].remote + L.blobs[r.j].len; }
    runs.push_back(r);
    i = r.j + 1;
  }
  std::atomic<size_t> next{0};
  std::atomic<bool> bad{false};
  auto pool = [&](auto fn) { std::vector<std::thread> t; for (int i = 0; i < 4; i++) t.emplace_back(fn); for (auto& x : t) x.join(); };
  pool([&] {
    std::string b;
    for (size_t k; !bad && !P.cancel && (k = next++) < runs.size();) {
      auto& r = runs[k];
      http::Opt o; o.off = r.start; o.len = (uint32_t)(r.end - r.start); o.cancel = &P.cancel;
      if (!http::get(L.url, b, o)) { bad = true; return; }
      for (size_t i = r.i; i <= r.j; i++) {
        auto& x = L.blobs[i];
        if (!platform::writeAt(f, &b[x.remote - r.start], x.len, prefix.size() + x.local)) { bad = true; return; }
        P.done += x.len;
      }
    }
  });
  if (fclose(f) || bad || P.cancel) return bail("The download was interrupted");
  if (L.dems.empty()) return "";
  std::vector<std::string> enc(L.dems.size());
  next = 0;
  pool([&] {
    for (size_t k; !bad && !P.cancel && (k = next++) < enc.size();) { bool miss; if (!fetchDem(L.dems[k].x, L.dems[k].y, enc[k], &P.cancel, miss) && !miss) bad = true; P.done += kDem; }
  });
  if (bad || P.cancel) return bail("The terrain download was interrupted");
  uint32_t n = (uint32_t)enc.size(), off = 8 + n * (uint32_t)sizeof(dem::IndexEntry);
  for (size_t i = 0; i < n; i++) if (!enc[i].empty()) { L.dems[i].off = off; L.dems[i].len = (uint32_t)enc[i].size(); off += L.dems[i].len; }
  f = fopen(dp.c_str(), "wb");
  bool ok = f && fwrite("QDEM", 1, 4, f) == 4 && fwrite(&n, 4, 1, f) == 1 && fwrite(L.dems.data(), sizeof(dem::IndexEntry), n, f) == n;
  for (auto& s : enc) ok = ok && fwrite(s.data(), 1, s.size(), f) == s.size();
  if ((f && fclose(f)) || !ok) return bail("Could not write the terrain file");
  P.done = P.total.load();
  return "";
}
std::string cleanName(const std::string& s) {
  std::string o;
  for (char c : s) {
    if (isalnum((unsigned char)c) || c == '-' || c == '_') o += c;
    else if (c == ' ' || c == '.' || c == ',') { if (!o.empty() && o.back() != ' ') o += ' '; }
    if (o.size() >= 28) break;
  }
  while (!o.empty() && o.back() == ' ') o.pop_back();
  return o.empty() ? "map" : o;
}
}  // namespace world
