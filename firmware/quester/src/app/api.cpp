#include "api.h"
#include <Arduino.h>
#include <sys/time.h>
#include <unistd.h>
#include <atomic>
#include "../hal/board.h"
#include "../hal/gps.h"
#include "maps.h"
#include "mapview.h"
#include "net.h"
#include "ota.h"
#include "recorder.h"
#include "settings.h"

namespace api {
static std::atomic<bool> mapsChanged{false};
static std::string esc(const std::string& s) {
  std::string o;
  for (char c : s) { if (c == '"' || c == '\\') o += '\\'; if ((uint8_t)c >= 32) o += c; }
  return o;
}
std::string status() {
  Fix f = gps::last();
  auto b = board::readPower();
  auto s = recorder::stats();
  using W = storage::Where;
  char o[760];
  snprintf(o, sizeof o,
           "{\"app\":\"quester\",\"version\":1,\"fw\":\"%s\",\"slot\":\"%s\",\"ota\":%d,\"trial\":%d,\"fix\":%s,\"lat\":%.6f,\"lon\":%.6f,\"alt\":%.0f,\"sats\":%d,\"battery\":%d,\"wifi\":%d,\"ssid\":\"%s\",\"ip\":\"%s\","
           "\"intFree\":%llu,\"intTotal\":%llu,\"sd\":%s,\"sdFree\":%llu,\"sdTotal\":%llu,\"recording\":%d,\"dist\":%.0f,\"imperial\":%s,\"theme\":%d,\"hide\":%d,\"contours\":%d,\"relief\":%d}",
           ota::version(), ota::slot(), (int)ota::supported(), (int)ota::onTrial(), f.valid ? "true" : "false", f.lat, f.lon, f.alt, f.used, b.percent, (int)net::state(), esc(net::ssid()).c_str(), net::ip().c_str(), storage::freeBytes(W::Internal),
           storage::total(W::Internal), storage::sdReady() ? "true" : "false", storage::freeBytes(W::Sd), storage::total(W::Sd), (int)recorder::state(), s.dist, settings.imperial ? "true" : "false", (int)settings.theme, (int)settings.hide, (int)settings.contours, (int)settings.relief);
  return o;
}
std::string files() {
  std::string o = "{\"maps\":[";
  char b[200];
  bool first = true;
  for (auto& m : maps.list()) {
    snprintf(b, sizeof b, "\"size\":%llu,\"sd\":%d,\"zoom\":%d,\"relief\":%d,\"lines\":%d,\"box\":[%.5f,%.5f,%.5f,%.5f]}", m.size, (int)m.where, m.maxZoom, m.relief, m.lines, m.minLat, m.minLon, m.maxLat, m.maxLon);
    o += (first ? "" : ",") + ("{\"path\":\"" + esc(m.path)) + "\",\"name\":\"" + esc(m.name) + "\"," + b;
    first = false;
  }
  o += "],\"trails\":[";
  first = true;
  for (const char* d : {"routes", "tracks"}) for (auto& f : storage::list(d, ".gpx")) {
    snprintf(b, sizeof b, "\"size\":%llu,\"sd\":%d,\"route\":%d}", f.size, (int)f.where, d[0] == 'r');
    o += (first ? "" : ",") + ("{\"path\":\"" + esc(f.path)) + "\",\"name\":\"" + esc(f.name) + "\"," + b;
    first = false;
  }
  return o + "]}";
}
std::string networks() {
  std::string o = "{\"scanning\":" + std::string(net::scanning() ? "true" : "false") + ",\"networks\":[";
  bool first = true;
  for (auto& a : net::results()) { o += (first ? "" : ",") + ("{\"ssid\":\"" + esc(a.ssid)) + "\",\"rssi\":" + std::to_string(a.rssi) + ",\"open\":" + (a.open ? "true" : "false") + "}"; first = false; }
  return o + "]}";
}
static bool isMap(const std::string& p) { return p.size() > 8 && p.substr(p.size() - 8) == ".pmtiles"; }
bool known(const std::string& p, bool gpxOnly) {
  for (const char* d : {"tracks", "routes"}) for (auto& f : storage::list(d, ".gpx")) if (f.path == p) return true;
  for (auto& f : storage::list("voice", ".wav")) if (f.path == p) return true;
  if (!gpxOnly) for (auto& m : maps.list()) if (m.path == p) return true;
  return false;
}
bool removeFile(const std::string& p) {
  if (!known(p)) return false;
  if (!isMap(p)) return storage::remove(p);
  bool ok = maps.remove(p);
  mapsChanged = true;
  return ok;
}
std::string incoming(const std::string& n, uint64_t size, bool sd, std::string& part, std::string& final) {
  size_t dot = n.rfind('.');
  std::string ext = dot == std::string::npos ? "" : n.substr(dot);
  for (auto& c : ext) c = (char)tolower(c);
  bool map = ext == ".pmtiles" || ext == ".qdem" || ext == ".qtr";
  if (!map && ext != ".gpx") return "Only maps and GPX files can be sent";
  if (sd && !storage::sdReady()) return "No SD card in the device";
  auto w = sd ? storage::Where::Sd : storage::Where::Internal;
  if (!size || storage::freeBytes(w) < size + 65536) return "Not enough free space on the device";
  final = storage::root(w) + (map ? "/maps/" : "/routes/") + storage::cleanName(n.substr(0, dot)) + ext;
  part = final + ".part";
  // A relief or transport file without its map is left over from an interrupted transfer and may be replaced.
  if (map && ext != ".pmtiles" && !known(final.substr(0, final.size() - ext.size()) + ".pmtiles")) unlink(final.c_str());
  if (access(final.c_str(), F_OK) == 0) return "A file with that name is already on the device";
  return "";
}
bool commit(const std::string& part, const std::string& final) {
  if (rename(part.c_str(), final.c_str())) { unlink(part.c_str()); return false; }
  const bool lines = final.size() > 4 && final.substr(final.size() - 4) == ".qtr";  // may be added to a map that is already here
  if (isMap(final) || (lines && known(final.substr(0, final.size() - 4) + ".pmtiles"))) { maps.rescan(); mapsChanged = true; }
  return true;
}
void setClock(long t, int tz) {
  if (tz >= -720 && tz <= 840 && tz != settings.tzMin) { settings.tzMin = (int16_t)tz; settings.save(); }
  if (time(nullptr) < 1750000000 && t > 1750000000) { timeval v{t, 0}; settimeofday(&v, nullptr); board::rtcWrite((uint32_t)t); }
}
void loop() { if (mapsChanged.exchange(false)) mapview::reloadStyle(); }
}  // namespace api
