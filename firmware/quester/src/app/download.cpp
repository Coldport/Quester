#include "download.h"
#include <Arduino.h>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <map>
#include <mutex>
#include "../core/dem.h"
#include "../core/geo.h"
#include "../core/pmtiles.h"
#include "maps.h"
#include "net.h"

namespace download {
namespace {
constexpr int kMinZoom = 7;
constexpr uint32_t kMaxTiles = 20000, kDemBytes = 18500;
std::mutex mx;
Progress pr;
Request rq;
volatile bool stop = false, go = false, running = false;

void set(Phase p) { std::lock_guard<std::mutex> g(mx); pr.phase = p; }
void fail(const std::string& e) {
  std::lock_guard<std::mutex> g(mx);
  pr.phase = stop ? Phase::Cancelled : Phase::Failed;
  pr.error = stop ? "" : e;
}
void advance(uint64_t n, uint32_t t0, uint64_t base) {
  std::lock_guard<std::mutex> g(mx);
  pr.done += n;
  float s = (millis() - t0) / 1000.f;
  if (s > 1) pr.kbps = (pr.done - base) / 1024.f / s;
}

struct Remote : pmtiles::Source {
  net::Https http;
  std::string url;
  std::vector<uint8_t> tmp;
  bool read(uint64_t off, uint32_t len, uint8_t* d) override {
    if (!http.get(url, off, len, tmp, len)) return false;
    memcpy(d, tmp.data(), len);
    return true;
  }
};

struct Blob { uint64_t remote; uint32_t len; uint64_t local; };

bool openPlanet(Remote& r, pmtiles::Reader& rd) {
  // Builds are named by date and appear mid-morning UTC; walk back to the newest one.
  time_t now = time(nullptr);
  for (int d = 0; d < 7 && !stop; d++) {
    time_t t = now - d * 86400;
    struct tm m;
    gmtime_r(&t, &m);
    char u[80];
    snprintf(u, sizeof u, "https://build.protomaps.com/%04d%02d%02d.pmtiles", m.tm_year + 1900, m.tm_mon + 1, m.tm_mday);
    r.url = u;
    if (rd.open(&r)) return true;
    if (r.http.status != 404) return false;
  }
  return false;
}

void run() {
  Request q;
  { std::lock_guard<std::mutex> g(mx); q = rq; }
  for (int i = 0; i < 80 && net::state() != net::State::Online && !stop; i++) delay(250);
  if (net::state() != net::State::Online) return fail("Not connected to Wi-Fi");
  for (int i = 0; i < 40 && time(nullptr) < 1750000000 && !stop; i++) delay(250);
  if (time(nullptr) < 1750000000) return fail("Clock not set yet. Try again in a moment");

  Remote r;
  r.http.cancel = &stop;
  pmtiles::Reader rd;
  if (!openPlanet(r, rd)) return fail("Map server unreachable");
  const int maxZ = std::min<int>(q.maxZoom, rd.header.maxZoom);

  // Every tile that touches the area, in archive order.
  auto a = geo::toWorld(q.area.maxLat, q.area.minLon), b = geo::toWorld(q.area.minLat, q.area.maxLon);
  std::vector<uint64_t> ids;
  auto range = [&](int z, uint32_t& x0, uint32_t& y0, uint32_t& x1, uint32_t& y1) {
    double n = (double)(1u << z);
    auto c = [&](double v) { return (uint32_t)std::min(std::max(v * n, 0.0), n - 1); };
    x0 = c(a.x); y0 = c(a.y); x1 = c(b.x); y1 = c(b.y);
  };
  uint32_t x0, y0, x1, y1;
  uint64_t count = 0;
  for (int z = kMinZoom; z <= maxZ; z++) { range(z, x0, y0, x1, y1); count += (uint64_t)(x1 - x0 + 1) * (y1 - y0 + 1); }
  if (count > kMaxTiles) return fail("Area too large. Pick a smaller radius or standard detail");
  ids.reserve(count);
  for (int z = kMinZoom; z <= maxZ; z++) {
    range(z, x0, y0, x1, y1);
    for (uint32_t x = x0; x <= x1; x++) for (uint32_t y = y0; y <= y1; y++) ids.push_back(pmtiles::tileId(z, x, y));
  }
  std::sort(ids.begin(), ids.end());

  std::vector<pmtiles::Entry> entries;
  std::vector<Blob> blobs;
  entries.reserve(ids.size());
  for (size_t i = 0; i < ids.size(); i++) {
    if (stop) return fail("");
    uint64_t off; uint32_t len;
    if (rd.findId(ids[i], off, len)) entries.push_back({ids[i], off, len, 1});
    else if (rd.failed()) return fail("Lost connection while sizing the map");
    if ((i & 255) == 0) delay(1);
  }
  ids = {};
  if (entries.empty()) return fail("No map data here");
  for (auto& e : entries) blobs.push_back({e.off, e.len, 0});
  std::sort(blobs.begin(), blobs.end(), [](const Blob& p, const Blob& s) { return p.remote < s.remote; });
  blobs.erase(std::unique(blobs.begin(), blobs.end(), [](const Blob& p, const Blob& s) { return p.remote == s.remote; }), blobs.end());
  uint64_t dataLen = 0;
  for (auto& x : blobs) { x.local = dataLen; dataLen += x.len; }
  for (auto& e : entries)
    e.off = std::lower_bound(blobs.begin(), blobs.end(), e.off, [](const Blob& p, uint64_t v) { return p.remote < v; })->local;

  pmtiles::Header h;
  h.tileCompression = rd.header.tileCompression;
  h.tileType = rd.header.tileType;
  h.minZoom = kMinZoom; h.maxZoom = (uint8_t)maxZ;
  h.minLat = q.area.minLat; h.maxLat = q.area.maxLat; h.minLon = q.area.minLon; h.maxLon = q.area.maxLon;
  h.dataLen = dataLen;
  auto prefix = pmtiles::buildPrefix(entries, h, "{\"name\":\"" + q.name + "\",\"attribution\":\"OpenStreetMap contributors, Protomaps\"}");
  entries = {};
  std::vector<dem::IndexEntry> dems;
  if (q.relief) {
    range(dem::kZoom, x0, y0, x1, y1);
    for (uint32_t y = y0; y <= y1; y++) for (uint32_t x = x0; x <= x1; x++) dems.push_back({(uint16_t)x, (uint16_t)y, 0, 0});
  }
  {
    std::lock_guard<std::mutex> g(mx);
    pr.tiles = (uint32_t)count;
    pr.total = prefix.size() + dataLen + dems.size() * (uint64_t)kDemBytes;
    pr.done = 0;
    pr.phase = Phase::Ready;
  }
  while (!go && !stop) delay(50);
  if (stop) return fail("");
  if (storage::freeBytes(q.where) < pr.total + 65536) return fail("Not enough free space");

  std::string base = storage::root(q.where) + "/maps/" + q.name, path = base + ".pmtiles";
  for (int i = 2; access(path.c_str(), F_OK) == 0; i++) { base = storage::root(q.where) + "/maps/" + q.name + " " + std::to_string(i); path = base + ".pmtiles"; }
  std::string part = base + ".part", dpart = base + ".dpart";
  auto cleanup = [&] { unlink(part.c_str()); unlink(dpart.c_str()); };

  set(Phase::Map);
  uint32_t t0 = millis();
  FILE* f = fopen(part.c_str(), "wb");
  if (!f || fwrite(prefix.data(), 1, prefix.size(), f) != prefix.size()) { if (f) fclose(f); cleanup(); return fail("Cannot write to storage"); }
  advance(prefix.size(), t0, 0);
  std::vector<uint8_t> buf;
  for (size_t i = 0; i < blobs.size();) {
    // Neighbouring tiles sit next to each other in the archive; fetch them in one request.
    size_t j = i;
    uint64_t start = blobs[i].remote, end = start + blobs[i].len;
    while (j + 1 < blobs.size() && blobs[j + 1].remote - end <= 24576 && blobs[j + 1].remote + blobs[j + 1].len - start <= 262144) {
      j++;
      end = blobs[j].remote + blobs[j].len;
    }
    if (!r.http.get(r.url, start, (uint32_t)(end - start), buf, end - start)) { fclose(f); cleanup(); return fail("Download interrupted"); }
    uint64_t n = 0;
    for (; i <= j; i++) {
      if (fwrite(&buf[blobs[i].remote - start], 1, blobs[i].len, f) != blobs[i].len) { fclose(f); cleanup(); return fail("Storage write failed"); }
      n += blobs[i].len;
    }
    advance(n, t0, 0);
  }
  if (fclose(f)) { cleanup(); return fail("Storage write failed"); }

  if (!dems.empty()) {
    set(Phase::Relief);
    f = fopen(dpart.c_str(), "wb");
    uint32_t n = (uint32_t)dems.size(), off = 8 + n * sizeof(dem::IndexEntry);
    auto index = [&] { return !fseek(f, 0, SEEK_SET) && fwrite("QDEM", 1, 4, f) == 4 && fwrite(&n, 4, 1, f) == 1 && fwrite(dems.data(), sizeof(dem::IndexEntry), n, f) == n; };
    if (!f || !index()) { if (f) fclose(f); cleanup(); return fail("Cannot write to storage"); }
    std::vector<uint16_t> grid;
    for (auto& d : dems) {
      std::string u = "https://s3.amazonaws.com/elevation-tiles-prod/terrarium/12/" + std::to_string(d.x) + "/" + std::to_string(d.y) + ".png";
      if (r.http.get(u, 0, 0, buf, 400000)) {
        if (dem::fromTerrarium(buf.data(), buf.size(), grid)) {
          auto e = dem::encode(grid);
          if (fwrite(e.data(), 1, e.size(), f) != e.size()) { fclose(f); cleanup(); return fail("Storage write failed"); }
          d.off = off; d.len = (uint32_t)e.size();
          off += d.len;
        }
      } else if (stop || r.http.status != 404) { fclose(f); cleanup(); return fail("Download interrupted"); }
      advance(kDemBytes, t0, 0);
      delay(1);
    }
    bool ok = index();
    if (fclose(f) || !ok) { cleanup(); return fail("Storage write failed"); }
  }
  set(Phase::Finishing);
  if (!dems.empty()) rename(dpart.c_str(), demPath(path).c_str());
  if (rename(part.c_str(), path.c_str())) { cleanup(); storage::remove(demPath(path)); return fail("Storage write failed"); }
  maps.rescan();
  std::lock_guard<std::mutex> g(mx);
  pr.done = pr.total;
  pr.phase = Phase::Done;
}
void task(void*) { run(); running = false; vTaskDelete(nullptr); }
}  // namespace

Area around(double lat, double lon, float km) {
  double dLat = km / 111.2, dLon = km / (111.2 * std::max(0.1, std::cos(lat * geo::kPi / 180)));
  return {lat - dLat, std::max(-179.99, lon - dLon), lat + dLat, std::min(179.99, lon + dLon)};
}
bool plan(const Request& r) {
  if (running) return false;
  {
    std::lock_guard<std::mutex> g(mx);
    rq = r;
    rq.name = storage::cleanName(r.name);
    pr = Progress();
    pr.phase = Phase::Planning;
    pr.name = rq.name;
  }
  stop = false;
  go = false;
  running = true;
  if (xTaskCreatePinnedToCore(task, "download", 12288, nullptr, 2, nullptr, 0) != pdPASS) { running = false; fail("Out of memory"); return false; }
  return true;
}
bool start() { if (progress().phase != Phase::Ready) return false; go = true; return true; }
void cancel() { stop = true; }
void reset() {
  if (progress().phase == Phase::Ready) cancel();
  std::lock_guard<std::mutex> g(mx);
  if (!running) pr = Progress();
}
bool busy() { return running; }
Progress progress() { std::lock_guard<std::mutex> g(mx); return pr; }
Request request() { std::lock_guard<std::mutex> g(mx); return rq; }
}  // namespace download
