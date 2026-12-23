#include "trip.h"
#include <cstdlib>
#include <cstring>
#include "gpx.h"
namespace trip {
static std::string safe(const std::string& s) {
  std::string o;
  for (char c : s) o += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '"' ? "&quot;" : std::string(1, (unsigned char)c < 32 ? ' ' : c);
  return o;
}
static std::string plain(const char* a, const char* b) {
  std::string o;
  while (a < b) {
    if (*a != '&') { o += *a++; continue; }
    static const struct { const char* e; char c; } t[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}};
    bool hit = false;
    for (auto& q : t) if (!strncmp(a, q.e, strlen(q.e))) { o += q.c; a += strlen(q.e); hit = true; break; }
    if (!hit) o += *a++;
  }
  return o;
}
static std::string inside(const char* line, const char* tag) {
  const std::string open = std::string("<") + tag + ">", close = std::string("</") + tag + ">";
  const char* a = strstr(line, open.c_str());
  if (!a) return "";
  a += open.size();
  const char* b = strstr(a, close.c_str());
  return b ? plain(a, b) : "";
}
bool save(FILE* f, const std::string& name, const route::Result& r) {
  if (!f || r.points.empty()) return false;
  fprintf(f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"Quester route\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n<metadata><name>%s</name><keywords>%s</keywords><desc>%d %.0f %.0f %.0f %.0f %.0f</desc></metadata>\n",
          safe(name).c_str(), route::key(r.mode), r.found, r.meters, r.seconds, r.up, r.down, r.offPath);
  size_t i = 0;
  float at = 0;
  for (auto& s : r.steps) {
    while (i + 1 < r.points.size()) { float d = geo::distance(r.points[i].lat, r.points[i].lon, r.points[i + 1].lat, r.points[i + 1].lon); if (at + d > s.at + 1) break; at += d; i++; }
    fprintf(f, "<wpt lat=\"%.6f\" lon=\"%.6f\"><name>%s</name><cmt>%.0f %d</cmt></wpt>\n", r.points[i].lat, r.points[i].lon, safe(s.text).c_str(), s.at, s.turn);
  }
  fprintf(f, "<trk><name>%s</name><trkseg>\n", safe(name).c_str());
  for (auto& p : r.points) fprintf(f, "<trkpt lat=\"%.6f\" lon=\"%.6f\"></trkpt>\n", p.lat, p.lon);
  return fprintf(f, "</trkseg></trk></gpx>\n") > 0 && !ferror(f);
}
bool load(FILE* f, std::string& name, route::Result& r) {
  if (!f) return false;
  r = {};
  std::vector<char> line(700);
  bool ours = false;
  while (fgets(line.data(), (int)line.size(), f)) {
    if (strstr(line.data(), "creator=\"Quester route\"")) ours = true;
    if (strstr(line.data(), "<metadata>")) {
      name = inside(line.data(), "name");
      const std::string k = inside(line.data(), "keywords"), d = inside(line.data(), "desc");
      for (int m = 0; m < route::Modes; m++) if (k == route::key((route::Mode)m)) r.mode = (route::Mode)m;
      int found = 0;
      if (sscanf(d.c_str(), "%d %f %f %f %f %f", &found, &r.meters, &r.seconds, &r.up, &r.down, &r.offPath) != 6) return false;
      r.found = found;
    } else if (!strncmp(line.data(), "<wpt ", 5)) {
      route::Step s;
      int t = 0;
      if (sscanf(inside(line.data(), "cmt").c_str(), "%f %d", &s.at, &t) != 2 || t < 0 || t > route::Arrive || r.steps.size() > 3000) continue;
      s.turn = (route::Turn)t;
      s.text = inside(line.data(), "name");
      r.steps.push_back(s);
    } else if (strstr(line.data(), "<trk>")) break;
    if (!ours && strstr(line.data(), "<gpx")) return false;
  }
  if (!ours) return false;
  rewind(f);
  readGpx(f, [&](const TrackPoint& p) { if (r.points.size() < 60000) r.points.push_back({p.lat, p.lon}); });
  return r.points.size() > 1;
}
}  // namespace trip
