#include "guide.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include "../core/route.h"
#include "../hal/gps.h"
#include "maps.h"
#include "mapview.h"

namespace guide {
using nearby::Place;
static std::mutex mx;  // guards what the worker and the UI share
static std::vector<Place> found;
static route::Result ready;
static bool haveReady = false, wantFind = false, wantRoute = false, gpsOrigin = false;
static nearby::Kind kind;
static Place goal;
static geo::LatLon origin;
static std::atomic<bool> halt{false}, busyFind{false};
static std::atomic<int> pct{-1};
static std::atomic<uint32_t> ver{0};
// UI task only
static std::vector<geo::LatLon> path;
static std::vector<float> after;  // metres from each point to the end
static size_t at = 0;
static Info now;
static bool rerouted = false;

static std::shared_ptr<std::vector<uint8_t>> tile(int z, uint32_t x, uint32_t y, int& dz) { auto l = maps.lock(); return maps.tile(z, x, y, dz); }

static TaskHandle_t worker = nullptr;
static void work(void*) {
  for (;;) {
    bool f, r;
    Place to;
    geo::LatLon from;
    nearby::Kind k;
    {
      std::lock_guard<std::mutex> g(mx);
      f = wantFind; r = wantRoute; to = goal; from = origin; k = kind;
      wantFind = wantRoute = false;
      if (f || r) halt = false;
    }
    if (!f && !r) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); continue; }
    if (f) {
      uint32_t t = millis();
      auto v = nearby::find(tile, k, from.lat, from.lon, [&](const std::vector<Place>& p) {
        { std::lock_guard<std::mutex> g(mx); if (!halt && (p.size() != found.size() || (!p.empty() && p.back().dist != found.back().dist))) { found = p; ver++; } }
        vTaskDelay(1);
        return !halt && millis() - t < 45000;
      });
      std::lock_guard<std::mutex> g(mx);
      if (!halt) found = v;
      if (!wantFind) busyFind = false;
      ver++;
    } else {
      auto res = route::find(tile, from, {to.lat, to.lon}, [](float d) { pct = std::max<int>(pct, (int)(d * 99)); vTaskDelay(1); return !halt.load(); },
                             [] { return heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > 900000 && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) > 400000; });
      std::lock_guard<std::mutex> g(mx);
      if (!halt) { ready = std::move(res); haveReady = true; }
      if (!wantRoute) pct = -1;
    }
  }
}
// One task for good: starting it on demand fails once internal memory is in small pieces.
bool begin() { return xTaskCreatePinnedToCore(work, "guide", 9216, nullptr, 1, &worker, 0) == pdPASS; }
static void wake() {  // with mx held
  halt = true;        // whatever runs now is out of date
  if (worker) return (void)xTaskNotifyGive(worker);
  wantFind = wantRoute = false; busyFind = false; pct = -1;
}
static void locate() {
  Fix f = gps::last();
  gpsOrigin = f.valid;
  if (f.valid) origin = {f.lat, f.lon}; else mapview::center(origin.lat, origin.lon);
}

void search(nearby::Kind k) {
  std::lock_guard<std::mutex> g(mx);
  locate();
  kind = k; found.clear(); ver++;
  wantFind = true; busyFind = true;
  wake();
}
std::vector<Place> results() { std::lock_guard<std::mutex> g(mx); return found; }
uint32_t version() { return ver; }
bool searching() { return busyFind; }
bool fromGps() { return gpsOrigin; }
void go(const Place& p) {
  std::lock_guard<std::mutex> g(mx);
  locate();
  goal = p; haveReady = false;
  wantFind = false; busyFind = false;
  wantRoute = true; pct = 0;
  wake();
}
int routing() { return pct; }
void cancel() { std::lock_guard<std::mutex> g(mx); halt = true; wantFind = wantRoute = haveReady = false; busyFind = false; pct = -1; }
Info info() { return now; }
uint32_t spareStack() { return worker ? uxTaskGetStackHighWaterMark(worker) : 0; }
void again() { rerouted = false; go(goal); }
void stop() { cancel(); path.clear(); after.clear(); now = {}; mapview::clearPath(); }

static void take(route::Result& r, bool quiet) {
  path = std::move(r.points);
  after.assign(path.size(), 0);
  for (size_t i = path.size() - 1; i--;) after[i] = after[i + 1] + geo::distance(path[i].lat, path[i].lon, path[i + 1].lat, path[i + 1].lon);
  at = 0;
  now = {};
  now.active = true; now.mapped = r.found; now.name = goal.name; now.left = after[0]; now.offPath = r.offPath; now.gps = gpsOrigin;
  mapview::showPath(path, !r.found, !quiet);
}
void loop() {
  {
    std::unique_lock<std::mutex> g(mx);
    if (haveReady) { auto r = std::move(ready); haveReady = false; g.unlock(); take(r, rerouted); rerouted = false; }
  }
  static uint32_t last = 0, offSince = 0, lastAuto = 0;
  if (!now.active || millis() - last < 1000) return;
  last = millis();
  Fix f = gps::last();
  now.gps = f.valid;
  if (!f.valid || now.arrived) return;
  // Closest place on the path; first look just ahead, so a path that crosses itself is followed in order.
  const double kx = 111320 * std::cos(f.lat * geo::kPi / 180), ky = 111320;
  float best = 1e9f, left = now.left;
  size_t seg = at;
  auto look = [&](size_t a, size_t b) {
    for (size_t i = a; i + 1 < path.size() && i < b; i++) {
      double ax = (path[i].lon - f.lon) * kx, ay = (path[i].lat - f.lat) * ky, dx = (path[i + 1].lon - path[i].lon) * kx, dy = (path[i + 1].lat - path[i].lat) * ky, l = dx * dx + dy * dy;
      double t = l > 0 ? std::min(std::max(-(ax * dx + ay * dy) / l, 0.0), 1.0) : 0;
      float d = (float)std::hypot(ax + dx * t, ay + dy * t);
      if (d < best) { best = d; seg = i; left = after[i + 1] + (float)((1 - t) * std::sqrt(l)); }
    }
  };
  look(at, at + 60);
  if (best > 40) look(0, path.size());
  at = seg;
  now.left = left + (best > 40 ? best : 0);
  const float direct = geo::distance(f.lat, f.lon, path.back().lat, path.back().lon);
  if (direct < 20) { now.arrived = true; now.left = 0; return; }
  if (!now.mapped) { now.left = direct; return; }
  if (best < 60) offSince = millis();
  else if (millis() - offSince > 20000 && millis() - lastAuto > 60000 && pct < 0) { lastAuto = millis(); rerouted = true; go(goal); }  // walked off it
}
}  // namespace guide
