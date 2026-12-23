#include "maps.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include "../core/geo.h"

MapStore maps;
std::string demPath(const std::string& p) { return p.substr(0, p.rfind('.')) + ".qdem"; }
std::string linesPath(const std::string& p) { return p.substr(0, p.rfind('.')) + ".qtr"; }

void MapStore::rescan() {
  auto files = storage::list("maps", ".pmtiles");
  std::lock_guard<std::mutex> g(m_);
  maps_.clear();
  cache_.clear();
  for (auto& s : dem_) s.x = ~0u;
  for (auto& f : files) {
    auto m = std::make_unique<Map>();
    m->src.f = fopen(f.path.c_str(), "rb");
    if (!m->src.f || !m->rd.open(&m->src) || m->rd.header.tileType != 1) { log_w("skipping %s", f.path.c_str()); continue; }
    auto& h = m->rd.header;
    m->info = {f.path, f.name, f.where, f.size, h.minLon, h.minLat, h.maxLon, h.maxLat, h.maxZoom, false, false};
    if (FILE* l = fopen(linesPath(f.path).c_str(), "rb")) { m->info.lines = true; fseek(l, 0, SEEK_END); m->info.size += ftell(l); fclose(l); }
    m->dem.f = fopen(demPath(f.path).c_str(), "rb");
    uint8_t b[8];
    uint32_t n = 0;
    if (m->dem.f && m->dem.read(0, 8, b) && !memcmp(b, "QDEM", 4)) {
      memcpy(&n, b + 4, 4);
      if (n && n < 20000) {
        m->demIndex.resize(n);
        if (m->dem.read(8, n * sizeof(dem::IndexEntry), (uint8_t*)m->demIndex.data())) {
          m->info.relief = true;
          fseek(m->dem.f, 0, SEEK_END);
          m->info.size += ftell(m->dem.f);
        } else m->demIndex.clear();
      }
    }
    maps_.push_back(std::move(m));
  }
}

std::vector<MapInfo> MapStore::list() {
  std::lock_guard<std::mutex> g(m_);
  std::vector<MapInfo> v;
  for (auto& m : maps_) v.push_back(m->info);
  return v;
}

bool MapStore::remove(const std::string& path) {
  {
    std::lock_guard<std::mutex> g(m_);
    maps_.erase(std::remove_if(maps_.begin(), maps_.end(), [&](auto& m) { return m->info.path == path; }), maps_.end());
    cache_.clear();
    for (auto& s : dem_) s.x = ~0u;
  }
  storage::remove(demPath(path));
  storage::remove(linesPath(path));
  return storage::remove(path);
}

std::shared_ptr<std::vector<uint8_t>> MapStore::tile(int z, uint32_t x, uint32_t y, int& dz) {
  for (dz = 0; dz <= 5 && z - dz >= 0; dz++) {
    int tz = z - dz;
    uint32_t tx = x >> dz, ty = y >> dz;
    for (auto& c : cache_) if (c.z == tz && c.x == tx && c.y == ty) return c.d;
    for (auto& m : maps_) {
      if (tz > m->info.maxZoom) continue;
      auto d = std::make_shared<std::vector<uint8_t>>();
      if (!m->rd.readTile(tz, tx, ty, *d)) continue;
      size_t held = d->size();  // city tiles can be half a megabyte each, so count bytes too
      for (auto& c : cache_) held += c.d->size();
      while (!cache_.empty() && (cache_.size() >= 6 || held > 800000)) { held -= cache_.front().d->size(); cache_.erase(cache_.begin()); }
      d->shrink_to_fit();
      cache_.push_back({tz, tx, ty, d});
      return d;
    }
  }
  return nullptr;
}

const uint16_t* MapStore::tile(uint32_t x, uint32_t y) {
  DemSlot* s = &dem_[0];
  for (auto& d : dem_) {
    if (d.x == x && d.y == y) { d.used = ++tick_; return d.ok ? d.g : nullptr; }
    if (d.used < s->used) s = &d;
  }
  if (!s->g) s->g = (uint16_t*)heap_caps_malloc(dem::kSize * dem::kSize * 2, MALLOC_CAP_SPIRAM);
  s->x = x; s->y = y; s->used = ++tick_; s->ok = false;
  if (!s->g) return nullptr;
  for (auto& m : maps_)
    for (auto& e : m->demIndex)
      if (e.x == x && e.y == y && e.len && e.len < 60000) {
        std::vector<uint8_t> raw(e.len);
        if (m->dem.read(e.off, e.len, raw.data()) && dem::decode(raw.data(), raw.size(), s->g)) { s->ok = true; return s->g; }
      }
  return nullptr;
}

float MapStore::elevation(double lat, double lon) {
  std::lock_guard<std::mutex> g(m_);
  auto w = geo::toWorld(lat, lon);
  double s = (double)(1 << dem::kZoom) * dem::kSize;
  return dem::sample(*this, w.x * s, w.y * s);
}

FILE* MapStore::lines(geo::LatLon a, geo::LatLon b, transit::Data& out) {
  std::vector<std::string> paths;
  for (int both = 1; both >= 0; both--)
    for (auto& m : list()) {
      auto in = [&](geo::LatLon p) { return p.lat >= m.minLat && p.lat <= m.maxLat && p.lon >= m.minLon && p.lon <= m.maxLon; };
      if (m.lines && in(a) && in(b) == (both == 1)) paths.push_back(linesPath(m.path));
    }
  for (auto& p : paths) if (FILE* f = fopen(p.c_str(), "rb")) { if (out.load(f, 1100000, false)) return f; fclose(f); }
  return nullptr;
}
