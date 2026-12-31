#include "net.h"
#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <cJSON.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <algorithm>
#include <mutex>
#include "../core/geo.h"
#include "../hal/board.h"
#include "settings.h"

namespace net {
static State st = State::Off;
static std::string trySsid, tryPass;
static uint32_t tryAt = 0;
static size_t tryIndex = 0;
static bool lent = false;
static volatile uint32_t used = 0;
static bool manual = false, scanBusy = false, ntp = false;
static std::vector<Ap> aps;
static std::mutex mx;

static void attempt(const std::string& s, const std::string& p) {
  { std::lock_guard<std::mutex> g(mx); trySsid = s; tryPass = p; }
  tryAt = millis();
  st = State::Connecting;
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("quester");
  WiFi.disconnect();
  WiFi.begin(s.c_str(), p.empty() ? nullptr : p.c_str());
}
void begin() {
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  if (settings.wifiOn) setEnabled(true);
}
bool borrow() { if (st != State::Off || settings.networks.empty()) return false; return borrow(settings.networks[0].first, settings.networks[0].second) && !(manual = false); }
bool borrow(const std::string& s, const std::string& p) { if (settings.wifiOn || st == State::Hotspot) return false; lent = manual = true; tryIndex = 0; attempt(s, p); return true; }
void giveBack() { if (lent) setEnabled(false); }
bool borrowed() { return lent; }
uint32_t idle() { return millis() - used; }
void setEnabled(bool on) {
  lent = false;
  if (settings.wifiOn != on) { settings.wifiOn = on; settings.save(); }
  manual = false;
  if (!on) { WiFi.softAPdisconnect(true); WiFi.disconnect(true); WiFi.mode(WIFI_OFF); st = State::Off; return; }
  tryIndex = 0;
  if (settings.networks.empty()) { WiFi.mode(WIFI_STA); st = State::Failed; }
  else attempt(settings.networks[0].first, settings.networks[0].second);
}
void connect(const std::string& s, const std::string& p) {
  if (!settings.wifiOn) { settings.wifiOn = true; settings.save(); }
  manual = true; lent = false;
  attempt(s, p);
}
void startHotspot() {
  lent = false;
  settings.wifiOn = true;
  WiFi.disconnect();
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(hotspotName().c_str(), hotspotPass().c_str());
  st = State::Hotspot;
}
void forget(const std::string& s) {
  auto& n = settings.networks;
  n.erase(std::remove_if(n.begin(), n.end(), [&](auto& e) { return e.first == s; }), n.end());
  settings.save();
  if (ssid() == s) { WiFi.disconnect(); st = State::Failed; }
}
void scan() {
  if (scanBusy) return;
  if (WiFi.getMode() == WIFI_OFF) WiFi.mode(WIFI_STA);
  if (st == State::Connecting) { WiFi.disconnect(); st = State::Failed; }
  scanBusy = WiFi.scanNetworks(true) != WIFI_SCAN_FAILED;
}
bool scanning() { return scanBusy; }
std::vector<Ap> results() { std::lock_guard<std::mutex> g(mx); return aps; }
State state() { return st; }
std::string ssid() { std::lock_guard<std::mutex> g(mx); return st == State::Hotspot ? hotspotName() : trySsid; }
std::string ip() { return (st == State::Hotspot ? WiFi.softAPIP() : WiFi.localIP()).toString().c_str(); }
std::string hotspotName() { return "Quester"; }
std::string hotspotPass() { return "trail" + std::to_string(settings.pin); }

void loop() {
  if (scanBusy) {
    int n = WiFi.scanComplete();
    if (n >= 0) {
      std::vector<Ap> v;
      for (int i = 0; i < n; i++) {
        std::string s = WiFi.SSID(i).c_str();
        if (s.empty() || std::any_of(v.begin(), v.end(), [&](auto& a) { return a.ssid == s; })) continue;
        v.push_back({s, (int)WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
      }
      WiFi.scanDelete();
      std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.rssi > b.rssi; });
      std::lock_guard<std::mutex> g(mx);
      aps.swap(v);
      scanBusy = false;
    } else if (n == WIFI_SCAN_FAILED) scanBusy = false;
  }
  bool up = WiFi.status() == WL_CONNECTED;
  if (st == State::Connecting) {
    if (up) {
      st = State::Online;
      auto& n = settings.networks;
      std::pair<std::string, std::string> e{trySsid, tryPass};
      if (n.empty() || n[0] != e) {
        n.erase(std::remove_if(n.begin(), n.end(), [&](auto& q) { return q.first == e.first; }), n.end());
        n.insert(n.begin(), e);
        if (n.size() > 6) n.resize(6);
        settings.save();
      }
      WiFi.setSleep(true);
      if (!ntp) { configTime(0, 0, "pool.ntp.org", "time.cloudflare.com"); ntp = true; }
      MDNS.begin("quester");
      MDNS.addService("http", "tcp", 80);
    } else if (millis() - tryAt > 15000) {
      if (!manual && ++tryIndex < settings.networks.size()) attempt(settings.networks[tryIndex].first, settings.networks[tryIndex].second);
      else { WiFi.disconnect(); st = State::Failed; }
    }
  } else if (st == State::Online && !up) {
    st = State::Connecting;  // auto-reconnect is on
    tryAt = millis();
    manual = false;
    tryIndex = 0;
    WiFi.reconnect();
  }
}

Https::~Https() { if (h_) esp_http_client_cleanup((esp_http_client_handle_t)h_); }

bool Https::once(const std::string& url, uint64_t off, uint32_t len, std::vector<uint8_t>& out, size_t maxLen) {
  size_t a = url.find("//") + 2, b = url.find('/', a);
  std::string host = url.substr(a, b - a);
  auto h = (esp_http_client_handle_t)h_;
  if (h && host != host_) { esp_http_client_cleanup(h); h = nullptr; h_ = nullptr; }
  if (!h) {
    esp_http_client_config_t c = {};
    c.url = url.c_str();
    c.crt_bundle_attach = esp_crt_bundle_attach;
    c.timeout_ms = 15000;
    c.buffer_size = 4096;
    c.buffer_size_tx = 1024;
    c.keep_alive_enable = true;
    c.user_agent = "Quester-Handheld/1.0";
    h = esp_http_client_init(&c);
    if (!h) return false;
    h_ = h;
    host_ = host;
  }
  esp_http_client_set_url(h, url.c_str());
  if (len) esp_http_client_set_header(h, "Range", ("bytes=" + std::to_string(off) + "-" + std::to_string(off + len - 1)).c_str());
  else esp_http_client_delete_header(h, "Range");
  status = 0;
  if (esp_http_client_open(h, 0) != ESP_OK) return false;
  int64_t cl = esp_http_client_fetch_headers(h);
  status = esp_http_client_get_status_code(h);
  if (status != (len ? 206 : 200) || (len && cl != len)) return false;
  bool sized = cl > 0;
  if (sized && (uint64_t)cl > maxLen && !len) return false;
  out.resize(sized ? (size_t)cl : 16384);
  size_t got = 0;
  for (;;) {
    if (cancel && *cancel) return false;
    if (got == out.size()) {
      if (sized) break;
      if (out.size() * 2 > maxLen) return false;
      out.resize(out.size() * 2);
    }
    int n = esp_http_client_read(h, (char*)out.data() + got, (int)std::min<size_t>(out.size() - got, 16384));
    if (n < 0) return false;
    if (n == 0) { if (esp_http_client_is_complete_data_received(h)) break; return false; }
    got += n;
  }
  out.resize(got);
  return !len || got == len;
}

bool Https::get(const std::string& url, uint64_t off, uint32_t len, std::vector<uint8_t>& out, size_t maxLen) {
  used = millis();
  for (int t = 0; t < 7; t++) {
    if (cancel && *cancel) return false;
    if (st == State::Online && once(url, off, len, out, maxLen)) return true;
    if (h_) { esp_http_client_cleanup((esp_http_client_handle_t)h_); h_ = nullptr; }
    if (status >= 400 && status < 500 && status != 429) return false;
    delay(400u << std::min(t, 4));
  }
  return false;
}

static std::string encode(const std::string& s) {
  std::string o;
  char b[4];
  for (unsigned char c : s) if (isalnum(c)) o += (char)c; else { snprintf(b, sizeof b, "%%%02X", c); o += b; }
  return o;
}
static std::string str(cJSON* o, const char* k) { cJSON* v = cJSON_GetObjectItem(o, k); return cJSON_IsString(v) ? v->valuestring : ""; }
static double num(cJSON* v) { return cJSON_IsNumber(v) ? v->valuedouble : cJSON_IsString(v) ? atof(v->valuestring) : 0; }

bool searchPlaces(const std::string& q, std::vector<Place>& out) {
  Https h;
  std::vector<uint8_t> b;
  out.clear();
  if (!h.get("https://nominatim.openstreetmap.org/search?format=jsonv2&limit=8&q=" + encode(q), 0, 0, b, 200000)) return false;
  cJSON* j = cJSON_ParseWithLength((char*)b.data(), b.size());
  cJSON* e;
  cJSON_ArrayForEach(e, j) {
    Place p;
    p.detail = str(e, "display_name");
    p.name = str(e, "name");
    if (p.name.empty()) p.name = p.detail.substr(0, p.detail.find(','));
    size_t c = p.detail.find(", ");
    p.detail = c == std::string::npos ? "" : p.detail.substr(c + 2);
    p.lat = num(cJSON_GetObjectItem(e, "lat")); p.lon = num(cJSON_GetObjectItem(e, "lon"));
    cJSON* bb = cJSON_GetObjectItem(e, "boundingbox");
    p.minLat = num(cJSON_GetArrayItem(bb, 0)); p.maxLat = num(cJSON_GetArrayItem(bb, 1));
    p.minLon = num(cJSON_GetArrayItem(bb, 2)); p.maxLon = num(cJSON_GetArrayItem(bb, 3));
    std::string t = str(e, "type");
    p.park = t == "national_park" || t == "protected_area" || t == "nature_reserve" || t == "park";
    out.push_back(p);
  }
  cJSON_Delete(j);
  return true;
}

bool parksNear(double lat, double lon, std::vector<Place>& out) {
  char q[400];
  snprintf(q, sizeof q,
           "[out:json][timeout:25];(relation[boundary=national_park][name](around:120000,%.4f,%.4f);"
           "relation[leisure=nature_reserve][name](around:35000,%.4f,%.4f);way[leisure=nature_reserve][name](around:15000,%.4f,%.4f););out tags bb 60;",
           lat, lon, lat, lon, lat, lon);
  Https h;
  std::vector<uint8_t> b;
  out.clear();
  if (!h.get("https://overpass-api.de/api/interpreter?data=" + encode(q), 0, 0, b, 400000)) return false;
  cJSON* j = cJSON_ParseWithLength((char*)b.data(), b.size());
  cJSON* e;
  cJSON_ArrayForEach(e, cJSON_GetObjectItem(j, "elements")) {
    cJSON *t = cJSON_GetObjectItem(e, "tags"), *bb = cJSON_GetObjectItem(e, "bounds");
    if (!t || !bb) continue;
    Place p;
    p.name = str(t, "name");
    p.minLat = num(cJSON_GetObjectItem(bb, "minlat")); p.maxLat = num(cJSON_GetObjectItem(bb, "maxlat"));
    p.minLon = num(cJSON_GetObjectItem(bb, "minlon")); p.maxLon = num(cJSON_GetObjectItem(bb, "maxlon"));
    p.lat = (p.minLat + p.maxLat) / 2; p.lon = (p.minLon + p.maxLon) / 2;
    p.park = true;
    float km = geo::distance(lat, lon, constrain(lat, p.minLat, p.maxLat), constrain(lon, p.minLon, p.maxLon)) / 1000;
    char d[40];
    if (km < 0.1f) snprintf(d, sizeof d, "You are here");
    else snprintf(d, sizeof d, settings.imperial ? "%.0f mi away" : "%.0f km away", settings.imperial ? km * 0.621f : km);
    p.detail = d;
    out.push_back(p);
  }
  cJSON_Delete(j);
  std::sort(out.begin(), out.end(), [&](const Place& a, const Place& b) {
    auto d = [&](const Place& p) { return geo::distance(lat, lon, constrain(lat, p.minLat, p.maxLat), constrain(lon, p.minLon, p.maxLon)); };
    return d(a) < d(b);
  });
  if (out.size() > 20) out.resize(20);
  return true;
}
}  // namespace net
