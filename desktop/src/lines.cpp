#include "lines.h"
#include <sys/stat.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <map>
#include <queue>
#include <thread>
#include <unordered_map>
#include "http.h"
#include "json.h"
#include "platform.h"
using namespace transit;
namespace lines {
static int every(const std::string& s) {  // "10", "00:07-00:15", "15-20"
  auto one = [](const std::string& t) { int h = 0, m = 0; if (sscanf(t.c_str(), "%d:%d", &h, &m) == 2) return h * 60 + m; return atoi(t.c_str()); };
  size_t d = s.find('-');
  int a = one(s), b = d == std::string::npos ? a : one(s.substr(d + 1));
  return a > 0 && b > 0 ? (a + b) / 2 : 0;
}
static void simplify(std::vector<Pos>& p, double tol) {  // Douglas-Peucker, ends kept
  if (p.size() < 3) return;
  std::vector<char> keep(p.size(), 0);
  keep.front() = keep.back() = 1;
  std::vector<std::pair<size_t, size_t>> todo{{0, p.size() - 1}};
  while (!todo.empty()) {
    auto [a, b] = todo.back(); todo.pop_back();
    double dx = p[b].x - p[a].x, dy = p[b].y - p[a].y, l = dx * dx + dy * dy, far = tol; size_t at = 0;
    for (size_t i = a + 1; i < b; i++) {
      double t = l > 0 ? std::clamp(((p[i].x - p[a].x) * dx + (p[i].y - p[a].y) * dy) / l, 0.0, 1.0) : 0, d = std::hypot(p[a].x + dx * t - p[i].x, p[a].y + dy * t - p[i].y);
      if (d > far) { far = d; at = i; }
    }
    if (at) { keep[at] = 1; todo.push_back({a, at}); todo.push_back({at, b}); }
  }
  size_t n = 0;
  for (size_t i = 0; i < p.size(); i++) if (keep[i]) p[n++] = p[i];
  p.resize(n);
}
bool convert(const std::string& json, Data& d) {
  d = {};
  Json j = Json::parse(json);
  auto& all = j["elements"].a;
  if (j["elements"].t != Json::Arr || j["remark"].s.find("error") != std::string::npos) return false;
  struct Place { Pos p; std::string name; };
  struct Way { std::vector<uint64_t> ids; std::vector<Pos> pts; };
  std::unordered_map<uint64_t, Place> nodes, areas;
  std::unordered_map<uint64_t, Way> ways;
  auto id = [](const Json& v) { return (uint64_t)v.n; };
  for (auto& e : all) {
    auto& t = e["type"].s;
    if (t == "node") nodes[id(e["id"])] = {toPos({e["lat"].num(), e["lon"].num()}), e["tags"]["name"].s};
    else if (t == "way") {
      Way w;
      auto &g = e["geometry"].a, &n = e["nodes"].a;
      double la = 0, lo = 0; int c = 0;
      for (size_t i = 0; i < g.size(); i++) if (g[i].t == Json::Obj && i < n.size()) { la += g[i]["lat"].num(); lo += g[i]["lon"].num(); c++; w.ids.push_back(id(n[i])); w.pts.push_back(toPos({g[i]["lat"].num(), g[i]["lon"].num()})); } else { w.ids.push_back(0); w.pts.push_back({}); }
      if (c) areas[id(e["id"])] = {toPos({la / c, lo / c}), e["tags"]["name"].s};
      ways[id(e["id"])] = std::move(w);
    }
  }
  std::map<std::string, uint32_t> names{{"", 0}};
  d.text.push_back(0);
  auto put = [&](const std::string& s) { auto [i, fresh] = names.insert({s, (uint32_t)d.text.size()}); if (fresh) { d.text.insert(d.text.end(), s.begin(), s.end()); d.text.push_back(0); } return i->second; };
  std::map<std::pair<int, uint64_t>, uint32_t> stopOf;
  for (auto& e : all) {
    if (e["type"].s != "relation") continue;
    auto& t = e["tags"];
    auto& r = t["route"].s;
    const uint8_t kind = r == "bus" || r == "trolleybus" ? Bus : r == "tram" || r == "light_rail" ? Tram : r == "subway" || r == "monorail" ? Metro : r == "train" ? Train : r == "ferry" ? Ferry : Cable;
    const std::string& service = t["service"].s;
    if (service == "night" || service == "tourism" || t["by_night"].s == "only" || t["state"].s == "proposed") continue;
    struct Halt { int type; uint64_t ref; Pos p; std::string name; };
    std::vector<Halt> stops, platforms;
    std::vector<const Way*> track;
    for (auto& m : e["members"].a) {
      auto &role = m["role"].s, &ty = m["type"].s;
      const uint64_t ref = id(m["ref"]);
      if (ty == "node") { auto i = nodes.find(ref); if (i != nodes.end() && (role.empty() || !role.compare(0, 4, "stop") || !role.compare(0, 8, "platform") || role == "forward" || role == "backward")) (role.compare(0, 8, "platform") ? stops : platforms).push_back({0, ref, i->second.p, i->second.name}); }
      else if (ty == "way") {
        if (!role.compare(0, 8, "platform")) { auto i = areas.find(ref); if (i != areas.end()) platforms.push_back({1, ref, i->second.p, i->second.name}); }
        else if (role != "station") { auto i = ways.find(ref); if (i != ways.end()) track.push_back(&i->second); }
      }
    }
    // Mappers list stopping points, platforms or both; whichever list is longer is the complete one.
    auto& use = stops.size() >= platforms.size() ? stops : platforms;
    if (use.size() < 2 || use.size() > 400) continue;
    if (&use == &stops) for (auto& s : use) if (s.name.empty()) for (auto& p : platforms) if (std::hypot((double)p.p.x - s.p.x, (double)p.p.y - s.p.y) < 300 && !p.name.empty()) { s.name = p.name; break; }
    // The line's own network, to follow it from stop to stop.
    std::unordered_map<uint64_t, uint32_t> at;
    std::vector<Pos> pt; std::vector<std::vector<uint32_t>> nb;
    for (auto* w : track) { uint32_t prev = ~0u; for (size_t i = 0; i < w->ids.size(); i++) { if (!w->ids[i]) { prev = ~0u; continue; } auto [k, fresh] = at.insert({w->ids[i], (uint32_t)pt.size()}); if (fresh) { pt.push_back(w->pts[i]); nb.emplace_back(); } if (prev != ~0u) { nb[prev].push_back(k->second); nb[k->second].push_back(prev); } prev = k->second; } }
    const double unit = geo::kEquator * std::cos(toLatLon(use[0].p).lat * geo::kPi / 180) / (4096.0 * 32768);
    auto dist = [&](Pos a, Pos b) { return std::hypot((double)a.x - b.x, (double)a.y - b.y) * unit; };
    auto nearest = [&](Pos p) { uint32_t b = ~0u; double bd = 120; for (uint32_t i = 0; i < pt.size(); i++) { double g = dist(p, pt[i]); if (g < bd) { bd = g; b = i; } } return b; };
    std::vector<uint32_t> on; for (auto& s : use) on.push_back(nearest(s.p));
    std::vector<std::vector<Pos>> shape(use.size()); std::vector<double> len(use.size(), 0);
    std::vector<double> cost(pt.size(), 1e18); std::vector<uint32_t> via(pt.size(), ~0u), touched;
    for (size_t i = 1; i < use.size(); i++) {
      const double straight = dist(use[i - 1].p, use[i].p);
      len[i] = straight * 1.15;
      if (on[i - 1] == ~0u || on[i] == ~0u || on[i] == on[i - 1]) continue;
      using It = std::pair<double, uint32_t>; std::priority_queue<It, std::vector<It>, std::greater<It>> q;
      for (auto k : touched) { cost[k] = 1e18; via[k] = ~0u; } touched.clear();
      cost[on[i - 1]] = 0; touched.push_back(on[i - 1]); q.push({0, on[i - 1]});
      const double limit = straight * 4 + 800;
      while (!q.empty()) { auto [c, k] = q.top(); q.pop(); if (k == on[i]) break; if (c > cost[k]) continue; for (auto x : nb[k]) { double g = c + dist(pt[k], pt[x]); if (g < cost[x] && g < limit) { if (cost[x] > 1e17) touched.push_back(x); cost[x] = g; via[x] = k; q.push({g, x}); } } }
      if (cost[on[i]] > 1e17) continue;
      len[i] = cost[on[i]];
      for (uint32_t k = on[i]; k != ~0u; k = via[k]) shape[i].push_back(pt[k]);
      std::reverse(shape[i].begin(), shape[i].end());
      simplify(shape[i], 8 / unit);
      if (shape[i].size() > 60000) shape[i].clear();
    }
    std::vector<uint32_t> ids;
    for (auto& s : use) { auto [k, fresh] = stopOf.insert({{s.type, s.ref}, (uint32_t)d.stops.size()}); if (fresh) d.stops.push_back({s.p, put(s.name)}); ids.push_back(k->second); }
    static const float speed[] = {5.5f, 6, 11, 17, 7, 4.5f}, dwell[] = {20, 20, 30, 45, 120, 45}; static const int usual[] = {15, 10, 8, 30, 45, 15};
    int ev = every(t["interval"].s); if (!ev) ev = service == "high_speed" || service == "long_distance" ? 90 : usual[kind];
    const std::string title = !t["ref"].s.empty() ? t["ref"].s : t["name"].s;
    const bool both = t["public_transport:version"].s != "2";  // the older scheme has one entry for both directions
    for (int back = 0; back <= (both ? 1 : 0); back++) {
      std::string to = back ? t["from"].s : t["to"].s; if (to.empty()) to = back ? use.front().name : use.back().name;
      const uint32_t first = (uint32_t)d.calls.size(), n = (uint32_t)use.size();
      for (uint32_t i = 0; i < n; i++) {
        const uint32_t s = back ? n - 1 - i : i, hop = back ? s + 1 : s;
        Call c{ids[s], (uint32_t)d.shapes.size(), 0, 0};
        if (i) { auto g = shape[hop]; if (back) std::reverse(g.begin(), g.end()); c.bends = (uint16_t)g.size(); d.shapes.insert(d.shapes.end(), g.begin(), g.end()); c.ride = (uint16_t)std::min(60000.0, len[hop] / speed[kind] + dwell[kind]); }
        d.calls.push_back(c);
      }
      d.lines.push_back({put(title), put(to), first, (uint16_t)n, kind, (uint8_t)std::min(ev, 240)});
    }
  }
  std::vector<uint32_t> order(d.stops.size()), where(d.stops.size());
  for (uint32_t i = 0; i < order.size(); i++) order[i] = i;
  std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return d.stops[a].p.x < d.stops[b].p.x; });
  std::vector<Stop> sorted;
  for (uint32_t i = 0; i < order.size(); i++) { where[order[i]] = i; sorted.push_back(d.stops[order[i]]); }
  d.stops.swap(sorted);
  for (auto& c : d.calls) c.stop = where[c.stop];
  return true;
}
std::string fetch(const world::Area& a, Data& out, std::atomic<bool>& cancel) {
  const double q = .05, s = std::floor(a.s / q) * q, w = std::floor(a.w / q) * q, n = std::ceil(a.n / q) * q, e = std::ceil(a.e / q) * q;
  if (geo::distance(s, w, n, e) > 140000) return "That area is too large for public transport lines";
  char bb[80], name[120];
  snprintf(bb, sizeof bb, "%.2f,%.2f,%.2f,%.2f", s, w, n, e);
  snprintf(name, sizeof name, "/lines1-%.2f_%.2f_%.2f_%.2f", s, w, n, e);
  const std::string file = world::cacheDir() + name;
  struct stat st;
  if (!stat(file.c_str(), &st) && time(nullptr) - st.st_mtime < 7 * 86400) if (FILE* f = fopen(file.c_str(), "rb")) { bool ok = out.load(f, 200000000); fclose(f); if (ok) return ""; }
  std::string b(bb), body, query = "[out:json][timeout:50];relation[type=route][route~\"^(bus|trolleybus|tram|light_rail|subway|train|monorail|ferry|funicular|aerialway)$\"](" + b + ")->.r;.r out body;node(r.r)(" + b + ");out body qt;way(r.r)(" + b + ");out body geom(" + b + ") qt;";
  long code = 0;
  for (int i = 0, wait = 5; i < 5; i++, wait *= 2) {  // the service is shared and often busy: ask again, more slowly each time
    http::Opt o; o.cancel = &cancel; o.timeout = 70;
    body.clear();
    code = http::request("https://overpass-api.de/api/interpreter?data=" + http::encode(query), body, o);
    if (code == 200 || code == 400 || cancel) break;
    for (int k = 0; k < wait * 10 && !cancel; k++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  if (cancel) return "Cancelled";
  if (code != 200) return "The public transport service is busy. Try again in a few minutes";
  if (!convert(body, out)) return "The public transport service gave no usable answer. Try again later";
  if (FILE* f = fopen((file + ".part").c_str(), "wb")) { bool ok = out.save(f); if (fclose(f) || !ok || !platform::replace(file + ".part", file)) unlink((file + ".part").c_str()); }
  return "";
}
}  // namespace lines
