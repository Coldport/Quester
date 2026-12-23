#include "mapcanvas.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <map>
#include <thread>
#include "../../firmware/quester/src/core/geo.h"
#include "icons.h"
namespace canvas {
Overlay overlay;
struct Tile { enum S { Queued, Busy, Ready, Failed } s = Queued; std::vector<uint16_t> px; std::vector<Label> labels; SDL_Texture* tex = nullptr; uint32_t used = 0; double retry = 0; };
using Key = uint64_t;
static Key key(int z, uint32_t x, uint32_t y) { return (Key)z << 56 | (Key)x << 28 | y; }
static std::map<Key, Tile> tiles;
static std::vector<Key> wanted;
static std::mutex mx;
static std::condition_variable cv;
static std::vector<std::thread> pool;
static bool quit = false;
static SDL_Renderer* ren;
static uint32_t frame = 0, gen = 0;
static RenderOptions opts;
static double cx = .5, cy = .36;
static float zoom = 3, target = 3;
static ImVec2 pos0, size0;

static void work() {
  TileRenderer r; r.begin();
  world::Source src;
  std::vector<uint16_t> px(65536);
  std::vector<Label> labels;
  for (;;) {
    Key k = 0; RenderOptions o; uint32_t g;
    {
      std::unique_lock<std::mutex> l(mx);
      auto pick = [&] { for (Key w : wanted) { auto& t = tiles[w]; if (t.s == Tile::Queued || (t.s == Tile::Failed && ImGui::GetTime() > t.retry)) { k = w; return true; } } return false; };
      cv.wait(l, [&] { return quit || pick(); });
      if (quit) return;
      tiles[k].s = Tile::Busy; o = opts; g = gen;
    }
    src.failed = false;
    r.render(src, src, (int)(k >> 56), (uint32_t)(k >> 28) & 0xFFFFFFF, (uint32_t)k & 0xFFFFFFF, o, px.data(), labels);
    std::lock_guard<std::mutex> l(mx);
    if (g != gen) continue;
    auto& t = tiles[k];
    if (src.failed) { t.s = Tile::Failed; t.retry = ImGui::GetTime() + 5; }
    else { t.px = px; t.labels.swap(labels); t.s = Tile::Ready; }
  }
}
void start(SDL_Renderer* r) { ren = r; for (int i = 0; i < 6; i++) pool.emplace_back(work); }
void stop() { { std::lock_guard<std::mutex> l(mx); quit = true; } cv.notify_all(); for (auto& t : pool) t.join(); pool.clear(); for (auto& t : tiles) if (t.second.tex) SDL_DestroyTexture(t.second.tex); tiles.clear(); }
void setOptions(const RenderOptions& o) { std::lock_guard<std::mutex> l(mx); opts = o; gen++; for (auto& t : tiles) if (t.second.tex) SDL_DestroyTexture(t.second.tex); tiles.clear(); wanted.clear(); }
void go(double lat, double lon, float z) { auto w = geo::toWorld(lat, lon); cx = w.x; cy = w.y; zoom = target = z; }
static double worldPx() { return 256.0 * std::pow(2.0, zoom); }
void fit(const world::Area& a) {
  auto p = geo::toWorld(a.n, a.w), q = geo::toWorld(a.s, a.e);
  cx = (p.x + q.x) / 2; cy = (p.y + q.y) / 2;
  double w = std::max(q.x - p.x, 1e-7), h = std::max(q.y - p.y, 1e-7), sw = size0.x > 0 ? size0.x : 800, sh = size0.y > 0 ? size0.y : 760;
  zoom = target = (float)std::clamp(std::min(std::log2(sw * .72 / 256 / w), std::log2(sh * .72 / 256 / h)), 2.0, 16.5);
}
world::Area view(float in) {
  double s = worldPx(), hw = size0.x * (.5 - in) / s, hh = size0.y * (.5 - in) / s;
  auto a = geo::toLatLon(cx - hw, cy - hh), b = geo::toLatLon(cx + hw, cy + hh);
  return {std::max(b.lat, -84.9), std::max(a.lon, -180.0), std::min(a.lat, 84.9), std::min(b.lon, 180.0)};
}
bool loading() { std::lock_guard<std::mutex> l(mx); for (Key w : wanted) { auto i = tiles.find(w); if (i == tiles.end() || i->second.s != Tile::Ready) return true; } return false; }

struct Look { float size; ImU32 color; const char* icon; };
static Look look(LabelKind k, const RenderOptions& o) {
  const LabelColors& L = labelColors(o);
  auto c = [](uint32_t v) { return IM_COL32(v >> 16, v >> 8 & 255, v & 255, 255); };
  ImU32 ink = c(L.ink), blue = c(L.blue), green = c(L.green), brown = c(L.brown), red = c(L.red);
  switch (k) {
    case LabelKind::Town: return {17, ink, nullptr}; case LabelKind::Peak: return {14, ink, IC_MOUNTAIN}; case LabelKind::Hut: return {14, brown, IC_HOME};
    case LabelKind::Camp: return {14, green, IC_TENT}; case LabelKind::Spring: return {14, blue, IC_DROPLET}; case LabelKind::View: return {14, green, IC_EYE};
    case LabelKind::Parking: return {14, blue, IC_PARKING}; case LabelKind::Station: return {14, ink, IC_TRAIN}; case LabelKind::Toilet: return {14, ink, IC_TOILET_PAPER};
    case LabelKind::Picnic: return {14, green, IC_TREES}; case LabelKind::Waterfall: return {14, blue, IC_RIPPLE}; case LabelKind::Water: return {14, blue, nullptr};
    case LabelKind::Trail: return {13, red, nullptr}; case LabelKind::Contour: return {12, brown, nullptr}; default: return {13, ink, nullptr};
  }
}

void draw(ImVec2 pos, ImVec2 size, float density, ImFont* font, ImFont* icons, bool interactive) {
  pos0 = pos; size0 = size; frame++;
  ImGuiIO& io = ImGui::GetIO();
  ImDrawList* d = ImGui::GetWindowDrawList();
  ImVec2 mid(pos.x + size.x / 2, pos.y + size.y / 2);
  auto toScreen = [&](double lat, double lon) { auto w = geo::toWorld(lat, lon); double s = worldPx(); return ImVec2((float)(mid.x + (w.x - cx) * s), (float)(mid.y + (w.y - cy) * s)); };

  ImGui::SetCursorScreenPos(pos);
  ImGui::InvisibleButton("map", size, ImGuiButtonFlags_MouseButtonLeft);
  bool hover = ImGui::IsItemHovered() && interactive;
  static int grab = -1;  // -1 pan, 0-3 corners, 4 move
  auto handles = [&](ImVec2* h) { auto a = toScreen(overlay.area.n, overlay.area.w), b = toScreen(overlay.area.s, overlay.area.e); h[0] = a; h[1] = {b.x, a.y}; h[2] = b; h[3] = {a.x, b.y}; h[4] = {(a.x + b.x) / 2, (a.y + b.y) / 2}; };
  if (overlay.showArea && hover) {
    ImVec2 h[5]; handles(h);
    int at = -1;
    for (int i = 0; i < 5; i++) if (hypotf(io.MousePos.x - h[i].x, io.MousePos.y - h[i].y) < 16) at = i;
    if (!ImGui::IsMouseDown(0)) grab = at;
    if (at >= 0 || (grab >= 0 && ImGui::IsMouseDown(0))) ImGui::SetMouseCursor(grab == 4 || at == 4 ? ImGuiMouseCursor_ResizeAll : (at & 1) ? ImGuiMouseCursor_ResizeNESW : ImGuiMouseCursor_ResizeNWSE);
  } else if (!ImGui::IsMouseDown(0)) grab = -1;
  if (ImGui::IsItemActive() && (io.MouseDelta.x || io.MouseDelta.y)) {
    double s = worldPx();
    if (grab < 0) { cx = std::clamp(cx - io.MouseDelta.x / s, 0.0, 1.0); cy = std::clamp(cy - io.MouseDelta.y / s, 0.0, 1.0); }
    else {
      auto& A = overlay.area;
      auto p = geo::toWorld(A.n, A.w), q = geo::toWorld(A.s, A.e);
      double dx = io.MouseDelta.x / s, dy = io.MouseDelta.y / s, m = 24 / s;
      if (grab == 4) { p.x += dx; q.x += dx; p.y += dy; q.y += dy; }
      else {
        if (grab == 0 || grab == 3) p.x = std::min(p.x + dx, q.x - m); else q.x = std::max(q.x + dx, p.x + m);
        if (grab < 2) p.y = std::min(p.y + dy, q.y - m); else q.y = std::max(q.y + dy, p.y + m);
      }
      auto a = geo::toLatLon(p.x, p.y), b = geo::toLatLon(q.x, q.y);
      A = {std::max(b.lat, -84.9), std::max(a.lon, -180.0), std::min(a.lat, 84.9), std::min(b.lon, 180.0)};
      overlay.areaChanged = true;
    }
  }
  static float moved = 0;
  if (ImGui::IsItemActivated()) moved = 0;
  if (ImGui::IsItemActive()) moved += std::fabs(io.MouseDelta.x) + std::fabs(io.MouseDelta.y);
  if (overlay.picking && hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  if (overlay.picking && interactive && ImGui::IsItemDeactivated() && moved < 6) {
    double s = worldPx();
    auto g = geo::toLatLon(std::clamp(cx + (io.MousePos.x - mid.x) / s, 0.0, 1.0), std::clamp(cy + (io.MousePos.y - mid.y) / s, 0.0, 1.0));
    (overlay.picking == 1 ? overlay.start : overlay.target) = {true, g.lat, g.lon};
    overlay.picked = true;
  }
  auto zoomAt = [&](float z) {

    z = std::clamp(z, 2.f, 17.5f);
    double s = worldPx(), wx = cx + (io.MousePos.x - mid.x) / s, wy = cy + (io.MousePos.y - mid.y) / s;
    zoom = z; s = worldPx();
    cx = std::clamp(wx - (io.MousePos.x - mid.x) / s, 0.0, 1.0); cy = std::clamp(wy - (io.MousePos.y - mid.y) / s, 0.0, 1.0);
  };
  if (hover && io.MouseWheel) target = std::clamp(target + io.MouseWheel * .35f, 2.f, 17.5f);
  if (hover && ImGui::IsMouseDoubleClicked(0) && grab < 0 && !overlay.picking) target = std::min(target + 1, 17.5f);
  if (std::fabs(target - zoom) > .003f) zoomAt(zoom + (target - zoom) * std::min(1.f, io.DeltaTime * 14)); else zoom = target;

  d->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), true);
  d->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), darkMap(opts) ? IM_COL32(12, 16, 13, 255) : IM_COL32(233, 226, 204, 255));
  int tz = std::clamp((int)std::lround(zoom + std::log2(density)), 0, 17);
  double s = worldPx(), n = 1u << tz, ts = s / n;
  int x0 = std::max(0, (int)std::floor((cx - size.x / 2 / s) * n)), x1 = std::min((int)n - 1, (int)std::floor((cx + size.x / 2 / s) * n));
  int y0 = std::max(0, (int)std::floor((cy - size.y / 2 / s) * n)), y1 = std::min((int)n - 1, (int)std::floor((cy + size.y / 2 / s) * n));
  struct Placed { ImVec2 p; const Label* l; Look k; ImVec2 sz; };
  std::unique_lock<std::mutex> lock(mx);
  wanted.clear();
  for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) wanted.push_back(key(tz, x, y));
  double mxp = cx * n - .5, myp = cy * n - .5;
  std::sort(wanted.begin(), wanted.end(), [&](Key a, Key b) { auto q = [&](Key k) { return std::hypot((double)(k >> 28 & 0xFFFFFFF) - mxp, (double)(k & 0xFFFFFFF) - myp); }; return q(a) < q(b); });
  auto tex = [&](Tile& t) {
    if (!t.tex && t.s == Tile::Ready) { t.tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STATIC, 256, 256); SDL_UpdateTexture(t.tex, nullptr, t.px.data(), 512); SDL_SetTextureBlendMode(t.tex, SDL_BLENDMODE_NONE); t.px = {}; }
    t.used = frame; return t.tex;
  };
  std::vector<Placed> cand;
  for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
    ImVec2 a((float)std::round(mid.x + (x / n - cx) * s), (float)std::round(mid.y + (y / n - cy) * s)), b((float)std::round(mid.x + ((x + 1) / n - cx) * s), (float)std::round(mid.y + ((y + 1) / n - cy) * s));
    auto i = tiles.find(key(tz, x, y));
    if (i != tiles.end() && i->second.s == Tile::Ready) {
      d->AddImage((ImTextureID)(intptr_t)tex(i->second), a, b);
      for (auto& l : i->second.labels) { Look k = look(l.kind, opts); ImVec2 sz = l.text[0] ? font->CalcTextSizeA(k.size, 1e4f, 0, l.text) : ImVec2(0, 0); cand.push_back({{(float)(a.x + l.x / 256 * ts), (float)(a.y + l.y / 256 * ts)}, &l, k, sz}); }
    } else
      for (int up = 1; up <= 5 && up <= tz; up++) {  // stretch a cached ancestor meanwhile
        auto p = tiles.find(key(tz - up, x >> up, y >> up));
        if (p == tiles.end() || p->second.s != Tile::Ready) continue;
        float f = 1.f / (1 << up), u = (x & ((1 << up) - 1)) * f, v = (y & ((1 << up) - 1)) * f;
        d->AddImage((ImTextureID)(intptr_t)tex(p->second), a, b, {u, v}, {u + f, v + f});
        break;
      }
  }
  if (tiles.size() > 500) for (auto i = tiles.begin(); i != tiles.end();) { if (i->second.used + 200 < frame && i->second.s != Tile::Busy && std::find(wanted.begin(), wanted.end(), i->first) == wanted.end()) { if (i->second.tex) SDL_DestroyTexture(i->second.tex); i = tiles.erase(i); } else ++i; }

  std::stable_sort(cand.begin(), cand.end(), [](const Placed& a, const Placed& b) { return a.l->prio < b.l->prio; });
  std::vector<ImVec4> boxes;
  ImU32 halo = darkMap(opts) ? IM_COL32(20, 26, 21, 230) : IM_COL32(250, 246, 234, 230);
  auto text = [&](ImFont* f, float sz, ImVec2 p, ImU32 c, const char* t) { for (int i = 0; i < 8; i++) d->AddText(f, sz, {p.x + 1.4f * cosf(i * .785f), p.y + 1.4f * sinf(i * .785f)}, halo, t); d->AddText(f, sz, p, c, t); };
  for (auto& c : cand) {
    float hw = std::max(c.sz.x / 2, c.k.icon ? 9.f : 0.f) + 6, top = c.k.icon ? 10 : c.sz.y / 2 + 3, bot = c.k.icon ? 10 + c.sz.y : c.sz.y / 2 + 3;
    ImVec4 b(c.p.x - hw, c.p.y - top, c.p.x + hw, c.p.y + bot);
    if (boxes.size() > 90) break;
    if (std::any_of(boxes.begin(), boxes.end(), [&](const ImVec4& q) { return b.x < q.z && b.z > q.x && b.y < q.w && b.w > q.y; })) continue;
    boxes.push_back(b);
    if (c.k.icon) text(icons, 18, {c.p.x - 9, c.p.y - 9}, c.k.color, c.k.icon);
    float y = c.p.y + (c.k.icon ? 9 : -c.sz.y / 2);
    std::string all = c.l->text; size_t st = 0;  // peaks carry their height on a second line
    while (st < all.size()) { size_t e = all.find('\n', st); if (e == std::string::npos) e = all.size(); std::string ln = all.substr(st, e - st); ImVec2 q = font->CalcTextSizeA(c.k.size, 1e4f, 0, ln.c_str()); text(font, c.k.size, {c.p.x - q.x / 2, y}, c.k.color, ln.c_str()); y += q.y; st = e + 1; }
  }
  lock.unlock();
  cv.notify_all();

  for (auto& a : overlay.installed) d->AddRect(toScreen(a.n, a.w), toScreen(a.s, a.e), IM_COL32(79, 127, 63, 200), 4, 2);
  if (overlay.trail.size() > 1) {
    std::vector<ImVec2> line;
    auto flush = [&] { if (line.size() > 1) { d->AddPolyline(line.data(), (int)line.size(), IM_COL32_WHITE, 7); d->AddPolyline(line.data(), (int)line.size(), IM_COL32(123, 63, 228, 255), 4); } line.clear(); };
    for (auto& t : overlay.trail) { if (t.gap) flush(); auto p = toScreen(t.lat, t.lon); if (line.empty() || hypotf(p.x - line.back().x, p.y - line.back().y) > 1.5f) line.push_back(p); }
    flush();
  }
  for (int i = 0; i < 2; i++) {
    const Pin& p = i ? overlay.target : overlay.start;
    if (!p.on) continue;
    auto c = toScreen(p.lat, p.lon);
    d->AddCircleFilled(c, 15, IM_COL32_WHITE); d->AddCircleFilled(c, 12, i ? IM_COL32(217, 72, 43, 255) : IM_COL32(79, 127, 63, 255));
    d->AddText(icons, 15, {c.x - 7.5f, c.y - 7.5f}, IM_COL32_WHITE, i ? IC_FLAG : IC_MAP_PIN);
  }
  if (overlay.haveDevice) {
 auto p = toScreen(overlay.devLat, overlay.devLon); d->AddCircleFilled(p, 10, IM_COL32_WHITE); d->AddCircleFilled(p, 7, IM_COL32(18, 115, 230, 255)); }
  if (overlay.showArea) {
    ImVec2 h[5]; handles(h);
    ImU32 shade = IM_COL32(24, 40, 30, 90), red = IM_COL32(217, 72, 43, 255);
    ImVec2 e(pos.x + size.x, pos.y + size.y), a(std::clamp(h[0].x, pos.x, e.x), std::clamp(h[0].y, pos.y, e.y)), b(std::clamp(h[2].x, pos.x, e.x), std::clamp(h[2].y, pos.y, e.y));
    d->AddRectFilled(pos, {e.x, a.y}, shade); d->AddRectFilled({pos.x, b.y}, e, shade); d->AddRectFilled({pos.x, a.y}, {a.x, b.y}, shade); d->AddRectFilled({b.x, a.y}, {e.x, b.y}, shade);
    d->AddRect(h[0], h[2], red, 4, 3);
    for (int i = 0; i < 4; i++) { d->AddCircleFilled(h[i], 9, IM_COL32_WHITE); d->AddCircleFilled(h[i], 6, red); }
    d->AddCircleFilled(h[4], 13, IM_COL32_WHITE); d->AddCircle(h[4], 13, red, 0, 2.5f); d->AddLine({h[4].x - 6, h[4].y}, {h[4].x + 6, h[4].y}, red, 2.5f); d->AddLine({h[4].x, h[4].y - 6}, {h[4].x, h[4].y + 6}, red, 2.5f);
  }
  const char* credit = "OpenStreetMap contributors, Protomaps, Terrain Tiles";
  ImVec2 q = font->CalcTextSizeA(12, 1e4f, 0, credit);
  d->AddRectFilled({pos.x + size.x - q.x - 14, pos.y + size.y - 20}, {pos.x + size.x, pos.y + size.y}, halo);
  d->AddText(font, 12, {pos.x + size.x - q.x - 7, pos.y + size.y - 18}, darkMap(opts) ? IM_COL32(233, 224, 196, 255) : IM_COL32(46, 42, 34, 255), credit);
  d->PopClipRect();
}
}  // namespace canvas
