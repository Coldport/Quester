#include "recorder.h"
#include <Arduino.h>
#include <unistd.h>
#include <cmath>
#include <ctime>
#include "../core/geo.h"
#include "../hal/storage.h"
#include "settings.h"

namespace recorder {
namespace {
std::mutex mx;
State st = State::Idle;
FILE* f = nullptr;
std::string path;
TrackStats ts;
std::vector<MapPt> line;
TrackPoint last{};
bool have = false, gap = true, full = false;
uint32_t ver = 0, t0 = 0, accum = 0, lastSync = 0, lastMs = 0;
const char* kFoot = "</trkseg></trk></gpx>\n";

std::string iso(uint32_t t) {
  time_t v = t; struct tm m; char b[32];
  gmtime_r(&v, &m);
  strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", &m);
  return b;
}
void sync() { if (f) { fflush(f); fsync(fileno(f)); } lastSync = millis(); }
}  // namespace

void begin() {
  for (auto& r : storage::list("tracks", ".rec")) {
    FILE* q = fopen(r.path.c_str(), "ab");
    if (!q) continue;
    fputs(kFoot, q);  // a torn last line is ignored by the reader
    fclose(q);
    rename(r.path.c_str(), (r.path.substr(0, r.path.size() - 4) + ".gpx").c_str());
  }
}

bool start() {
  std::lock_guard<std::mutex> g(mx);
  if (st != State::Idle) return false;
  auto w = storage::sdReady() ? storage::Where::Sd : storage::Where::Internal;
  if (storage::freeBytes(w) < 200000) return false;
  time_t now = time(nullptr) + settings.tzMin * 60;
  struct tm m; char n[40];
  gmtime_r(&now, &m);
  if (now > 1750000000) strftime(n, sizeof n, "Hike %Y-%m-%d %H%M", &m);
  else snprintf(n, sizeof n, "Hike %08lx", (unsigned long)esp_random());
  path = storage::root(w) + "/tracks/" + n + ".rec";
  f = fopen(path.c_str(), "wb");
  if (!f) return false;
  fprintf(f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"Quester\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n<trk><name>%s</name><trkseg>\n", n);
  sync();
  ts = TrackStats(); line.clear(); have = false; gap = true; full = false; accum = 0; t0 = millis(); ver++;
  st = State::Recording;
  return true;
}
void pause() { std::lock_guard<std::mutex> g(mx); if (st == State::Recording) { accum += millis() - t0; st = State::Paused; sync(); } }
void resume() {
  std::lock_guard<std::mutex> g(mx);
  if (st != State::Paused) return;
  t0 = millis(); st = State::Recording;
  if (have) { fputs("</trkseg><trkseg>\n", f); gap = true; }
}
std::string finish() {
  std::lock_guard<std::mutex> g(mx);
  if (st == State::Idle) return "";
  if (st == State::Recording) accum += millis() - t0;
  st = State::Idle;
  std::string out;
  if (f) {
    fputs(kFoot, f);
    fclose(f);
    f = nullptr;
    if (ts.points < 2) unlink(path.c_str());
    else { out = path.substr(0, path.size() - 4) + ".gpx"; if (rename(path.c_str(), out.c_str())) out = path; }
  }
  line.clear(); ver++;
  return out;
}

void onFix(const Fix& x) {
  std::lock_guard<std::mutex> g(mx);
  if (st != State::Recording || !x.valid || x.mode < 2 || x.hdop > 6) return;
  if (have && !gap) {
    float d = geo::distance(last.lat, last.lon, x.lat, x.lon);
    uint32_t dt = millis() - lastMs;
    float need = std::max(4.f, x.hdop * 2.5f);  // ignore jitter while standing still
    if (d < need && !(dt > 60000 && d > 2)) return;
    if (dt && d / (dt / 1000.f) > 80) return;   // impossible jump
  }
  TrackPoint p{x.lat, x.lon, x.alt, x.utc ? x.utc : (uint32_t)time(nullptr), gap};
  int n = f ? fprintf(f, "<trkpt lat=\"%.6f\" lon=\"%.6f\"><ele>%.1f</ele><time>%s</time></trkpt>\n", p.lat, p.lon, p.ele, iso(p.t).c_str()) : -1;
  if (n < 0) full = true;
  ts.add(p);
  auto w = geo::toWorld(p.lat, p.lon);
  line.push_back({(uint32_t)(w.x * 4294967296.0), (uint32_t)(w.y * 4294967296.0), p.gap});
  last = p; have = true; gap = false; lastMs = millis(); ver++;
  if (millis() - lastSync > 20000) sync();
}
State state() { return st; }
TrackStats stats() { std::lock_guard<std::mutex> g(mx); return ts; }
uint32_t elapsed() { return (accum + (st == State::Recording ? millis() - t0 : 0)) / 1000; }
bool lowSpace() { return full; }
uint32_t version() { return ver; }
void copyLine(std::vector<MapPt>& o) { std::lock_guard<std::mutex> g(mx); o = line; }
}  // namespace recorder
