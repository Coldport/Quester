// Quester for the laptop: pick any place on Earth, build an offline map, put it on the device.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>
#include "../../firmware/quester/src/core/geo.h"
#include "../../firmware/quester/src/core/gpx.h"
#include "../../firmware/quester/src/core/version.h"
#include "../../firmware/quester/src/core/trip.h"
#include "lines.h"
#include "planner.h"
#include "device.h"
#include "icons.h"
#include "mapcanvas.h"
#include "platform.h"

static ImFont *fText, *fBold, *fIcon;
static SDL_Window* win;
static std::string support;
static std::mutex mx;                       // guards everything below that worker threads touch
static std::string toast; static double toastAt = -99;
static void say(const std::string& s) { std::lock_guard<std::mutex> g(mx); toast = s; toastAt = (double)SDL_GetTicks() / 1000; }

static constexpr ImU32 kCream = IM_COL32(246, 235, 203, 255), kMuted = IM_COL32(190, 178, 146, 255), kBlaze = IM_COL32(245, 179, 53, 255), kInk = IM_COL32(18, 28, 21, 255),
                       kPine = IM_COL32(27, 44, 34, 255), kWood = IM_COL32(74, 47, 28, 255), kEdge = IM_COL32(139, 101, 64, 255), kMoss = IM_COL32(79, 127, 63, 255), kRed = IM_COL32(217, 72, 43, 255);
static std::string fmt(const char* f, ...) { char b[300]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); return b; }
static std::string bytes(uint64_t b) { return b >= 1000000000 ? fmt("%.1f GB", b / 1e9) : b >= 10000000 ? fmt("%.0f MB", b / 1e6) : b >= 100000 ? fmt("%.1f MB", b / 1e6) : fmt("%u KB", (unsigned)((b + 999) / 1000)); }

// ---- state ----
static int tab = 0;
static char query[120] = "", mapName[32] = "", wifiHost[80] = "", wifiCode[12] = "", ssid[64] = "", pass[64] = "";
static std::vector<world::Place> places; static bool searching = false, placesArePark = false; static std::string placesNote;
static int look = 0, hideMask = 0;
static bool showContours = true, showRelief = true;
static const char* const kThemeNames[] = {"Trail sign", "Compass", "Street racer", "Vice coast", "Fantasy map", "Blueprint", "Terminal", "Arctic", "Red planet", "Nordic"};
static constexpr int kThemeCount = IM_ARRAYSIZE(kThemeNames);
static bool high = false, relief = true, night = false, imperial = false, toSd = true, haveArea = false, removeAsk = false;
static world::Plan plan; static bool planning = false, planStale = false; static double planAt = 0; static std::atomic<bool> planCancel{false};
static world::Progress prog; static int phase = 0;  // 0 idle, 1 downloading, 2 sending, 3 updating over the air or cable, 4 installing by cable
static std::shared_ptr<flash::Firmware> firmware; static std::string firmwarePath; static bool installAsk = false;
static DevFile removeFile;
static bool withLines = false;   // public transport lines in new maps
static std::string trailTitle, trailInfo;

static void setArea(const world::Area& a, const std::string& name) {
  canvas::overlay.area = a; canvas::overlay.showArea = haveArea = true;
  snprintf(mapName, sizeof mapName, "%s", world::cleanName(name).c_str());
  planStale = true; planAt = ImGui::GetTime();
}
static void useView() { setArea(canvas::view(.17f), mapName[0] ? mapName : "My map"); }
static void doSearch(bool park) {
  if (searching) return;
  searching = true; placesArePark = park; places.clear(); placesNote.clear();
  std::string q = query; world::Area v = canvas::view();
  std::thread([=] {
    std::vector<world::Place> r;
    bool ok = park ? world::parks(v, r) : world::search(q, r);
    std::lock_guard<std::mutex> g(mx);
    places = r; searching = false;
    placesNote = !ok ? "The search service did not answer. Try again in a moment." : r.empty() ? (park ? "No named parks in this view. Zoom out or move the map." : "Nothing found. Try a shorter name.") : "";
  }).detach();
}
static void replan() {
  if (!haveArea || !planStale || planning || ImGui::GetTime() - planAt < .6) return;
  planStale = false; planning = true; planCancel = false;
  auto a = canvas::overlay.area; int z = high ? 15 : 14; bool r = relief;
  std::thread([=] { auto p = world::measure(a, z, r, planCancel); std::lock_guard<std::mutex> g(mx); plan = p; planning = false; }).detach();
}
static void sendToDevice(std::vector<std::string> f, bool sd, const std::string& name, bool temp, const std::string& extra = "") {
  uint64_t t = 0; struct stat s;
  for (auto& x : f) if (!stat(x.c_str(), &s)) t += (uint64_t)s.st_size;
  prog.done = 0; prog.total = t; prog.cancel = false; phase = 2;
  device::sendFiles(f, sd, &prog, [=](std::string e) { if (temp) for (auto& x : f) unlink(x.c_str()); phase = 0; if (temp && !f.empty()) rmdir(f[0].substr(0, f[0].find_last_of("/\\")).c_str()); say(e.empty() ? name + " is on your device" + extra : e); });
}
static bool saveTo(const std::string& file, const std::function<bool(FILE*)>& fn) { FILE* f = fopen(file.c_str(), "wb"); if (!f) return false; bool ok = fn(f); return !fclose(f) && ok; }
struct Job { world::Area area; int zoom; bool relief, map, sd; std::string name; world::Along along; bool wantLines = false; std::shared_ptr<const transit::Data> lines; std::shared_ptr<const route::Result> route; std::string title; };
static void start(Job j) {
  std::string n = world::cleanName(j.name), base = support + "/outbox-" + std::to_string(SDL_GetTicks());
  prog.done = 0; prog.total = 0; prog.cancel = false; phase = 1;
  std::thread([=] {
    platform::makeDir(base);
    std::string b = base + "/" + n, e, extra;
    std::vector<std::string> f;
    auto bail = [&] { for (auto& x : f) unlink(x.c_str()); rmdir(base.c_str()); phase = 0; say(e); };
    auto lines = j.lines;
    if (j.map && j.wantLines && !lines) {
      auto d = std::make_shared<transit::Data>();
      std::string why = lines::fetch(j.area, *d, prog.cancel);
      if (prog.cancel) { e = "Cancelled"; return bail(); }
      if (why.empty()) lines = d; else extra = ", without public transport: " + why;
    }
    if (j.map && lines && !lines->lines.empty()) { f.push_back(b + ".qtr"); if (!saveTo(f.back(), [&](FILE* o) { return lines->save(o); })) { e = "Could not write the transport file"; return bail(); } }
    if (j.map) {
      e = world::build(j.area, j.zoom, j.relief, n, b, prog, j.along);
      if (!e.empty()) return bail();
      if (j.relief) f.push_back(b + ".qdem");  // helpers first: the map only appears once it is complete
      f.push_back(b + ".pmtiles");
    }
    if (j.route) { f.push_back(b + ".gpx"); if (!saveTo(f.back(), [&](FILE* o) { return trip::save(o, j.title, *j.route); })) { e = "Could not write the route"; return bail(); } }
    sendToDevice(f, j.sd, n, true, extra);
  }).detach();
}
static void addLines(const DevFile& m) {  // to a map that is on the device already
  std::string base = support + "/outbox-" + std::to_string(SDL_GetTicks()), stem = platform::fileName(m.path);
  stem = stem.substr(0, stem.rfind('.'));
  prog.done = 0; prog.total = 0; prog.cancel = false; phase = 1;
  std::thread([=] {
    transit::Data d;
    std::string e = lines::fetch(m.box, d, prog.cancel);
    if (e.empty() && d.lines.empty()) e = "There are no public transport lines on that map";
    if (!e.empty()) { phase = 0; return say(e); }
    platform::makeDir(base);
    const std::string f = base + "/" + stem + ".qtr";
    if (!saveTo(f, [&](FILE* o) { return d.save(o); })) { unlink(f.c_str()); rmdir(base.c_str()); phase = 0; return say("Could not write the transport file"); }
    sendToDevice({f}, m.sd, "Public transport for " + m.name, true);
  }).detach();
}
static void startBuild(bool sd) { Job j{canvas::overlay.area, high ? 15 : 14, relief, true, sd, mapName, {}}; j.wantLines = withLines; start(j); }
static bool showTrail
(const std::string& file, const std::string& name) {
  FILE* f = fopen(file.c_str(), "rb");
  if (!f) return false;
  std::vector<GeoPt> v; TrackStats st; world::Area a{90, 180, -90, -180};
  readGpx(f, [&](const TrackPoint& p) { v.push_back({p.lat, p.lon, p.gap}); st.add(p); a.s = std::min(a.s, p.lat); a.n = std::max(a.n, p.lat); a.w = std::min(a.w, p.lon); a.e = std::max(a.e, p.lon); });
  fclose(f);
  if (v.empty()) return false;
  std::lock_guard<std::mutex> g(mx);
  canvas::overlay.trail = v; canvas::fit(a);
  trailTitle = name;
  trailInfo = (imperial ? fmt("%.2f mi, %.0f ft up", st.dist / 1609.34, st.up * 3.281) : fmt("%.2f km, %.0f m up", st.dist / 1000, st.up)) + (st.end > st.start ? fmt(", %u:%02u h", (st.end - st.start) / 3600, (st.end - st.start) / 60 % 60) : "");
  return true;
}
static void sendPath(const std::string& p) {
  std::string l = p; for (auto& c : l) c = (char)tolower(c);
  auto ends = [&](const char* e) { size_t n = strlen(e); return l.size() > n && l.compare(l.size() - n, n, e) == 0; };
  if (!ends(".gpx") && !ends(".pmtiles")) return say("Quester can send GPX trails and PMTiles maps");
  if (device::state().link == DevState::None) return say("Connect your device first");
  if (phase) return say("Wait for the current transfer to finish");
  sendToDevice({p}, toSd && device::state().sd, platform::fileName(p), false);
}

// ---- widgets ----
static void text(ImFont* f, float s, ImU32 c, const std::string& t, float wrap = 0) { ImGui::PushFont(f, s); ImGui::PushStyleColor(ImGuiCol_Text, c); if (wrap >= 0) ImGui::PushTextWrapPos(wrap); ImGui::TextUnformatted(t.c_str()); if (wrap >= 0) ImGui::PopTextWrapPos(); ImGui::PopStyleColor(); ImGui::PopFont(); }
static bool button(const char* icon, const char* label, ImVec2 size, ImU32 bg = kWood, bool on = true) {
  ImGui::PushID(label); ImGui::BeginDisabled(!on);
  ImVec2 p = ImGui::GetCursorScreenPos();
  if (size.x <= 0) size.x = ImGui::GetContentRegionAvail().x;
  bool hit = ImGui::InvisibleButton("b", size), hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  ImDrawList* d = ImGui::GetWindowDrawList();
  ImVec4 c = ImGui::ColorConvertU32ToFloat4(bg); float k = act ? .85f : hov ? 1.14f : 1; c.x = std::min(c.x * k, 1.f); c.y = std::min(c.y * k, 1.f); c.z = std::min(c.z * k, 1.f); if (!on) c.w = .4f;
  ImVec2 e(p.x + size.x, p.y + size.y);
  d->AddRectFilled(p, e, ImGui::ColorConvertFloat4ToU32(c), 9);
  if (bg == kWood) d->AddRect(p, e, kEdge, 9, 1.5f);
  if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible) d->AddRect({p.x - 2, p.y - 2}, {e.x + 2, e.y + 2}, kBlaze, 11, 2);
  ImU32 ink = bg == kBlaze ? kInk : kCream; if (!on) ink = (ink & 0xFFFFFF) | 0x90000000;
  ImVec2 t = fText->CalcTextSizeA(16, 1e4f, 0, label); float w = t.x + (icon ? 26 : 0), x = p.x + (size.x - w) / 2;
  if (icon) d->AddText(fIcon, 20, {x, p.y + size.y / 2 - 10}, ink, icon);
  d->AddText(fText, 16, {x + (icon ? 26 : 0), p.y + (size.y - t.y) / 2}, ink, label);
  ImGui::EndDisabled(); ImGui::PopID();
  return hit && on;
}
// A trail sign: icon, title, detail. Returns true when clicked; extra trailing space is left for small buttons.
static bool sign(const char* icon, const std::string& title, const std::string& sub, float reserve = 0) {
  float w = ImGui::GetContentRegionAvail().x, h = 54;
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::SetNextItemAllowOverlap();
  bool hit = ImGui::InvisibleButton("s", {w, h}), hov = ImGui::IsItemHovered();
  ImDrawList* d = ImGui::GetWindowDrawList();
  d->AddRectFilled(p, {p.x + w, p.y + h}, hov ? IM_COL32(96, 63, 38, 255) : kWood, 9);
  d->AddRect(p, {p.x + w, p.y + h}, kEdge, 9, 1.5f);
  d->AddText(fIcon, 24, {p.x + 12, p.y + 15}, kBlaze, icon);
  d->PushClipRect(p, {p.x + w - reserve - 8, p.y + h}, true);
  d->AddText(fText, 17, {p.x + 46, p.y + (sub.empty() ? 17 : 7)}, kCream, title.c_str());
  if (!sub.empty()) d->AddText(fText, 14, {p.x + 46, p.y + 29}, kMuted, sub.c_str());
  d->PopClipRect();
  return hit;
}
static bool iconBtn(const char* icon, const char* tip, float x, float y) {
  ImGui::SetCursorScreenPos({x, y});
  ImGui::PushID(tip);
  bool hit = ImGui::InvisibleButton("i", {32, 32}), hov = ImGui::IsItemHovered();
  if (hov) { ImGui::GetWindowDrawList()->AddCircleFilled({x + 16, y + 16}, 16, IM_COL32(255, 255, 255, 36)); ImGui::SetTooltip("%s", tip); }
  ImGui::GetWindowDrawList()->AddText(fIcon, 20, {x + 6, y + 6}, kCream, icon);
  ImGui::PopID();
  return hit;
}
static void heading(const char* t) { ImGui::Dummy({0, 6}); text(fBold, 19, kCream, t); }
static bool field(const char* id, const char* hint, char* b, size_t n, float w, ImGuiInputTextFlags f = 0) { ImGui::SetNextItemWidth(w); return ImGui::InputTextWithHint(id, hint, b, n, f | ImGuiInputTextFlags_EnterReturnsTrue); }

static void header(float w) {
  ImDrawList* d = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetWindowPos();
  d->AddRectFilledMultiColor(p, {p.x + w, p.y + 104}, IM_COL32(24, 34, 34, 255), IM_COL32(24, 34, 34, 255), IM_COL32(120, 72, 44, 255), IM_COL32(86, 58, 44, 255));
  static const ImU32 col[3] = {IM_COL32(45, 62, 50, 255), IM_COL32(35, 52, 41, 255), kPine};
  for (int k = 0; k < 3; k++) for (float x = 0; x < w; x += 2) {
    float r = 66 + k * 13 + (13 - k * 3) * (sinf(x * .017f + k * 2.1f) + .5f * sinf(x * .043f + k * 4.7f));
    if (k == 2) { float q = fabsf(fmodf(x, 18) - 9); int s = ((int)(x / 18) * 7919) % 11; r = std::min(r, r - (15 + s) + q * 2.4f); }
    d->AddRectFilled({p.x + x, p.y + std::min(r, 104.f)}, {p.x + x + 2, p.y + 104}, col[k]);
  }
  d->AddText(fBold, 34, {p.x + 20, p.y + 14}, kCream, "Quester");
}
static void deviceBar(const DevState& s) {
  const char* t = s.link == DevState::Usb ? "Connected by USB" : s.link == DevState::Wifi ? "Connected by Wi-Fi" : "No device connected";
  ImDrawList* d = ImGui::GetWindowDrawList(); ImVec2 p = ImGui::GetCursorScreenPos();
  d->AddCircleFilled({p.x + 7, p.y + 11}, 5, s.link ? IM_COL32(143, 209, 106, 255) : kRed);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 20);
  text(fText, 16, kCream, std::string(t) + (s.link && s.battery >= 0 ? fmt(", battery %d%%", s.battery) : ""));
}

static void mapsTab(const DevState& s) {
  bool go = field("##q", "Any town, trail, mountain or park", query, sizeof query, ImGui::GetContentRegionAvail().x - 92);
  ImGui::SameLine();
  if ((button(nullptr, "Search", {84, 36}) || go) && query[0]) doSearch(false);
  float half = (ImGui::GetContentRegionAvail().x - 8) / 2;
  if (button(IC_TREES, "Parks in view", {half, 36})) doSearch(true);
  ImGui::SameLine(0, 8);
  if (button(IC_LAYERS_INTERSECT, "Use this view", {half, 36})) { places.clear(); placesNote.clear(); useView(); }
  std::vector<world::Place> pl; std::string note; bool busy; world::Plan P; bool pbusy;
  { std::lock_guard<std::mutex> g(mx); pl = places; note = placesNote; busy = searching; P = plan; pbusy = planning; }
  if (busy) text(fText, 15, kMuted, "Searching...");
  if (!note.empty()) text(fText, 15, kMuted, note);
  if (!pl.empty()) {
    ImGui::BeginChild("hits", {0, std::min(290.f, pl.size() * 60.f)});
    for (size_t i = 0; i < pl.size(); i++) {
      ImGui::PushID((int)i);
      if (sign(pl[i].park ? IC_TREES : IC_MAP_PIN, pl[i].name, pl[i].detail)) {
        auto a = pl[i].box; double km = geo::distance(a.s, a.w, a.n, a.e) / 1000;
        if (!pl[i].park && km < 8) { double q = 5 / 111.2, r = q / cos(pl[i].lat * geo::kPi / 180); a = {pl[i].lat - q, pl[i].lon - r, pl[i].lat + q, pl[i].lon + r}; }
        else { double q = .7 / 111.2, r = q / cos(pl[i].lat * geo::kPi / 180); a = {a.s - q, a.w - r, a.n + q, a.e + r}; }
        setArea(a, pl[i].name); canvas::fit(a);
        std::lock_guard<std::mutex> g(mx); places.clear();
      }
      ImGui::PopID();
    }
    ImGui::EndChild();
  }
  if (haveArea) {
    heading("New map");
    field("##name", "Map name", mapName, sizeof mapName, -1);
    auto& a = canvas::overlay.area; double k = imperial ? .621 : 1;
    text(fText, 15, kMuted, fmt("%.1f by %.1f %s. Drag the red corners to adjust.", geo::distance((a.s + a.n) / 2, a.w, (a.s + a.n) / 2, a.e) / 1000 * k, geo::distance(a.s, a.w, a.n, a.w) / 1000 * k, imperial ? "miles" : "km"));
    if (ImGui::Checkbox("Contour lines and hill shading", &relief)) { planStale = true; planAt = 0; }
    if (ImGui::Checkbox("High detail (every small path, larger)", &high)) { planStale = true; planAt = 0; }
    ImGui::Checkbox("Public transport lines, where there are any", &withLines);
    text(fText, 15, kMuted, "Save to");
    if (!s.sd) toSd = false;
    ImGui::BeginDisabled(!s.sd);
    if (ImGui::RadioButton(s.sd ? fmt("SD card, %s free", bytes(s.sdFree).c_str()).c_str() : "SD card (none in the device)", toSd)) toSd = true;
    ImGui::EndDisabled();
    if (ImGui::RadioButton(s.link ? fmt("Internal storage, %s free", bytes(s.intFree).c_str()).c_str() : "Internal storage", !toSd)) toSd = false;
    bool stale = pbusy || planStale, fits = P.bytes + 65536 < (toSd ? s.sdFree : s.intFree);
    text(fBold, 18, !stale && (!P.error.empty() || (s.link && !fits)) ? IM_COL32(255, 150, 120, 255) : kBlaze, stale ? "Measuring..." : !P.error.empty() ? P.error : "Size " + bytes(P.bytes) + (s.link && !fits ? ": does not fit there" : ""));
    if (!phase && button(IC_DOWNLOAD, s.link ? "Download to device" : "Connect the device to download", {-1, 46}, kBlaze, s.link && !stale && P.error.empty() && fits && mapName[0])) startBuild(toSd);
  } else if (pl.empty() && !busy) { ImGui::Dummy({0, 4}); text(fText, 16, kMuted, "Search for a place, or move the map anywhere in the world and choose Use this view."); }
  heading("On the device");
  if (!s.link) text(fText, 15, kMuted, "Plug in the device with a USB cable to see its maps.");
  else if (s.maps.empty()) text(fText, 15, kMuted, "No maps yet.");
  for (auto& m : s.maps) {
    ImGui::PushID(m.path.c_str());
    ImVec2 p = ImGui::GetCursorScreenPos(); float w = ImGui::GetContentRegionAvail().x;
    bool hit = sign(IC_MAP_2, m.name, bytes(m.size) + (m.sd ? ", SD card" : ", internal") + (m.relief ? ", contours" : "") + (m.lines ? ", transit" : ""), 72);
    ImVec2 after = ImGui::GetCursorPos();
    const bool canAdd = !m.lines && !phase && !s.fw.empty() && flash::compare(s.fw, "1.2.0") >= 0;
    if (canAdd && iconBtn(IC_BUS, "Add public transport lines", p.x + w - 74, p.y + 11)) addLines(m);
    else if (iconBtn(IC_TRASH, "Delete", p.x + w - 40, p.y + 11)) { removeFile = m; removeAsk = true; } else if (hit) canvas::fit(m.box);
    ImGui::SetCursorPos(after); ImGui::Dummy({0, 0});  // ImGui aborts if the cursor moves and nothing follows
    ImGui::PopID();
  }
}
// ---- route ----
static route::Mode mode = route::Walk;
static char endText[2][120] = {"", ""}, routeName[32] = "";
static std::vector<world::Place> endPlaces; static int endFor = -1; static bool endBusy = false; static std::string endNote;
static bool routeMap = true, routeRelief = true;
static uint32_t routeSeen = 0;
static world::Plan routePlan; static bool routeMeasuring = false; static std::shared_ptr<std::atomic<bool>> routeStop;
static world::Area routeBox;

static std::string lengthText(double m) { return imperial ? (m < 160 ? fmt("%.0f ft", m * 3.281) : fmt("%.1f mi", m / 1609.34)) : m < 1000 ? fmt("%.0f m", m) : fmt("%.1f km", m / 1000); }
static std::string timeText(double s) { int m = std::max(1, (int)(s / 60 + .5)); return m < 60 ? fmt("%d min", m) : fmt("%d h %02d min", m / 60, m % 60); }
static canvas::Pin& pin(int i) { return i ? canvas::overlay.target : canvas::overlay.start; }
static void replanRoute() {
  auto &a = pin(0), &b = pin(1);
  canvas::overlay.trail.clear(); trailTitle.clear();
  if (a.on && b.on) planner::go(mode, {a.lat, a.lon}, {b.lat, b.lon}); else planner::clear();
}
static void findEnd(int i) {
  if (endBusy || !endText[i][0]) return;
  double a, b;
  if (sscanf(endText[i], "%lf%*[ ,]%lf", &a, &b) == 2 && fabs(a) < 85 && fabs(b) <= 180) { pin(i) = {true, a, b}; canvas::go(a, b, 14); return replanRoute(); }
  endBusy = true; endFor = i; endPlaces.clear(); endNote.clear();
  std::string q = endText[i];
  std::thread([=] { std::vector<world::Place> r; bool ok = world::search(q, r); std::lock_guard<std::mutex> g(mx); endPlaces = r; endBusy = false; endNote = !ok ? "The search service did not answer. Try again in a moment." : r.empty() ? "Nothing found. Try a shorter name." : ""; }).detach();
}
static const char* modeIcon(int m) { static const char* const i[] = {IC_WALK, IC_TREKKING, IC_BIKE, IC_CAR, IC_BUS}; return i[m]; }
static const char* turnIcon(route::Turn t) {
  switch (t) {
    case route::SlightLeft: return IC_ARROW_UP_LEFT; case route::Left: return IC_ARROW_LEFT; case route::SharpLeft: return IC_ARROW_SHARP_TURN_LEFT; case route::SlightRight: return IC_ARROW_UP_RIGHT;
    case route::Right: return IC_ARROW_RIGHT; case route::SharpRight: return IC_ARROW_SHARP_TURN_RIGHT; case route::Back: return IC_ARROW_BACK_UP; case route::Board: return IC_BUS; case route::Leave: return IC_MAP_PIN; case route::Arrive: return IC_FLAG; default: return IC_ARROW_UP;
  }
}
static void routeReady(const DevState& s, const route::Result& r) {  // a new route arrived: show it and see what its map would take
  world::Area a{90, 180, -90, -180};
  { std::lock_guard<std::mutex> g(mx);
    canvas::overlay.trail.clear();
    for (size_t i = 0; i < r.points.size(); i++) { auto& p = r.points[i]; canvas::overlay.trail.push_back({p.lat, p.lon, i == 0}); a.s = std::min(a.s, p.lat); a.n = std::max(a.n, p.lat); a.w = std::min(a.w, p.lon); a.e = std::max(a.e, p.lon); } }
  canvas::fit(a);
  const double q = .008, w = q / cos(a.s * geo::kPi / 180);
  routeBox = {a.s - q, a.w - w, a.n + q, a.e + w};
  routeMap = std::none_of(s.maps.begin(), s.maps.end(), [&](const DevFile& m) { return m.zoom >= 14 && m.box.s <= a.s && m.box.n >= a.n && m.box.w <= a.w && m.box.e >= a.e; });
  std::string to = endText[1][0] ? endText[1] : "Route";
  snprintf(routeName, sizeof routeName, "%s", world::cleanName(std::string(route::name(r.mode)) + " to " + to).c_str());
  if (r.mode == route::Drive || r.mode == route::Transit) routeRelief = false;
}
static void measureRoute(const route::Result& r) {
  if (routeStop) *routeStop = true;
  auto stop = routeStop = std::make_shared<std::atomic<bool>>(false);
  routeMeasuring = true;
  auto box = routeBox; int z = r.mode == route::Drive ? 14 : 15; bool rel = routeRelief; auto along = r.points;
  std::thread([=] { auto p = world::measure(box, z, rel, *stop, along); std::lock_guard<std::mutex> g(mx); if (!*stop) { routePlan = p; routeMeasuring = false; } }).detach();
}
static void routeTab(const DevState& s) {
  static const char* hint[] = {"Start: a place, address or coordinates", "Target: a place, address or coordinates"};
  if (canvas::overlay.picked) { canvas::overlay.picked = false; int i = canvas::overlay.picking - 1; canvas::overlay.picking = 0; if (i >= 0) { snprintf(endText[i], sizeof endText[i], "Point on the map"); replanRoute(); } }
  std::vector<world::Place> hits; std::string note; bool busy;
  { std::lock_guard<std::mutex> g(mx); hits = endPlaces; note = endNote; busy = endBusy; }
  for (int i = 0; i < 2; i++) {
    ImGui::PushID(i);
    float w = ImGui::GetContentRegionAvail().x;
    if (field("##end", hint[i], endText[i], sizeof endText[i], w - 92)) findEnd(i);
    ImGui::SameLine();
    if (button(nullptr, "Search", {84, 36}, kWood, !busy)) findEnd(i);
    float half = (w - 8) / 2; const bool picking = canvas::overlay.picking == i + 1;
    if (button(IC_MAP_PIN, picking ? "Click the map" : "Pick on map", {half, 32}, picking ? kBlaze : kWood)) canvas::overlay.picking = picking ? 0 : i + 1;
    ImGui::SameLine(0, 8);
    if (i == 0) { if (button(IC_CURRENT_LOCATION, "Device position", {half, 32}, kWood, s.fix)) { pin(0) = {true, s.lat, s.lon}; snprintf(endText[0], sizeof endText[0], "Device position"); replanRoute(); } }
    else if (button(IC_ARROWS_EXCHANGE, "Swap", {half, 32}, kWood, pin(0).on || pin(1).on)) { std::swap(pin(0), pin(1)); std::swap(endText[0], endText[1]); replanRoute(); }
    if (endFor == i && busy) text(fText, 15, kMuted, "Searching...");
    if (endFor == i && !note.empty()) text(fText, 15, kMuted, note);
    if (endFor == i && !hits.empty()) {
      ImGui::BeginChild("hits", {0, std::min(240.f, hits.size() * 60.f)});
      for (size_t k = 0; k < hits.size(); k++) {
        ImGui::PushID((int)k);
        if (sign(IC_MAP_PIN, hits[k].name, hits[k].detail)) {
          pin(i) = {true, hits[k].lat, hits[k].lon}; snprintf(endText[i], sizeof endText[i], "%s", hits[k].name.c_str());
          canvas::go(hits[k].lat, hits[k].lon, 14);
          { std::lock_guard<std::mutex> g(mx); endPlaces.clear(); }
          replanRoute();
        }
        ImGui::PopID();
      }
      ImGui::EndChild();
    }
    ImGui::PopID();
    ImGui::Dummy({0, 2});
  }
  float w = ImGui::GetContentRegionAvail().x, each = (w - 4 * 6) / 5;
  for (int m = 0; m < route::Modes; m++) {
    if (m) ImGui::SameLine(0, 6);
    ImGui::PushID(m);
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool hit = ImGui::InvisibleButton("mode", {each, 56}), hov = ImGui::IsItemHovered(), on = mode == m;
    auto* d = ImGui::GetWindowDrawList();
    d->AddRectFilled(p, {p.x + each, p.y + 56}, on ? kMoss : hov ? IM_COL32(96, 63, 38, 255) : kWood, 9);
    d->AddRect(p, {p.x + each, p.y + 56}, on ? kBlaze : kEdge, 9, 1.5f);
    ImVec2 q = fText->CalcTextSizeA(14, 1e4f, 0, route::name((route::Mode)m));
    d->AddText(fIcon, 24, {p.x + each / 2 - 12, p.y + 7}, on ? kCream : kBlaze, modeIcon(m)); d->AddText(fText, 14, {p.x + (each - q.x) / 2, p.y + 34}, kCream, route::name((route::Mode)m));
    if (hit && !on) { mode = (route::Mode)m; replanRoute(); }
    ImGui::PopID();
  }
  auto st = planner::state();
  if (st.busy) { text(fBold, 18, kBlaze, fmt("Finding the way, %d%%", st.percent)); if (mode == route::Transit && !st.percent) text(fText, 15, kMuted, "Fetching the lines in this area. The service is shared and can take a minute."); if (button(IC_X, "Stop", {-1, 34})) planner::clear(); return; }
  if (!st.error.empty()) { text(fText, 16, IM_COL32(255, 150, 120, 255), st.error); if (button(IC_REFRESH, "Try again", {-1, 36})) replanRoute(); return; }
  if (!st.route) { if (!pin(0).on || !pin(1).on) text(fText, 15, kMuted, "Choose a start and a target. The route can go to your device with a map of everything along it."); return; }
  const route::Result& r = *st.route;
  static bool measuredRelief = false; static uint32_t measured = 0;
  if (routeSeen != st.version) { routeSeen = st.version; routeReady(s, r); }
  if (routeMap && (measured != st.version || measuredRelief != routeRelief)) { measured = st.version; measuredRelief = routeRelief; measureRoute(r); }
  heading((timeText(r.seconds) + ", " + lengthText(r.meters)).c_str());
  if (!r.found) text(fText, 15, IM_COL32(255, 150, 120, 255), std::string("No ") + (mode == route::Drive ? "drivable road" : "way") + " between these points on the map. The line only shows the direction.");
  else {
    if (r.up > 0) text(fText, 15, kMuted, imperial ? fmt("%.0f ft up, %.0f ft down", r.up * 3.281, r.down * 3.281) : fmt("%.0f m up, %.0f m down", r.up, r.down));
    if (r.offPath > 150) text(fText, 15, IM_COL32(255, 150, 120, 255), lengthText(r.offPath) + " of it is away from any mapped way.");
    bool rides = std::any_of(r.steps.begin(), r.steps.end(), [](const route::Step& q) { return q.turn == route::Board; });
    text(fText, 14, kMuted, mode == route::Transit ? (rides ? "Usual waiting times, not a timetable. Check departures before you go." : "No line here is faster than walking.") : mode == route::Drive ? "Without traffic. Turn bans are not in the map: follow the signs." : "From map data. Check signs, closures and conditions.");
  }
  field("##rname", "Route name", routeName, sizeof routeName, -1);
  ImGui::Checkbox("Include the map along the way", &routeMap);
  if (routeMap) ImGui::Checkbox("Contour lines and hill shading##r", &routeRelief);
  world::Plan P; bool pb; { std::lock_guard<std::mutex> g(mx); P = routePlan; pb = routeMeasuring; }
  if (!s.sd) toSd = false;
  bool lines = routeMap && st.lines && !st.lines->lines.empty(), oldFw = s.link && (s.fw.empty() || flash::compare(s.fw, "1.2.0") < 0);
  const uint64_t need = routeMap ? P.bytes + 65536 : 65536;
  const bool ready = !routeMap || (!pb && P.error.empty()), fits = need < (toSd ? s.sdFree : s.intFree);
  if (routeMap) text(fText, 15, P.error.empty() || pb ? kMuted : IM_COL32(255, 150, 120, 255), pb ? "Measuring the map..." : !P.error.empty() ? P.error : "Map size " + bytes(P.bytes) + (toSd ? ", to the SD card" : ", to internal storage") + (s.link && !fits ? ": does not fit there" : ""));
  if (oldFw) text(fText, 15, IM_COL32(255, 150, 120, 255), "Your device needs the new software first. See the Device tab.");
  auto taken = [&](const std::string& n) { for (auto* l : {&s.maps, &s.trails}) for (auto& f : *l) if (f.name == n) return true; return false; };
  static bool hook = getenv("QUESTER_SENDROUTE") != nullptr;  // test hook, once
  const bool can = s.link && ready && fits && !oldFw && routeName[0], push = hook && can && !phase;
  if (push) hook = false;
  if (push || (!phase && button(IC_DEVICE_MOBILE, s.link ? "Send to device" : "Connect the device to send", {-1, 46}, kBlaze, s.link && ready && fits && !oldFw && routeName[0]))) {
    std::string n = world::cleanName(routeName), base = n;
    for (int k = 2; taken(n) && k < 99; k++) n = base.substr(0, 24) + " " + std::to_string(k);
    Job j{routeBox, mode == route::Drive ? 14 : 15, routeRelief, routeMap, toSd, n, r.points};
    j.route = st.route; j.title = n; if (lines) j.lines = st.lines;
    start(j);
  }
  heading("Directions");
  auto* d = ImGui::GetWindowDrawList();
  for (size_t i = 0; i < r.steps.size(); i++) {
    auto& q = r.steps[i];
    ImVec2 p = ImGui::GetCursorScreenPos();
    d->AddText(fIcon, 20, {p.x, p.y + 1}, kBlaze, turnIcon(q.turn));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 30);
    ImGui::BeginGroup(); text(fText, 16, kCream, q.text); if (i + 1 < r.steps.size() && r.steps[i + 1].at - q.at > 5) text(fText, 14, kMuted, lengthText(r.steps[i + 1].at - q.at)); ImGui::EndGroup();
  }
}
static void SDLCALL onOpen(void*, const char* const* f, int) { if (f) for (; *f; f++) { sendPath(*f); break; } }
static std::string saving;
static void SDLCALL onSave(void*, const char* const* f, int) { if (f && *f) { std::string to = *f; device::fetch(saving, to, [to](std::string e) { say(e.empty() ? "Saved " + to.substr(to.rfind('/') + 1) : e); }); } }
static void trailsTab(const DevState& s) {
  static const SDL_DialogFileFilter gpx[] = {{"GPX trail", "gpx"}, {"PMTiles map", "pmtiles"}};
  if (button(IC_ROUTE, "Send a GPX route to the device", {-1, 40}, kWood, s.link && !phase)) SDL_ShowOpenFileDialog(onOpen, nullptr, win, gpx, 2, nullptr, false);
  text(fText, 15, kMuted, "You can also drop files onto this window.");
  std::string t, i; { std::lock_guard<std::mutex> g(mx); t = trailTitle; i = trailInfo; }
  if (!t.empty()) { heading(t.c_str()); text(fText, 16, kBlaze, i); if (button(IC_X, "Hide from map", {-1, 34})) { std::lock_guard<std::mutex> g(mx); trailTitle.clear(); canvas::overlay.trail.clear(); } }
  heading("On the device");
  if (!s.link) text(fText, 15, kMuted, "Connect the device to see recorded hikes.");
  else if (s.trails.empty()) text(fText, 15, kMuted, "Hikes you record will show up here.");
  for (auto& m : s.trails) {
    ImGui::PushID(m.path.c_str());
    ImVec2 p = ImGui::GetCursorScreenPos(); float w = ImGui::GetContentRegionAvail().x;
    bool hit = sign(m.route ? IC_ROUTE : IC_TREKKING, m.name, bytes(m.size) + (m.sd ? ", SD card" : ", internal"), 72);
    ImVec2 after = ImGui::GetCursorPos();
    if (iconBtn(IC_DOWNLOAD, "Save to this laptop", p.x + w - 74, p.y + 11)) { saving = m.path; const char* home = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS); SDL_ShowSaveFileDialog(onSave, nullptr, win, gpx, 1, ((home ? home : "") + m.name + ".gpx").c_str()); }
    else if (iconBtn(IC_TRASH, "Delete", p.x + w - 40, p.y + 11)) { removeFile = m; removeAsk = true; }
    else if (hit) { std::string f = support + "/preview.gpx", n = m.name; device::fetch(m.path, f, [=](std::string e) { if (!e.empty()) say(e); else if (!showTrail(f, n)) say("That trail has no points"); }); }
    ImGui::SetCursorPos(after); ImGui::Dummy({0, 0});  // ImGui aborts if the cursor moves and nothing follows
    ImGui::PopID();
  }
}
static void saveConfig() { if (FILE* f = fopen((support + "/config").c_str(), "wb")) { fprintf(f, "%s\n%s\n%d %d %d %d %d %d\n", wifiHost, wifiCode, night, imperial, look, hideMask, showContours, showRelief); fclose(f); chmod((support + "/config").c_str(), 0600); } }
static void loadConfig() { if (FILE* f = fopen((support + "/config").c_str(), "rb")) { auto ln = [&](char* b, int n) { if (!fgets(b, n, f)) *b = 0; b[strcspn(b, "\n")] = 0; }; ln(wifiHost, sizeof wifiHost); ln(wifiCode, sizeof wifiCode); int v[6] = {0, 0, 0, 0, 1, 1}; if (fscanf(f, "%d %d %d %d %d %d", v, v + 1, v + 2, v + 3, v + 4, v + 5) >= 2) { night = v[0]; imperial = v[1]; look = std::clamp(v[2], 0, kThemeCount - 1); hideMask = v[3] & 0xFFFF; showContours = v[4]; showRelief = v[5]; } fclose(f); } }
static void applyLook() { RenderOptions o; o.night = night; o.imperial = imperial; o.style = look >= 2 ? (uint8_t)(look - 1) : 0; o.hide = (uint16_t)hideMask; o.contours = showContours; o.relief = showRelief; canvas::setOptions(o); }
// A small picture of a device theme.
static void themeCard(int id, float w) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::Dummy({w, 124});
  auto* d = ImGui::GetWindowDrawList();
  d->AddRectFilled(p, {p.x + w, p.y + 124}, kWood, 10);
  ImVec2 c(p.x + w / 2, p.y + 62);
  struct Mini { uint32_t land, line, road, trail, panel, edge, bat; };
  static const Mini mini[] = {{0xD6E0B4, 0xC09468, 0xFFFFFF, 0xC8321F, 0x4A2F1C, 0x8B6540, 0x7FB069}, {0xD6E0B4, 0xC09468, 0xFFFFFF, 0xC8321F, 0x1C2A38, 0xB08D4F, 0xE5BC68},
                              {0x0B0E16, 0x2C4059, 0xFFE100, 0xFF2D6F, 0x121724, 0x00B8E6, 0xFFE100}, {0x3A2352, 0x9A5CA6, 0xFF6FB5, 0xFFD84D, 0x4A2468, 0xFF6FB5, 0xFFC23D},
                              {0xEFE4C4, 0xB9A27A, 0x24170C, 0xB0281A, 0xE6D8B0, 0x3A2716, 0x9C2314},
                              {0x12408A, 0x4E82C4, 0xE6F1FF, 0xFFD866, 0x164A9C, 0xCFE3FB, 0xFFD866}, {0x04100A, 0x1C7A42, 0x5CFF8A, 0xFFC04A, 0x0A2415, 0x2FBF68, 0x5CFF8A},
                              {0xF2F6FA, 0x9DB8CE, 0x4F8FC9, 0xD8432F, 0xDCE8F1, 0x6F94B5, 0x7FB4D6}, {0x7A3B24, 0xC07A4C, 0xFFD9A0, 0x7CF0E0, 0x5A2616, 0xC9713E, 0xFFB25A},
                              {0x4A514E, 0x99A19D, 0xE6DEC4, 0xF0C75E, 0x1B1F21, 0x8C918F, 0xDCD0A8}};
  static_assert(IM_ARRAYSIZE(mini) == kThemeCount, "a picture for every theme");
  auto col = [](uint32_t v) { return IM_COL32(v >> 16, v >> 8 & 255, v & 255, 255); };
  const Mini& m = mini[id];
  ImU32 panel = col(m.panel), edge = col(m.edge), bat = col(m.bat);
  d->AddCircleFilled(c, 52, IM_COL32(20, 24, 22, 255)); d->AddCircleFilled(c, 49, col(m.land));
  for (int i = 0; i < 3; i++) d->AddBezierQuadratic({c.x - 40, c.y - 14 + i * 16}, {c.x, c.y - 34 + i * 20}, {c.x + 40, c.y - 6 + i * 13}, col(m.line), 1.5f);
  d->AddBezierQuadratic({c.x - 34, c.y - 20}, {c.x + 4, c.y + 6}, {c.x + 38, c.y + 18}, col(m.road), 3.5f);
  d->AddLine({c.x - 28, c.y + 26}, {c.x + 26, c.y - 22}, col(m.trail), 2.5f);
  if (id == 1) {
    d->AddCircle(c, 44, IM_COL32(10, 17, 25, 235), 0, 11); d->AddCircle(c, 38, edge, 0, 1.5f);
    for (int i = 0; i < 24; i++) { float a = i * 15 * .01745f; if (i % 6) d->AddLine({c.x + 41 * sinf(a), c.y - 41 * cosf(a)}, {c.x + 47 * sinf(a), c.y - 47 * cosf(a)}, edge, 1); }
    const char* n[] = {"N", "E", "S", "W"}; for (int i = 0; i < 4; i++) { ImVec2 q = fBold->CalcTextSizeA(13, 99, 0, n[i]); d->AddText(fBold, 13, {c.x + (i == 1 ? 44 : i == 3 ? -44 : 0) - q.x / 2, c.y + (i == 0 ? -44 : i == 2 ? 44 : 0) - q.y / 2}, i ? kCream : kRed, n[i]); }
  } else {
    d->AddRectFilled({c.x - 24, c.y - 45}, {c.x + 24, c.y - 34}, IM_COL32(12, 19, 14, 235), 6); for (int i = 0; i < 4; i++) d->AddTriangleFilled({c.x + 2 + i * 5.f, c.y - 43}, {c.x - .5f + i * 5.f, c.y - 36}, {c.x + 4.5f + i * 5.f, c.y - 36}, bat);
    d->AddRectFilled({c.x - 20, c.y + 30}, {c.x + 20, c.y + 41}, panel, 6); d->AddRect({c.x - 20, c.y + 30}, {c.x + 20, c.y + 41}, edge, 6);
  }
}
static void lookTab(const DevState& s) {
  static bool was = false;
  if (s.link && !was) { look = std::clamp(s.theme, 0, kThemeCount - 1); hideMask = s.hide; showContours = s.contours; showRelief = s.relief; applyLook(); }  // start from what the device shows
  was = s.link;
  text(fText, 15, kMuted, s.link ? "Changes show here and on your device straight away." : "Changes show here now, and on your device once it is connected.");
  heading("Theme");
  float cw = (ImGui::GetContentRegionAvail().x - 8) / 2;
  ImGui::SetNextItemWidth(-1);
  if (ImGui::BeginCombo("##theme", kThemeNames[look], ImGuiComboFlags_HeightLarge)) {
    for (int i = 0; i < kThemeCount; i++) {
      if (!ImGui::Selectable(kThemeNames[i], look == i) || look == i) continue;
    look = i; applyLook(); saveConfig();
    if (s.link) device::setTheme(i, [i](std::string e) { say(e.empty() ? std::string(kThemeNames[i]) + " is on your device" : e); });
    }
    ImGui::EndCombo();
  }
  themeCard(look, ImGui::GetContentRegionAvail().x);
  heading("Show on the map");
  bool ch = false;
  auto row = [&](const char* name, int bit) { bool on = !(hideMask & bit); if (ImGui::Checkbox(name, &on)) { hideMask = on ? hideMask & ~bit : hideMask | bit; ch = true; } };
  if (button(nullptr, "Everything", {cw, 34})) { hideMask = 0; showContours = showRelief = true; ch = true; }
  ImGui::SameLine(0, 8);
  if (button(nullptr, "Only the basics", {cw, 34})) { hideMask = 0xFFFF & ~(kShowPaths | kShowNature | kShowPlaces | kShowStreetNames | kShowSideStreets | kShowPeaks); ch = true; }
  row("Buildings", kShowBuildings); row("Side streets", kShowSideStreets); row("Trails and paths", kShowPaths); row("Railways and lifts", kShowRail);
  row("Street and trail names", kShowStreetNames); row("Towns and neighbourhoods", kShowPlaces); row("Water names", kShowWaterNames); row("Borders", kShowBorders);
  row("Woods, parks and fields", kShowNature); ch |= ImGui::Checkbox("Contour lines", &showContours); ch |= ImGui::Checkbox("Hill shading", &showRelief);
  row("Peaks", kShowPeaks); row("Viewpoints and waterfalls", kShowViews); row("Huts and campsites", kShowCamps); row("Springs and drinking water", kShowWaterPoints);
  row("Parking and trailheads", kShowParking); row("Stations", kShowStations); row("Toilets and picnic spots", kShowToilets);
  if (ch) { applyLook(); saveConfig(); if (s.link) device::setLayers(hideMask, showContours, showRelief, [](std::string e) { if (!e.empty()) say(e); }); }
}
static void takePairing() { std::string h, c; if (device::paired(h, c)) { snprintf(wifiHost, sizeof wifiHost, "%s", h.c_str()); snprintf(wifiCode, sizeof wifiCode, "%s", c.c_str()); saveConfig(); } }
static void startUpdate(bool cable) {
  if (phase || !firmware || !firmware->error.empty()) return;
  prog.done = 0; prog.total = 0; prog.cancel = false; phase = cable ? 4 : 3;
  std::string v = firmware->version;
  device::update(firmware, cable, support + "/update.bin", &prog, [v](std::string e) { phase = 0; say(e.empty() ? "Your device now runs Quester " + v : e); });
}
static void chooseFirmware() {
  static const SDL_DialogFileFilter kinds[] = {{"Quester firmware", "bin"}};
  SDL_ShowOpenFileDialog([](void*, const char* const* f, int) {
    if (!f || !*f) return;
    auto n = std::make_shared<flash::Firmware>(flash::load(*f));
    if (!n->error.empty()) return say(n->error);
    std::lock_guard<std::mutex> g(mx);
    firmware = n; firmwarePath = *f;
  }, nullptr, win, kinds, 1, nullptr, false);
}
static void softwarePart(const DevState& s) {
  heading("Device software");
  std::shared_ptr<flash::Firmware> f; { std::lock_guard<std::mutex> g(mx); f = firmware; }
  if (!f || !f->error.empty()) { text(fText, 15, kMuted, "This copy of the app has no device software in it. Choose a firmware file."); }
  else {
    int c = s.fw.empty() ? -1 : flash::compare(s.fw, f->version);
    std::string from = firmwarePath.empty() ? "this app" : "the chosen file";
    if (!s.link) text(fText, 15, kMuted, s.board ? "A board is plugged in but does not answer as Quester. You can install Quester on it." : "Connect the device to update it. A USB cable also installs Quester on a new or stuck board.");
    else text(fText, 15, kMuted, (s.fw.empty() ? std::string("The device runs an early version. ") : "The device runs " + s.fw + ". ") + (c == 0 ? "It is up to date." : c < 0 ? "Version " + f->version + " is in " + from + "." : "Version " + f->version + " in " + from + " is older."));
    if (s.link && s.ota) {
      std::string l = (c < 0 ? "Update to " : c == 0 ? "Reinstall " : "Go back to ") + f->version + (s.link == DevState::Usb ? " over USB" : " over Wi-Fi");
      if (button(IC_DOWNLOAD, l.c_str(), {-1, 40}, c < 0 ? kBlaze : kWood, !phase)) startUpdate(false);
    } else if (s.link) text(fText, 15, kMuted, "It needs one install by cable. After that it also updates over Wi-Fi.");
    if (s.link == DevState::Usb || s.board) if (button(IC_CPU, "Install by cable", {-1, 36}, s.ota ? kWood : kBlaze, !phase)) installAsk = true;
  }
  if (button(nullptr, "Choose a firmware file", {-1, 34}, kWood, !phase)) chooseFirmware();
}
static void deviceTab(const DevState& s) {
  auto bar = [](const char* icon, const char* n, uint64_t fr, uint64_t t) {
    ImVec2 p = ImGui::GetCursorScreenPos(); float w = ImGui::GetContentRegionAvail().x;
    ImGui::PushID(n); sign(icon, n, bytes(fr) + " free of " + bytes(t)); ImGui::PopID();
    auto* d = ImGui::GetWindowDrawList(); float x0 = p.x + 190, x1 = p.x + w - 14;
    d->AddRectFilled({x0, p.y + 23}, {x1, p.y + 31}, kInk, 4); d->AddRectFilled({x0, p.y + 23}, {x0 + (x1 - x0) * (t ? 1 - (float)fr / t : 0), p.y + 31}, kMoss, 4);
  };
  if (s.link) {
    heading("Storage");
    bar(IC_CPU, "Internal", s.intFree, s.intTotal);
    if (s.sd) bar(IC_DEVICE_SD_CARD, "SD card", s.sdFree, s.sdTotal); else text(fText, 15, kMuted, "No SD card in the device.");
    heading("GPS");
    text(fText, 16, kMuted, s.fix ? fmt("Locked with %d satellites", s.sats) : "Looking for satellites. It needs open sky.");
    if (s.fix && button(IC_CURRENT_LOCATION, "Show on map", {-1, 36})) canvas::go(s.lat, s.lon, 13);
  }
  softwarePart(s);
  heading("Device Wi-Fi");
  if (s.link == DevState::Usb) {
    text(fText, 15, kMuted, s.wifi == 2 ? "On " + s.ssid + ", address " + s.ip : s.wifi == 1 ? "Connecting to " + s.ssid : "With Wi-Fi the device can download maps by itself.");
    if (button(IC_REFRESH, s.scanning ? "Looking for networks..." : "Find networks", {-1, 34}, kWood, !s.scanning)) device::scanWifi();
    if (!s.nets.empty()) { ImGui::SetNextItemWidth(-1); if (ImGui::BeginCombo("##nets", ssid[0] ? ssid : "Choose a network")) { for (auto& n : s.nets) if (ImGui::Selectable(n.ssid.c_str())) snprintf(ssid, sizeof ssid, "%s", n.ssid.c_str()); ImGui::EndCombo(); } }
    else field("##ssid", "Network name", ssid, sizeof ssid, -1);
    field("##pass", "Password", pass, sizeof pass, -1, ImGuiInputTextFlags_Password);
    if (button(IC_WIFI, "Connect the device", {-1, 38}, kMoss, ssid[0])) { device::joinWifi(ssid, pass, [](std::string e) { say(e.empty() ? "The device is connecting" : e); }); memset(pass, 0, sizeof pass); }
  } else text(fText, 15, kMuted, "Plug in the USB cable to choose a network for the device.");
  heading("Use without a cable");
  text(fText, 15, kMuted, s.link == DevState::Usb && s.wifi == 2 ? "Ready. Unplug the cable and Quester carries on over Wi-Fi." : s.link == DevState::Usb ? "Connect the device to your Wi-Fi above and this fills itself in." : s.link == DevState::Wifi ? "Connected over Wi-Fi." : "Plug in the cable once to fill this in, or copy it from Wi-Fi, Laptop link on the device.");
  if (!s.wifiError.empty()) text(fText, 15, IM_COL32(255, 150, 120, 255), s.wifiError);
  if (s.blocked && button(IC_SETTINGS, "Open Local Network settings", {-1, 36})) SDL_OpenURL("x-apple.systempreferences:com.apple.preference.security?Privacy_LocalNetwork");
  field("##host", "Address", wifiHost, sizeof wifiHost, ImGui::GetContentRegionAvail().x * .58f); ImGui::SameLine(); field("##code", "Access code", wifiCode, sizeof wifiCode, -1);
  static std::atomic<bool> trying{false};
  if (button(IC_ANTENNA, trying ? "Connecting..." : "Connect over Wi-Fi", {-1, 38}, kWood, !trying && wifiHost[0] && wifiCode[0])) {
    saveConfig(); trying = true;
    bool usb = s.link == DevState::Usb;
    device::useWifi(wifiHost, wifiCode, [usb](std::string e) { trying = false; say(!e.empty() ? e : usb ? "Wi-Fi works. Quester uses the cable while it is plugged in." : "Connected over Wi-Fi"); });
  }
  heading("Map preview");
  bool c = ImGui::Checkbox("Night colours", &night); c |= ImGui::Checkbox("Miles and feet", &imperial);
  if (c) { applyLook(); saveConfig(); }
}

static void style() {
  ImGuiStyle& s = ImGui::GetStyle();
  s.WindowPadding = {18, 14}; s.FramePadding = {11, 8}; s.ItemSpacing = {8, 8}; s.FrameRounding = 9; s.PopupRounding = 9; s.WindowBorderSize = 0; s.ScrollbarSize = 9; s.ScrollbarRounding = 5; s.FrameBorderSize = 1.5f;
  auto c = [&](ImGuiCol i, ImU32 v) { s.Colors[i] = ImGui::ColorConvertU32ToFloat4(v); };
  c(ImGuiCol_Text, kCream); c(ImGuiCol_TextDisabled, kMuted); c(ImGuiCol_WindowBg, kPine); c(ImGuiCol_ChildBg, 0); c(ImGuiCol_PopupBg, kInk); c(ImGuiCol_FrameBg, kInk); c(ImGuiCol_FrameBgHovered, IM_COL32(32, 46, 36, 255)); c(ImGuiCol_FrameBgActive, IM_COL32(40, 56, 44, 255));
  c(ImGuiCol_Border, kEdge); c(ImGuiCol_CheckMark, kBlaze); c(ImGuiCol_ScrollbarBg, 0); c(ImGuiCol_ScrollbarGrab, kEdge); c(ImGuiCol_Button, kWood); c(ImGuiCol_ButtonHovered, IM_COL32(96, 63, 38, 255)); c(ImGuiCol_ButtonActive, kEdge); c(ImGuiCol_Header, kWood); c(ImGuiCol_HeaderHovered, IM_COL32(96, 63, 38, 255)); c(ImGuiCol_HeaderActive, kEdge); c(ImGuiCol_NavCursor, kBlaze); c(ImGuiCol_TextSelectedBg, kMoss); c(ImGuiCol_ModalWindowDimBg, IM_COL32(8, 14, 10, 150));
}

int main(int, char**) {
  SDL_SetAppMetadata("Quester", QUESTER_VERSION, "quester");
  if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
  const char* shot = getenv("QUESTER_SHOT");  // test hook: save one frame and quit
  SDL_Renderer* ren;
  if (!SDL_CreateWindowAndRenderer("Quester", 1240, 820, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (shot ? SDL_WINDOW_HIDDEN : 0), &win, &ren)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
  SDL_SetWindowMinimumSize(win, 860, 600);
  SDL_SetRenderVSync(ren, 1);
  if (char* p = SDL_GetPrefPath("", "Quester")) { support = p; SDL_free(p); if (!support.empty() && (support.back() == '/' || support.back() == '\\')) support.pop_back(); }
  std::string assets = SDL_GetBasePath() ? SDL_GetBasePath() : "";
  if (access((assets + "text.ttf").c_str(), R_OK)) assets += "assets/";
  world::init(support + "/cache");
  { const char* q = getenv("QUESTER_FW"); firmware = std::make_shared<flash::Firmware>(flash::load(q ? q : assets + "quester-firmware.bin")); }
  ImGui::CreateContext();
  ImGui::GetIO().ConfigErrorRecoveryEnableAssert = false;  // log layout mistakes, never quit over one
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr; io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  fText = io.Fonts->AddFontFromFileTTF((assets + "text.ttf").c_str(), 16);
  fBold = io.Fonts->AddFontFromFileTTF((assets + "bold.ttf").c_str(), 19);
  fIcon = io.Fonts->AddFontFromFileTTF((assets + "icons.ttf").c_str(), 20);
  if (!fText || !fBold || !fIcon) { fprintf(stderr, "fonts missing in %s\n", assets.c_str()); return 1; }
  ImGui_ImplSDL3_InitForSDLRenderer(win, ren);
  ImGui_ImplSDLRenderer3_Init(ren);
  loadConfig(); style(); applyLook();
  canvas::go(46.58, 7.95, 10.5f);
  canvas::start(ren);
  if (!shot || getenv("QUESTER_DEVICE")) { if (wifiHost[0]) device::useWifi(wifiHost, wifiCode); device::start(); }
  if (shot) { if (const char* t = getenv("QUESTER_TAB")) tab = atoi(t); if (const char* v = getenv("QUESTER_VIEW")) { double a, b; float z; if (sscanf(v, "%lf,%lf,%f", &a, &b, &z) == 3) canvas::go(a, b, z); } }
  bool run = true, centred = false;
  int frames = 0;
  while (run) {
    SDL_Event e;
    bool idle = !phase && !planner::state().busy && !endBusy && !routeMeasuring && !canvas::loading() && !searching && !planning && !planStale;
    if (idle && !shot) { if (SDL_WaitEventTimeout(&e, 100)) SDL_PushEvent(&e); }
    while (SDL_PollEvent(&e)) { ImGui_ImplSDL3_ProcessEvent(&e); if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) run = false; if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) sendPath(e.drop.data); }
    ImGui_ImplSDLRenderer3_NewFrame(); ImGui_ImplSDL3_NewFrame(); ImGui::NewFrame();
    DevState s = device::state();
    static bool told = false;
    if (s.link && !told && firmware && firmware->error.empty()) { told = true; if (s.fw.empty() || flash::compare(s.fw, firmware->version) < 0) say("New device software is ready in the Device tab"); }
    if (s.fix && !centred) { centred = true; if (!haveArea) canvas::go(s.lat, s.lon, 12); }
    canvas::overlay.haveDevice = s.fix; canvas::overlay.devLat = s.lat; canvas::overlay.devLon = s.lon;
    canvas::overlay.installed.clear(); for (auto& m : s.maps) canvas::overlay.installed.push_back(m.box);
    canvas::overlay.showArea = haveArea && tab == 0;
    const float side = 372; ImVec2 W = io.DisplaySize;
    auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::SetNextWindowPos({side, 0}); ImGui::SetNextWindowSize({W.x - side, W.y});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::Begin("##map", nullptr, flags);
    { std::lock_guard<std::mutex> g(mx); canvas::draw({side, 0}, {W.x - side, W.y}, SDL_GetWindowPixelDensity(win), fText, fIcon, !removeAsk && !installAsk); }
    ImGui::End(); ImGui::PopStyleVar();
    if (canvas::overlay.areaChanged) { canvas::overlay.areaChanged = false; planStale = true; planAt = ImGui::GetTime(); planCancel = true; }
    replan();

    ImGui::SetNextWindowPos({0, 0}); ImGui::SetNextWindowSize({side, W.y});
    ImGui::Begin("##side", nullptr, flags | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PushFont(fText, 16);
    header(side);
    ImGui::SetCursorPosY(110);
    deviceBar(s);
    static const char *names[] = {"Maps", "Route", "Trails", "Look", "Device"}, *icons[] = {IC_MAP_2, IC_NAVIGATION, IC_ROUTE, IC_STACK_2, IC_SETTINGS};
    static const int order[] = {0, 4, 2, 1, 3};  // button to tab
    for (int i = 0; i < 5; i++) { const int per = i < 3 ? 3 : 2; if (i % 3) ImGui::SameLine(0, 6); if (button(icons[i], names[i], {(side - 36 - (per - 1) * 6) / per, 36}, tab == order[i] ? kMoss : kWood)) { tab = order[i]; canvas::overlay.picking = 0; } }
    float foot = phase ? 84 : 0;
    ImGui::PushID(tab);
    ImGui::BeginChild("body", {0, ImGui::GetContentRegionAvail().y - foot}, ImGuiChildFlags_NavFlattened);
    takePairing();
    if (tab == 0) mapsTab(s); else if (tab == 1) lookTab(s); else if (tab == 2) trailsTab(s); else if (tab == 4) routeTab(s); else deviceTab(s);
    ImGui::EndChild();
    ImGui::PopID();
    if (phase) {
      uint64_t t = prog.total, dn = prog.done;
      static int was = 0; static uint64_t from = 0, base = 0;
      if (was != phase || dn < base) { was = phase; from = SDL_GetTicks(); base = dn; }
      double sec = (SDL_GetTicks() - from) / 1000.0, rest = dn > base && t > dn ? sec * (double)(t - dn) / (double)(dn - base) : 0;
      std::string left = sec < 3 || rest < 1 ? "" : rest < 90 ? fmt(", %.0f s left", rest) : fmt(", %.0f min left", rest / 60);
      text(fText, 15, kCream, (phase == 1 ? (t ? "Downloading " : "Preparing the map") : phase == 2 ? "Sending to device " : t && dn >= t ? "Restarting the device" : phase == 3 ? "Updating " : "Installing, keep the cable in ") + (phase >= 3 && t ? (dn >= t ? "" : fmt("%d%%", (int)(dn * 100 / t))) : t ? bytes(dn) + " of " + bytes(t) : "") + left);
      ImVec2 p = ImGui::GetCursorScreenPos(); float w = ImGui::GetContentRegionAvail().x - 88;
      auto* d = ImGui::GetWindowDrawList(); d->AddRectFilled({p.x, p.y + 11}, {p.x + w, p.y + 23}, kInk, 6); if (t) d->AddRectFilled({p.x, p.y + 11}, {p.x + w * std::min(1.f, (float)dn / t), p.y + 23}, kBlaze, 6);
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + w + 10);
      if (button(nullptr, "Cancel", {78, 34}, kWood, phase != 4 && !(phase == 3 && t && dn >= t))) prog.cancel = true;
    }
    ImGui::PopFont();
    ImGui::End();

    if (removeAsk && !ImGui::IsPopupOpen("Delete?")) ImGui::OpenPopup("Delete?");
    ImGui::SetNextWindowPos({W.x / 2, W.y / 2}, 0, {.5f, .5f}); ImGui::SetNextWindowSize({380, 0});
    if (ImGui::BeginPopupModal("Delete?", nullptr, ImGuiWindowFlags_NoDecoration)) {
      text(fBold, 20, kCream, "Delete from the device?"); text(fText, 16, kMuted, removeFile.name + " will be removed. This cannot be undone.");
      if (button(IC_TRASH, "Delete", {166, 40}, kRed)) { std::string n = removeFile.name; device::remove(removeFile.path, [n](std::string e) { say(e.empty() ? n + " deleted" : e); }); removeAsk = false; ImGui::CloseCurrentPopup(); }
      ImGui::SameLine();
      if (button(nullptr, "Keep it", {-1, 40}, kMoss) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { removeAsk = false; ImGui::CloseCurrentPopup(); }
      ImGui::EndPopup();
    }
    if (installAsk && !ImGui::IsPopupOpen("Install?")) ImGui::OpenPopup("Install?");
    ImGui::SetNextWindowPos({W.x / 2, W.y / 2}, 0, {.5f, .5f}); ImGui::SetNextWindowSize({440, 0});
    if (ImGui::BeginPopupModal("Install?", nullptr, ImGuiWindowFlags_NoDecoration)) {
      text(fBold, 20, kCream, "Install Quester by cable?");
      text(fText, 16, kMuted, !s.link ? "This replaces the software on the board that is plugged in. Whatever it runs now is lost unless you have a copy." : s.ota ? "Maps, trails and settings stay. It takes about half a minute; keep the cable in." : "This version changes how storage is divided: maps, trails and voice notes in internal storage are erased. The SD card and settings stay. Save trails you want to keep first.");
      if (button(IC_CPU, "Install", {196, 40}, s.ota ? kMoss : kRed)) { installAsk = false; ImGui::CloseCurrentPopup(); startUpdate(true); }
      ImGui::SameLine();
      if (button(nullptr, "Not now", {-1, 40}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { installAsk = false; ImGui::CloseCurrentPopup(); }
      ImGui::EndPopup();
    }
    { std::lock_guard<std::mutex> g(mx);
      if ((double)SDL_GetTicks() / 1000 - toastAt < 5) { auto* d = ImGui::GetForegroundDrawList(); ImVec2 q = fText->CalcTextSizeA(17, 1e4f, 0, toast.c_str()); float x = side + (W.x - side - q.x) / 2, y = W.y - 74; d->AddRectFilled({x - 20, y - 12}, {x + q.x + 20, y + q.y + 12}, kInk, 12); d->AddRect({x - 20, y - 12}, {x + q.x + 20, y + q.y + 12}, kEdge, 12, 1.5f); d->AddText(fText, 17, {x, y}, kCream, toast.c_str()); } }
    ImGui::Render();
    float dn = SDL_GetWindowPixelDensity(win);
    SDL_SetRenderScale(ren, dn, dn);
    SDL_SetRenderDrawColor(ren, 27, 44, 34, 255); SDL_RenderClear(ren);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), ren);
    if (shot) {
      if (frames == 3) if (const char* q = getenv("QUESTER_QUERY")) { if (strcmp(q, "parks")) snprintf(query, sizeof query, "%s", q); doSearch(!strcmp(q, "parks")); }
      if (getenv("QUESTER_PICK") && !searching && !places.empty() && !haveArea) { auto p = places[0]; setArea(p.box, p.name); canvas::fit(p.box); std::lock_guard<std::mutex> g(mx); places.clear(); }
      if (frames == 3) if (const char* q = getenv("QUESTER_AREA")) { world::Area a; char n[64] = ""; if (sscanf(q, "%lf,%lf,%lf,%lf,%63[^\n]", &a.s, &a.w, &a.n, &a.e, n) == 5) { high = true; setArea(a, n); canvas::fit(a); } }
      if (frames == 3) if (const char* q = getenv("QUESTER_ROUTE")) { int m; double v[4]; if (sscanf(q, "%d,%lf,%lf,%lf,%lf", &m, v, v + 1, v + 2, v + 3) == 5) { mode = (route::Mode)m; pin(0) = {true, v[0], v[1]}; pin(1) = {true, v[2], v[3]}; snprintf(endText[0], 120, "Start point"); snprintf(endText[1], 120, "Target point"); replanRoute(); } }
      static int sent = 0;
      if (const char* q = getenv("QUESTER_UPDATE")) if (!sent && (s.link || s.board) && frames > 30) { sent = 1; startUpdate(!strcmp(q, "cable")); }
      if (const char* q = getenv("QUESTER_LINES")) if (!sent && s.link && frames > 30) for (auto& m : s.maps) if (m.name == q) { sent = 1; addLines(m); break; }
      if (getenv("QUESTER_SEND") && !sent && haveArea && s.link && !planning && !planStale && plan.bytes && plan.error.empty()) { sent = 1; startBuild(!strcmp(getenv("QUESTER_SEND"), "sd")); }
      static int calm = 0;
      const bool quiet = frames > 60 && !planner::state().busy && !routeMeasuring && (!getenv("QUESTER_DEVICE") || (s.link && frames > 240)) && !canvas::loading() && !searching && !planning && !planStale && !phase && ((!getenv("QUESTER_SEND") && !getenv("QUESTER_UPDATE") && !getenv("QUESTER_LINES")) || (sent && ++sent > 200));
      calm = quiet ? calm + 1 : 0;
      const bool settled = calm > 40;
      if (settled || SDL_GetTicks() > (getenv("QUESTER_LINES") || getenv("QUESTER_SEND") || getenv("QUESTER_UPDATE") ? 540000u : getenv("QUESTER_ROUTE") ? 150000u : 45000u)) { SDL_Surface* f = SDL_RenderReadPixels(ren, nullptr); if (f) SDL_SaveBMP(f, shot); printf("shot after %d ms settled=%d\n", (int)SDL_GetTicks(), settled); { std::lock_guard<std::mutex> g(mx); printf("message: %s\n", toast.c_str()); fflush(stdout); } run = false; }
      frames++;
    }
    SDL_RenderPresent(ren);
  }
  prog.cancel = true; planCancel = true;
  if (!shot || getenv("QUESTER_DEVICE")) device::stop();
  canvas::stop();
  saveConfig();
  _exit(0);  // detached network threads may still be mid-request
}
