#include "guide.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <new>
#include "../core/gpx.h"
#include "../core/transit.h"
#include "../core/trip.h"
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
End start, target;
static End goal;          // where the route being followed or worked out leads
static route::Mode wantMode = route::Walk;
static std::string why, readyWhy;
static geo::LatLon origin;
static std::atomic<bool> halt{false}, busyFind{false};
static std::atomic<int> pct{-1};
static std::atomic<uint32_t> ver{0};
// UI task only
static std::vector<geo::LatLon> path;
static std::vector<float> after;  // metres from each point to the end
static size_t at = 0;
static Info now;
static std::vector<route::Step> turns;
static size_t turnAt = 0;
static float total = 0, allSeconds = 0;
static bool rerouted = false, joined = false;  // joined: has been on the path since it was made

static std::shared_ptr<std::vector<uint8_t>> tile(int z, uint32_t x, uint32_t y, int& dz) { auto l = maps.lock(); return maps.tile(z, x, y, dz); }

static const char kTooLarge[] = "This trip is too large to work out here. Plan it in the laptop app and send it.";
static std::string fmtKm(float m) { return "Too far for this. The limit is " + std::to_string((int)(m / 1000)) + " km."; }
static TaskHandle_t worker = nullptr;
static void work(void*) {
  for (;;) {
    bool f, r;
    End to;
    route::Mode m;
    geo::LatLon from;
    nearby::Kind k;
    {
      std::lock_guard<std::mutex> g(mx);
      f = wantFind; r = wantRoute; to = goal; from = origin; k = kind; m = wantMode;
      wantFind = wantRoute = false;
      if (f || r) halt = false;
    }
    if (!f && !r) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); continue; }
    try {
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
      route::Tools t;
      t.tile = tile;
      t.more = [](float d) { pct = std::max<int>(pct, (int)(d * 99)); vTaskDelay(1); return !halt.load(); };
      t.room = [](size_t need) { return heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > 450000 + need && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) > need; };
      t.haste = m == route::Drive ? 2.f : 1.3f;
      t.height = [](double la, double lo) { return maps.elevation(la, lo); };
      std::string why;
      route::Result res;
      if (m == route::Transit) {
        transit::Data d;
        if (FILE* f = maps.lines(from, to.at, d)) { res = transit::find(std::move(d), t, from, to.at, f); fclose(f); }
        else { why = "No transport lines on this map. Tick them when you make the map in the laptop app. This is the way on foot."; res = route::find(t, route::Walk, from, to.at); }
      } else res = route::find(t, m, from, to.at);
      if (res.stopped && !halt) why = kTooLarge;
      else if (!res.found && res.meters > route::kMaxMeters[m]) why = fmtKm(route::kMaxMeters[m]);
      std::lock_guard<std::mutex> g(mx);
      if (!halt) { ready = std::move(res); readyWhy = why; haveReady = true; }
      if (!wantRoute) pct = -1;
    }
    } catch (const std::bad_alloc&) {  // leave with a plain answer instead of restarting the device
      std::lock_guard<std::mutex> g(mx);
      if (f && !wantFind) { busyFind = false; ver++; }
      if (r && !f) {
        if (!halt) { ready = {}; ready.mode = m; ready.points = {from, to.at}; readyWhy = kTooLarge; haveReady = true; }
        if (!wantRoute) pct = -1;
      }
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
static void ask(route::Mode m, bool here) {
  std::lock_guard<std::mutex> g(mx);
  if (here || !start.set) locate(); else { origin = start.at; gpsOrigin = false; }
  wantMode = m; haveReady = false;
  wantFind = false; busyFind = false;
  wantRoute = true; pct = 0;
  wake();
}
geo::LatLon goalAt() { return goal.at; }
void go(route::Mode m) { if (!target.set) return; goal = target; rerouted = false; ask(m, false); }
int routing() { return pct; }
void cancel() { std::lock_guard<std::mutex> g(mx); halt = true; wantFind = wantRoute = haveReady = false; busyFind = false; pct = -1; }
Info info() { return now; }
uint32_t spareStack() { return worker ? uxTaskGetStackHighWaterMark(worker) : 0; }
void again(route::Mode m) { rerouted = false; ask(m, true); }
const std::vector<route::Step>& steps() { return turns; }
size_t nextStep() { return turnAt; }
void stop() { cancel(); path.clear(); after.clear(); turns.clear(); now = {}; mapview::clearPath(); }

static void take(route::Result& r, bool quiet);
static void progress(float left) {
  now.left = left;
  now.seconds = total > 0 ? allSeconds * std::min(left / total, 2.f) : 0;
  const float gone = total - left;
  // The waypoints were measured with the same path, so their distances can be compared with ours.
  turnAt = 0;
  while (turnAt + 1 < turns.size() && turns[turnAt].at < gone + (turnAt ? 4 : -1)) turnAt++;
  if (turnAt < turns.size()) { now.step = turns[turnAt].text; now.turn = turns[turnAt].turn; now.stepIn = std::max(0.f, turns[turnAt].at - gone); }
  else now.step.clear();
}
bool follow(const std::string& p) {
  FILE* f = fopen(p.c_str(), "rb");
  if (!f) return false;
  route::Result r;
  std::string name;
  const bool ours = trip::load(f, name, r);
  if (!ours) {  // any other GPX file: the line without instructions
    rewind(f);
    r = {};
    readGpx(f, [&](const TrackPoint& t) { if (r.points.size() < 60000) r.points.push_back({t.lat, t.lon}); });
    name = p.substr(p.rfind('/') + 1);
    name = name.substr(0, name.rfind('.'));
    r.mode = route::Hike; r.found = true;
    for (size_t i = 1; i < r.points.size(); i++) r.meters += geo::distance(r.points[i - 1].lat, r.points[i - 1].lon, r.points[i].lat, r.points[i].lon);
    r.seconds = r.meters / 1.3f;
  }
  fclose(f);
  if (r.points.size() < 2) return false;
  cancel();
  goal = {true, name, r.points.back()};
  readyWhy.clear();
  take(r, false);
  return true;
}
static void take(
route::Result& r, bool quiet) {
  path = std::move(r.points);
  after.assign(path.size(), 0);
  for (size_t i = path.size() - 1; i--;) after[i] = after[i + 1] + geo::distance(path[i].lat, path[i].lon, path[i + 1].lat, path[i + 1].lon);
  at = 0; turnAt = 0; joined = false;
  turns = std::move(r.steps);
  total = after[0]; allSeconds = r.seconds;
  now = {};
  now.active = true; now.mapped = r.found; now.mode = r.mode; now.name = goal.name; now.offPath = r.offPath; now.up = r.up; now.gps = gpsOrigin; now.note = readyWhy;
  progress(total);
  mapview::showPath
(path, !r.found, !quiet);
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
  const bool car = now.mode == route::Drive;
  if (best < 60) joined = true;
  const float direct = geo::distance(f.lat, f.lon, path.back().lat, path.back().lon);
  if (direct < (car ? 35 : 20)) { now.arrived = true; now.left = now.seconds = 0; return; }
  progress(now.mapped ? left + (best > 40 ? best : 0) : direct);
  if (!now.mapped) return;
  // Off the path for a while: work out a new one. Not in a bus or train, where GPS is poor and the line does not change.
  if (best < (car ? 45 : 60) || !joined || now.mode == route::Transit) offSince = millis();
  else if (millis() - offSince > (car ? 8000 : 20000) && millis() - lastAuto > (car ? 25000 : 60000) && pct < 0) { lastAuto = millis(); ask(now.mode, true); rerouted = true; }
}
}  // namespace guide

