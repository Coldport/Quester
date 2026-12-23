#include "mapview.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <new>
#include "../assets/assets.h"
#include "../core/geo.h"
#include "../hal/board.h"
#include "../hal/gps.h"
#include "maps.h"
#include "recorder.h"
#include "settings.h"
#include "theme.h"

namespace mapview {
namespace {
constexpr int kSlots = 28, kMinZ = 8, kMaxZ = 17, kHalf = 233;
enum : uint8_t { Empty, Busy, Ready };
struct Slot {
  uint8_t state = Empty;
  int z = 0;
  uint32_t x = 0, y = 0, used = 0, gen = 0;
  bool covered = false;
  uint16_t* px = nullptr;
  std::vector<Label> labels;
  lv_image_dsc_t img{};
};
struct Key { int z; uint32_t x, y; };
struct Placed { double wx, wy; Label l; int w, h; };

std::mutex mx;
Slot slots[kSlots];
int nSlots = 0;
std::vector<Key> wanted;
RenderOptions opts;
uint32_t gen = 1, frame = 0;
volatile bool changed = false;
Perf pf{};
TileRenderer renderer;

lv_obj_t* obj = nullptr;
double cx = 0, cy = 0;  // world [0,1)
int z = 14;
bool following = true;
std::vector<Placed> placed;
std::vector<recorder::MapPt> live, routePts, pathPts;
std::string routePath;
uint32_t liveVer = 0;
std::vector<std::vector<lv_point_t>> liveLine, routeLine, pathLine;
bool dirty = true, relabel = true;
double drawnX = -1, drawnY = -1;
// The map can turn so that the way the device points is up. The tiles are then turned into one picture; lines, names and symbols are
// drawn on top of it at their turned places, so that names stay upright.
float rot = 0, rotS = 0, rotC = 1, labelRot = 0;  // degrees clockwise from north that point up
bool turned = false, rough = false;  // rough: drawn quickly in the middle of a turn, to be redone once it is over
uint32_t turnedAt = 0, composeMs = 0;
uint16_t* canvas = nullptr;
lv_image_dsc_t canvasImg{};
int clearRadius();
bool turning() { return rot != 0 && canvas; }
void toScreen(float dx, float dy, int& X, int& Y) { X = kHalf + (int)lroundf(dx * rotC + dy * rotS); Y = kHalf + (int)lroundf(dy * rotC - dx * rotS); }  // from pixels east and south of the middle

Slot* find(int zz, uint32_t x, uint32_t y) {
  for (int i = 0; i < nSlots; i++)
    if (slots[i].state == Ready && slots[i].gen == gen && slots[i].z == zz && slots[i].x == x && slots[i].y == y) return &slots[i];
  return nullptr;
}

void task(void*) {
  std::vector<Label> labels;
  for (;;) {
    Slot* s = nullptr;
    Key k{};
    RenderOptions o;
    uint32_t g;
    {
      std::lock_guard<std::mutex> l(mx);
      o = opts;
      g = gen;
      for (auto& w : wanted) {
        bool have = false;
        for (int i = 0; i < nSlots; i++) if (slots[i].state != Empty && slots[i].gen == gen && slots[i].z == w.z && slots[i].x == w.x && slots[i].y == w.y) have = true;
        if (have) continue;
        for (int i = 0; i < nSlots; i++) {
          if (slots[i].state == Busy) continue;
          if (slots[i].state == Empty || slots[i].gen != gen) { s = &slots[i]; break; }
          if (slots[i].used + 2 < frame && (!s || slots[i].used < s->used)) s = &slots[i];
        }
        if (s) { k = w; s->state = Busy; s->z = w.z; s->x = w.x; s->y = w.y; s->gen = g; s->used = frame; }
        break;
      }
    }
    if (!s) { vTaskDelay(pdMS_TO_TICKS(15)); continue; }
    uint32_t t = millis();
    bool cov = false, lack = false;
    try {
      auto l = maps.lock();
      cov = renderer.render(maps, maps, k.z, k.x, k.y, o, s->px, labels);
    } catch (const std::bad_alloc&) { lack = true; }  // a large route is being worked out; draw this tile later
    renderer.trim();
    if (lack) {
      labels.clear();
      { std::lock_guard<std::mutex> l(mx); s->state = Empty; }
      vTaskDelay(pdMS_TO_TICKS(400));
      continue;
    }
    t = millis() - t;
    {
      std::lock_guard<std::mutex> l(mx);
      s->labels.swap(labels);
      s->covered = cov;
      s->state = s->gen == gen ? Ready : Empty;
      pf.tiles++; pf.lastMs = t; pf.avgMs = pf.tiles == 1 ? t : (pf.avgMs * 7 + t) / 8;
      changed = true;
    }
    vTaskDelay(1);
  }
}

struct Look { const lv_font_t* font; uint32_t color; const char* icon; };
Look look(LabelKind k) {
  const LabelColors& L = labelColors(opts);
  const uint32_t ink = L.ink, blue = L.blue, green = L.green, brown = L.brown, red = L.red;
  switch (k) {
    case LabelKind::Peak: return {theme::face(&font_s), ink, IC_MOUNTAIN};
    case LabelKind::Town: return {theme::face(&font_m), ink, nullptr};
    case LabelKind::Place: return {theme::face(&font_s), L.place, nullptr};
    case LabelKind::Water: return {theme::face(&font_s), blue, nullptr};
    case LabelKind::Hut: return {theme::face(&font_s), brown, IC_HOME};
    case LabelKind::Camp: return {theme::face(&font_s), green, IC_TENT};
    case LabelKind::Spring: return {theme::face(&font_s), blue, IC_DROPLET};
    case LabelKind::View: return {theme::face(&font_s), green, IC_EYE};
    case LabelKind::Parking: return {theme::face(&font_s), blue, IC_PARKING};
    case LabelKind::Station: return {theme::face(&font_s), ink, IC_TRAIN};
    case LabelKind::Toilet: return {theme::face(&font_s), ink, IC_TOILET_PAPER};
    case LabelKind::Picnic: return {theme::face(&font_s), green, IC_TREES};
    case LabelKind::Waterfall: return {theme::face(&font_s), blue, IC_RIPPLE};
    case LabelKind::Trail: return {theme::face(&font_s), red, nullptr};
    case LabelKind::Street: return {theme::face(&font_s), L.place, nullptr};
    default: return {theme::face(&font_s), brown, nullptr};
  }
}

double scalePx() { return 256.0 * (double)(1u << z); }

void placeLabels(int x0, int y0, int x1, int y1) {
  struct Cand { const Label* l; double wx, wy; };
  std::vector<Cand> c;
  for (int ty = y0; ty <= y1; ty++) for (int tx = x0; tx <= x1; tx++)
    if (Slot* s = find(z, tx, ty)) for (auto& l : s->labels) c.push_back({&l, tx * 256.0 + l.x, ty * 256.0 + l.y});
  std::stable_sort(c.begin(), c.end(), [](const Cand& a, const Cand& b) { return a.l->prio < b.l->prio; });
  struct Box { float x0, y0, x1, y1; };
  std::vector<Box> boxes;
  std::vector<Placed> out;
  for (auto& k : c) {
    if (out.size() >= 26) break;
    Look lk = look(k.l->kind);
    lv_point_t sz{0, 0};
    if (k.l->text[0]) lv_text_get_size(&sz, k.l->text, lk.font, 0, -3, 170, LV_TEXT_FLAG_NONE);
    int top = lk.icon ? 11 : sz.y / 2, bottom = lk.icon ? 12 + sz.y : sz.y / 2, half = std::max<int>(sz.x / 2, lk.icon ? 12 : 0);
    const float ex = (float)(k.wx - x0 * 256.0), ey = (float)(k.wy - y0 * 256.0), bx = ex * rotC + ey * rotS, by = ey * rotC - ex * rotS;
    Box b{bx - half - 5, by - top - 3, bx + half + 5, by + bottom + 3};
    bool hit = false;
    for (auto& q : boxes) if (b.x0 < q.x1 && b.x1 > q.x0 && b.y0 < q.y1 && b.y1 > q.y0) { hit = true; break; }
    if (hit) continue;
    boxes.push_back(b);
    out.push_back({k.wx, k.wy, *k.l, (int)sz.x, (int)sz.y});
  }
  placed.swap(out);
  labelRot = rot;
}

int clearRadius() { return settings.rim ? 233 - settings.rimWidth : 233; }
// One turned picture, worked out by both processor cores: each takes the next few rows until none are left.
constexpr int kCells = 8;  // quarters of tiles: the view is at most three tiles wide, and the rest stays empty
struct Cell { const uint16_t* px; int16_t x, y; int8_t zoom; };
struct Turn { Cell cell[kCells * kCells]; float ux, vy, s, c; uint16_t empty; int inner; bool quick; uint32_t ink, edge; std::atomic<int> row; } job;  // inner: radius of the map inside the rim
TaskHandle_t helper = nullptr, asker = nullptr;
uint32_t composed = 0;
void IRAM_ATTR composeRows() {
  constexpr uint32_t M = 0x07E0F81F;
  const int32_t du = (int32_t)lroundf(job.c * 65536), dv = (int32_t)lroundf(job.s * 65536);
  const float ux = job.ux, vy = job.vy, rotS = job.s, rotC = job.c;
  const uint16_t empty = job.empty;
  const Cell* cell = job.cell;
  const bool quick = job.quick;
  constexpr int G = kCells;
  for (int from; (from = job.row.fetch_add(16)) < 466;) for (int Y = from; Y < std::min(from + 16, 466); Y++) {
    const float h = (float)(Y - kHalf);
    const int half = (int)sqrtf(std::max(0.f, 233.f * 233.f - h * h));
    if (!half) continue;
    uint16_t* out = canvas + Y * 466 + kHalf - half;
    int32_t u = (int32_t)((ux - half * rotC - h * rotS) * 65536), v = (int32_t)((vy - half * rotS + h * rotC) * 65536);
    for (int n = std::min(half * 2, 465); n >= 0; n--, u += du, v += dv, out++) {
      const uint32_t ui = (uint32_t)std::max<int32_t>(u, 0) >> 16, vi = (uint32_t)std::max<int32_t>(v, 0) >> 16;
      const Cell& c = cell[(vi >> 7 & 7) * G + (ui >> 7 & 7)];
      if (!c.px) { *out = empty; continue; }
      if (c.zoom) {
        const int a = ui & 127, b = vi & 127;
        *out = c.zoom > 0 ? c.px[(c.y + (b >> 1)) * 256 + c.x + (a >> 1)] : c.px[b * 512 + a * 2];
        continue;
      }
      const uint32_t lx = c.x + (ui & 127), ly = c.y + (vi & 127), fx = (uint32_t)u >> 11 & 31, fy = (uint32_t)v >> 11 & 31;
      const uint16_t* p = c.px + ly * 256 + lx;
      if (quick) { *out = *p; continue; }
      const int right = lx < 255, down = ly < 255 ? 256 : 0;
      auto wide = [](uint32_t k) { return (k | k << 16) & M; };
      const uint32_t top = (wide(p[0]) * (32 - fx) + wide(p[right]) * fx) >> 5 & M, low = (wide(p[down]) * (32 - fx) + wide(p[down + right]) * fx) >> 5 & M;
      const uint32_t k = (top * (32 - fy) + low * fy) >> 5 & M;
      *out = (uint16_t)(k | k >> 16);
    }
    if (job.inner >= 233) continue;
    // The rim, painted here because drawing it as a shape for every step of a turn is slow.
    const int in2 = (job.inner - 1) * (job.inner - 1), gap = Y - kHalf, clear = in2 > gap * gap ? (int)sqrtf((float)(in2 - gap * gap)) : -1;
    out = canvas + Y * 466 + kHalf;
    for (int X = -half; X < std::min(half, 233); X++) {
      if (X > -clear && X < clear) { X = clear - 1; continue; }
      const float past = (X * X + gap * gap - job.inner * job.inner) / (2.f * job.inner);  // pixels beyond the edge, close to it
      const uint32_t cover = past <= 0 ? 0 : past >= 1 ? 26 : (uint32_t)(past * 26);
      uint32_t k = (out[X] | (uint32_t)out[X] << 16) & M;
      k = (k * (32 - cover) + job.ink * cover) >> 5 & M;
      if (past > -.5f && past < 2.5f) { const uint32_t e = (uint32_t)(std::min({1.f, past + .5f, 2.5f - past}) * 32); k = (k * (32 - e) + job.edge * e) >> 5 & M; }
      out[X] = (uint16_t)(k | k >> 16);
    }
  }
}
// Draws the cached tiles, turned, into the canvas. Only the round part of the screen is filled.
void compose() {
  const uint32_t t0 = millis();
  std::lock_guard<std::mutex> g(mx);
  const bool quick = t0 - turnedAt < 350;
  struct Made { double x, y; float rot; int z; uint32_t gen, tiles; bool quick; lv_obj_t* on; };
  static Made made{};
  const Made now{cx, cy, rot, z, gen, pf.tiles, quick, obj};
  if (made.on && now.x == made.x && now.y == made.y && now.rot == made.rot && now.z == made.z && now.gen == made.gen && now.tiles == made.tiles && now.quick == made.quick && now.on == made.on) {
    for (int i = 0; i < nSlots; i++) if (slots[i].state == Ready && slots[i].used + 1 == frame) slots[i].used = frame;  // still in use
    return;
  }
  made = now;
  job.quick = rough = quick;
  const double mx0 = cx * scalePx(), my0 = cy * scalePx();
  const int x0 = (int)std::floor((mx0 - kHalf) / 256), y0 = (int)std::floor((my0 - kHalf) / 256);
  constexpr int G = kCells;
  Cell* cell = job.cell;
  std::fill(cell, cell + G * G, Cell{});
  for (int j = 0; j < 6; j++) for (int i = 0; i < 6; i++) {
    const int tx = x0 + (i >> 1), ty = y0 + (j >> 1);
    if (tx < 0 || ty < 0) continue;
    Cell& c = cell[j * G + i];
    if (Slot* s = find(z, tx, ty)) { s->used = frame; c = {s->px, (int16_t)((i & 1) * 128), (int16_t)((j & 1) * 128), 0}; }
    else if (Slot* p = find(z - 1, tx >> 1, ty >> 1)) { p->used = frame; c = {p->px, (int16_t)((tx & 1) * 128 + (i & 1) * 64), (int16_t)((ty & 1) * 128 + (j & 1) * 64), 1}; }
    else if (Slot* q = find(z + 1, tx * 2 + (i & 1), ty * 2 + (j & 1))) { q->used = frame; c = {q->px, 0, 0, -1}; }
  }
  const uint32_t land = landColor(opts);
  const uint16_t empty = (uint16_t)((land >> 8 & 0xF800) | (land >> 5 & 0x7E0) | (land >> 3 & 0x1F));
  job.ux = (float)(mx0 - x0 * 256.0); job.vy = (float)(my0 - y0 * 256.0); job.s = rotS; job.c = rotC; job.empty = empty;
  auto wide = [](uint32_t c) { const uint32_t k = (c >> 8 & 0xF800) | (c >> 5 & 0x7E0) | (c >> 3 & 0x1F); return (k | k << 16) & 0x07E0F81Fu; };
  const auto& pal = theme::palette(settings.theme);
  job.inner = clearRadius(); job.ink = wide(pal.ink); job.edge = wide(pal.edge); job.row = 0;
  asker = xTaskGetCurrentTaskHandle();
  if (!helper) xTaskCreatePinnedToCore([](void*) { for (;;) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); composeRows(); xTaskNotifyGive(asker); } }, "turn", 2560, nullptr, 3, &helper, 0);
  if (helper) xTaskNotifyGive(helper);
  composeRows();
  if (helper) ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
  composed++;
  composeMs = millis() - t0;
}

void project(const std::vector<recorder::MapPt>& in, std::vector<std::vector<lv_point_t>>& out) {
  out.clear();
  double k = scalePx() / 4294967296.0, ox = cx * scalePx() - kHalf, oy = cy * scalePx() - kHalf;
  lv_point_t last{-9999, -9999};
  bool lastIn = false;
  for (size_t i = 0; i < in.size(); i++) {
    double X = in[i].x * k - ox, Y = in[i].y * k - oy;
    bool vis = X > -200 && X < 666 && Y > -200 && Y < 666;
    if (in[i].gap) lastIn = false;
    if (!vis) { lastIn = false; continue; }
    lv_point_t p{(int32_t)X, (int32_t)Y};
    if (!lastIn) out.push_back({});
    else if (std::abs(p.x - last.x) + std::abs(p.y - last.y) < 3 && i + 1 < in.size()) continue;
    out.back().push_back(p);
    last = p;
    lastIn = true;
  }
}

bool beyond(int X, int Y, int by) { const int r = clearRadius() + by; X -= kHalf; Y -= kHalf; return X * X + Y * Y > r * r; }  // under the rim or off the round screen
void drawLines(lv_layer_t* layer, const std::vector<std::vector<lv_point_t>>& ls, uint32_t color, int w, int ox, int oy) {
  lv_draw_line_dsc_t d;
  lv_draw_line_dsc_init(&d);
  d.color = lv_color_hex(color);
  d.width = w;
  d.round_start = d.round_end = 1;
  const lv_area_t& clip = layer->_clip_area;
  for (auto& l : ls)
    for (size_t i = 0; i + 1 < l.size(); i++) {
      int ya = l[i].y + oy, yb = l[i + 1].y + oy, xa = l[i].x + ox, xb = l[i + 1].x + ox;
      if (turning()) { toScreen(xa - kHalf, ya - kHalf, xa, ya); toScreen(xb - kHalf, yb - kHalf, xb, yb); if (beyond(xa, ya, 3) && beyond(xb, yb, 3)) continue; }
      if (std::max(ya, yb) + w < clip.y1 || std::min(ya, yb) - w > clip.y2 || std::max(xa, xb) + w < clip.x1 || std::min(xa, xb) - w > clip.x2) continue;
      d.p1.x = xa; d.p1.y = ya; d.p2.x = xb; d.p2.y = yb;
      lv_draw_line(layer, &d);
    }
}

void drawText(lv_layer_t* layer, const char* t, const lv_font_t* f, uint32_t color, uint32_t halo, int x, int y, int w, int h) {
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.text = t;
  d.font = f;
  d.align = LV_TEXT_ALIGN_CENTER;
  d.line_space = -3;
  lv_area_t a{x, y, x + w - 1, y + h - 1};
  static const int8_t o[5][2] = {{-2, 0}, {2, 0}, {0, -2}, {0, 2}, {0, 0}};
  static const int8_t light[3][2] = {{-1, -1}, {2, 1}, {0, 0}};  // enough while everything moves
  if (rough && turning()) {
    for (auto& q : light) {
      d.color = lv_color_hex(&q == &light[2] ? color : halo);
      lv_area_t b{a.x1 + q[0], a.y1 + q[1], a.x2 + q[0], a.y2 + q[1]};
      lv_draw_label(layer, &d, &b);
    }
    return;
  }
  for (auto& q : o) {
    d.color = lv_color_hex(&q == &o[4] ? color : halo);
    lv_area_t b{a.x1 + q[0], a.y1 + q[1], a.x2 + q[0], a.y2 + q[1]};
    lv_draw_label(layer, &d, &b);
  }
}

void onDraw(lv_event_t* e) {
  lv_layer_t* layer = lv_event_get_layer(e);
  const lv_area_t clip = layer->_clip_area;
  const bool spin = turning();
  double ox = std::floor((spin ? drawnX : cx) * scalePx()) - kHalf, oy = std::floor((spin ? drawnY : cy) * scalePx()) - kHalf;  // the turned picture was made in tick()
  auto place = [&](double wx, double wy, int& X, int& Y) { if (spin) toScreen((float)(wx - ox - kHalf), (float)(wy - oy - kHalf), X, Y); else { X = (int)(wx - ox); Y = (int)(wy - oy); } };
  int x0 = (int)std::floor(ox / 256), y0 = (int)std::floor(oy / 256), x1 = (int)std::floor((ox + 465) / 256), y1 = (int)std::floor((oy + 465) / 256);
  std::lock_guard<std::mutex> g(mx);
  lv_draw_rect_dsc_t bg;  // shows until a tile is ready
  lv_draw_rect_dsc_init(&bg);
  bg.bg_color = lv_color_hex(landColor(opts));
  lv_area_t all{0, 0, 465, 465};
  if (!spin) lv_draw_rect(layer, &bg, &all);
  auto image = [&](Slot* s, int X, int Y, int scale) {
    int size = scale;  // 256 == 1:1
    if (X > clip.x2 || Y > clip.y2 || X + size < clip.x1 || Y + size < clip.y1) return;
    s->used = frame;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = &s->img;
    d.scale_x = d.scale_y = scale;
    d.pivot = {0, 0};
    lv_area_t a{X, Y, X + 255, Y + 255};
    lv_draw_image(layer, &d, &a);
  };
  if (spin) {
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = &canvasImg;
    lv_draw_image(layer, &d, &all);
  }
  // While a tile is still rendering, stretch whatever neighbouring zoom level is cached.
  if (!spin) for (int ty = y0; ty <= y1; ty++) for (int tx = x0; tx <= x1; tx++) {
    if (tx < 0 || ty < 0 || find(z, tx, ty)) continue;
    int X = (int)(tx * 256.0 - ox), Y = (int)(ty * 256.0 - oy);
    if (Slot* p = find(z - 1, tx >> 1, ty >> 1)) image(p, X - (tx & 1) * 256, Y - (ty & 1) * 256, 512);
    else for (int i = 0; i < 4; i++) if (Slot* c = find(z + 1, tx * 2 + (i & 1), ty * 2 + (i >> 1))) image(c, X + (i & 1) * 128, Y + (i >> 1) * 128, 128);
  }
  if (!spin) for (int ty = y0; ty <= y1; ty++) for (int tx = x0; tx <= x1; tx++)
    if (Slot* s = tx < 0 || ty < 0 ? nullptr : find(z, tx, ty)) image(s, (int)(tx * 256.0 - ox), (int)(ty * 256.0 - oy), 256);

  int dx = spin ? 0 : (int)std::lround((drawnX - cx) * scalePx()), dy = spin ? 0 : (int)std::lround((drawnY - cy) * scalePx());
  drawLines(layer, routeLine, darkMap(opts) ? 0x0E130F : 0xFFFFFF, 10, dx, dy);
  drawLines(layer, routeLine, labelColors(opts).route, 6, dx, dy);
  drawLines(layer, pathLine, darkMap(opts) ? 0x0E130F : 0xFFFFFF, 12, dx, dy);
  drawLines(layer, pathLine, 0x1273E6, 7, dx, dy);
  drawLines(layer, liveLine, darkMap(opts) ? 0x0E130F : 0xFFFFFF, 10, dx, dy);
  drawLines(layer, liveLine, labelColors(opts).live, 6, dx, dy);

  uint32_t halo = labelColors(opts).halo;
  for (auto& p : placed) {
    int X, Y;
    place(p.wx, p.wy, X, Y);
    if (X < -100 || X > 566 || Y < -60 || Y > 520 || Y - 40 > clip.y2 || Y + 80 < clip.y1) continue;
    if (spin && beyond(X, Y, -6)) continue;
    Look lk = look(p.l.kind);
    if (lk.icon) drawText(layer, lk.icon, &icon_s, lk.color, halo, X - 14, Y - 12, 28, 24);
    if (p.l.text[0]) drawText(layer, p.l.text, lk.font, lk.color, halo, X - p.w / 2 - 2, Y + (lk.icon ? 11 : -p.h / 2), p.w + 4, p.h);
  }

  if (!pathPts.empty()) {  // the goal
    int X, Y;
    place(pathPts.back().x / 4294967296.0 * scalePx(), pathPts.back().y / 4294967296.0 * scalePx(), X, Y);
    if (X > -40 && X < 506 && Y > -40 && Y < 506) {
      lv_draw_rect_dsc_t r;
      lv_draw_rect_dsc_init(&r);
      r.radius = LV_RADIUS_CIRCLE; r.bg_color = lv_color_hex(0x1273E6); r.border_color = lv_color_white(); r.border_width = 3;
      lv_area_t a{X - 20, Y - 20, X + 20, Y + 20};
      lv_draw_rect(layer, &r, &a);
      drawText(layer, IC_FLAG, &icon_s, 0xFFFFFF, 0x1273E6, X - 14, Y - 12, 28, 24);
    }
  }

  Fix f = gps::last();
  if (f.lat != 0 || f.lon != 0) {
    auto w = geo::toWorld(f.lat, f.lon);
    double X = w.x * scalePx() - ox, Y = w.y * scalePx() - oy;
    if (X > -300 && X < 766 && Y > -300 && Y < 766) {
      int px, py;
      place(w.x * scalePx(), w.y * scalePx(), px, py);
      uint32_t c = f.valid ? 0x1273E6 : 0x808080;
      lv_draw_rect_dsc_t r;
      lv_draw_rect_dsc_init(&r);
      r.radius = LV_RADIUS_CIRCLE;
      int acc = std::min(220, (int)(f.hdop * 5.f / metersPerPx()));
      if (f.valid && acc > 20) {
        r.bg_color = lv_color_hex(c); r.bg_opa = 36; r.border_color = lv_color_hex(c); r.border_width = 1; r.border_opa = 120;
        lv_area_t a{px - acc, py - acc, px + acc, py + acc};
        lv_draw_rect(layer, &r, &a);
      }
      if (f.valid && f.speed > 0.7f) {  // direction of travel; the compass has its own arrow on the rim
        float t = (f.course - (spin ? rot : 0)) * (float)M_PI / 180;
        auto tri = [&](float s, uint32_t col) {
          lv_draw_triangle_dsc_t d;
          lv_draw_triangle_dsc_init(&d);
          d.color = lv_color_hex(col);
          auto pt = [&](float ax, float ay) { lv_point_precise_t q; q.x = (lv_value_precise_t)(px + ax * cosf(t) - ay * sinf(t)); q.y = (lv_value_precise_t)(py + ax * sinf(t) + ay * cosf(t)); return q; };
          d.p[0] = pt(0, -20 * s); d.p[1] = pt(-14 * s, 15 * s); d.p[2] = pt(14 * s, 15 * s);
          lv_draw_triangle(layer, &d);
        };
        tri(1.4f, 0xFFFFFF);
        tri(1.f, c);
      } else {
        r.bg_opa = 255; r.border_opa = 255; r.bg_color = lv_color_hex(c); r.border_color = lv_color_white(); r.border_width = 4;
        lv_area_t a{px - 13, py - 13, px + 13, py + 13};
        lv_draw_rect(layer, &r, &a);
      }
    }
  }
  if (!following) {  // centre cross-hair
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(labelColors(opts).ink);
    lv_area_t a{kHalf - 11, kHalf - 1, kHalf + 11, kHalf + 1}, b{kHalf - 1, kHalf - 11, kHalf + 1, kHalf + 11};
    lv_draw_rect(layer, &r, &a);
    lv_draw_rect(layer, &r, &b);
  }
}

void onPress(lv_event_t* e) {
  static float pinch = 0;
  static uint32_t lastTap = 0;
  lv_event_code_t c = lv_event_get_code(e);
  if (c == LV_EVENT_PRESSED) pinch = 0;
  else if (c == LV_EVENT_PRESSING) {
    board::Touch t = *(board::Touch*)lv_indev_get_user_data(lv_indev_active());
    if (t.count == 2) {
      float d = hypotf(t.x[0] - t.x[1], t.y[0] - t.y[1]);
      if (pinch == 0) pinch = d;
      else if (d > pinch * 1.45f) { setZoom(z + 1); pinch = d; }
      else if (d < pinch / 1.45f) { setZoom(z - 1); pinch = d; }
      return;
    }
    if (pinch != 0) return;  // ignore the finger that stays down after a pinch
    lv_point_t v;
    lv_indev_get_vect(lv_indev_active(), &v);
    if (!v.x && !v.y) return;
    following = false;
    cx = std::min(std::max(cx - (v.x * rotC - v.y * rotS) / scalePx(), 0.0), 0.999999);
    cy = std::min(std::max(cy - (v.x * rotS + v.y * rotC) / scalePx(), 0.0), 0.999999);
    dirty = true;
  } else if (c == LV_EVENT_SHORT_CLICKED) {
    if (millis() - lastTap < 350) { setZoom(z + 1); lastTap = 0; } else lastTap = millis();
  }
}
}  // namespace

bool begin() {
  z = std::min(std::max<int>(settings.zoom, kMinZ), kMaxZ);
  setCenter(settings.lat, settings.lon);
  for (; nSlots < kSlots; nSlots++) {
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < 1900000) break;  // leave room for everything else
    Slot& s = slots[nSlots];
    s.px = (uint16_t*)heap_caps_aligned_alloc(32, 256 * 256 * 2, MALLOC_CAP_SPIRAM);
    if (!s.px) break;
    s.img.header.magic = LV_IMAGE_HEADER_MAGIC;
    s.img.header.cf = LV_COLOR_FORMAT_RGB565;
    s.img.header.w = s.img.header.h = 256;
    s.img.header.stride = 512;
    s.img.data_size = 256 * 256 * 2;
    s.img.data = (const uint8_t*)s.px;
  }
  if (nSlots < 12 || !renderer.begin()) return false;
  opts = {settings.night || settings.saver, settings.contours, settings.relief, settings.imperial, theme::mapStyle(settings.theme), settings.hide};
  return xTaskCreatePinnedToCore(task, "render", 12288, nullptr, 1, nullptr, 0) == pdPASS;
}

lv_obj_t* create(lv_obj_t* parent) {
  obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_set_size(obj, board::kW, board::kH);
  lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(obj, onDraw, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_add_event_cb(obj, onPress, LV_EVENT_ALL, nullptr);
  return obj;
}

void setTurn(float d) {
  d = fmodf(d, 360); if (d < 0) d += 360;
  if (d == rot) return;
  if (d != 0 && !canvas) {
    canvas = (uint16_t*)heap_caps_aligned_alloc(32, 466 * 466 * 2, MALLOC_CAP_SPIRAM);
    if (!canvas) return;  // stays north up
    memset(canvas, 0, 466 * 466 * 2);
    canvasImg.header.magic = LV_IMAGE_HEADER_MAGIC;
    canvasImg.header.cf = LV_COLOR_FORMAT_RGB565;
    canvasImg.header.w = canvasImg.header.h = 466;
    canvasImg.header.stride = 466 * 2;
    canvasImg.data_size = 466 * 466 * 2;
    canvasImg.data = (const uint8_t*)canvas;
  }
  if (d == 0) relabel = true;
  rot = d; rotS = sinf(d * (float)M_PI / 180); rotC = cosf(d * (float)M_PI / 180);
  turned = true; turnedAt = millis();
}
float turn() { return turning() ? rot : 0; }
bool swinging() { return turning() && rough; }

void tick() {
  if (!obj || lv_obj_get_screen(obj) != lv_screen_active()) return;
  static uint32_t lastFix = 0;
  Fix f = gps::last();
  if (following && f.valid) {
    auto w = geo::toWorld(f.lat, f.lon);
    if (std::fabs(w.x - cx) * scalePx() > 1 || std::fabs(w.y - cy) * scalePx() > 1) { cx = w.x; cy = w.y; dirty = true; }
  }
  if (millis() - lastFix > 1000) { lastFix = millis(); dirty = true; }
  if (recorder::version() != liveVer) { liveVer = recorder::version(); recorder::copyLine(live); dirty = true; }
  if (changed) { changed = false; dirty = relabel = true; }
  if (turning() && ((labelRot != rot && std::fabs(remainderf(rot - labelRot, 360)) > 15) || ((rough || labelRot != rot) && millis() - turnedAt > 400))) relabel = turned = true;  // names that now overlap make room
  if (!dirty && !turned) return;
  const bool moved = dirty;
  dirty = turned = false;
  double ox = cx * scalePx() - kHalf, oy = cy * scalePx() - kHalf;
  int x0 = std::max(0, (int)(ox / 256)), y0 = std::max(0, (int)(oy / 256)), n = 1 << z;
  int x1 = std::min(n - 1, (int)((ox + 465) / 256)), y1 = std::min(n - 1, (int)((oy + 465) / 256));
  static int lx0 = -1, ly0, lx1, ly1, lz;
  if (lx0 != x0 || ly0 != y0 || lx1 != x1 || ly1 != y1 || lz != z) { relabel = true; lx0 = x0; ly0 = y0; lx1 = x1; ly1 = y1; lz = z; }
  {
    std::lock_guard<std::mutex> g(mx);
    frame++;
    wanted.clear();
    auto add = [&](int a, int b, int c, int d) { for (int y = b; y <= d; y++) for (int x = a; x <= c; x++) if (x >= 0 && y >= 0 && x < n && y < n) wanted.push_back({z, (uint32_t)x, (uint32_t)y}); };
    add(x0, y0, x1, y1);
    double mxp = cx * n, myp = cy * n;
    std::sort(wanted.begin(), wanted.end(), [&](const Key& a, const Key& b) { return std::hypot(a.x + .5 - mxp, a.y + .5 - myp) < std::hypot(b.x + .5 - mxp, b.y + .5 - myp); });
    // One tile of look-ahead on the sides closest to the view.
    int fx = (int)ox % 256 > 128 ? x1 + 1 : x0 - 1, fy = (int)oy % 256 > 128 ? y1 + 1 : y0 - 1;
    add(fx, y0, fx, y1);
    add(x0, fy, x1, fy);
    if (relabel) { placeLabels(x0, y0, x1, y1); relabel = false; }
  }
  if (moved) {
    project(live, liveLine);
    project(routePts, routeLine);
    project(pathPts, pathLine);
  }
  drawnX = cx; drawnY = cy;
  if (turning()) compose();
  lv_obj_invalidate(obj);
}

void setCenter(double lat, double lon) { auto w = geo::toWorld(lat, lon); cx = w.x; cy = w.y; dirty = true; }
void center(double& lat, double& lon) { auto l = geo::toLatLon(cx, cy); lat = l.lat; lon = l.lon; }
void setZoom(int v) { v = std::min(std::max(v, kMinZ), kMaxZ); if (v != z) { z = v; dirty = relabel = true; } }
int zoom() { return z; }
void setFollow(bool on) { following = on; dirty = true; }
bool follow() { return following; }
uint32_t ink() { return labelColors(opts).ink; }
void reloadStyle() {
  std::lock_guard<std::mutex> g(mx);
  gen++;
  opts = {settings.night || settings.saver, settings.contours, settings.relief, settings.imperial, theme::mapStyle(settings.theme), settings.hide};
  for (int i = 0; i < nSlots; i++) if (slots[i].state == Ready) slots[i].state = Empty;
  placed.clear();
  dirty = relabel = true;
}
bool coveredHere() {
  std::lock_guard<std::mutex> g(mx);
  int n = 1 << z;
  Slot* s = find(z, (uint32_t)(cx * n), (uint32_t)(cy * n));
  return !s || s->covered;
}
static void fitTo(double la0, double lo0, double la1, double lo1, int w = 340, int h = 340, int down = 0) {  // into w by h pixels, moved down
  following = false;
  if (turning()) w = h = std::min(w, h);  // it has to fit at every angle
  auto a = geo::toWorld(la1, lo0), b = geo::toWorld(la0, lo1);
  cx = (a.x + b.x) / 2; cy = (a.y + b.y) / 2;
  int fit = kMaxZ - 1;
  while (fit > kMinZ && ((b.x - a.x) * 256 * (1 << fit) > w || (b.y - a.y) * 256 * (1 << fit) > h)) fit--;
  setZoom(fit);
  cx = std::min(std::max(cx + down * rotS / scalePx(), 0.0), 0.999999);
  cy = std::min(std::max(cy - down * rotC / scalePx(), 0.0), 0.999999);
  dirty = relabel = true;
}
bool showRoute(const std::string& p) {
  FILE* f = fopen(p.c_str(), "rb");
  if (!f) return false;
  std::vector<recorder::MapPt> v;
  double la0 = 90, la1 = -90, lo0 = 180, lo1 = -180;
  readGpx(f, [&](const TrackPoint& t) {
    if (v.size() > 60000) return;
    auto w = geo::toWorld(t.lat, t.lon);
    v.push_back({(uint32_t)(w.x * 4294967296.0), (uint32_t)(w.y * 4294967296.0), t.gap});
    la0 = std::min(la0, t.lat); la1 = std::max(la1, t.lat); lo0 = std::min(lo0, t.lon); lo1 = std::max(lo1, t.lon);
  });
  fclose(f);
  if (v.empty()) return false;
  routePts.swap(v);
  routePath = p;
  fitTo(la0, lo0, la1, lo1);
  return true;
}
void showPath(const std::vector<geo::LatLon>& p, bool straight, bool fit) {
  pathPts.clear();
  double la0 = 90, la1 = -90, lo0 = 180, lo1 = -180;
  auto put = [](geo::World w, bool gap) { pathPts.push_back({(uint32_t)(w.x * 4294967296.0), (uint32_t)(w.y * 4294967296.0), gap}); };
  for (size_t i = 0; i < p.size(); i++) {
    la0 = std::min(la0, p[i].lat); la1 = std::max(la1, p[i].lat); lo0 = std::min(lo0, p[i].lon); lo1 = std::max(lo1, p[i].lon);
    auto w = geo::toWorld(p[i].lat, p[i].lon);
    if (i) {  // long pieces are split, because only lines with both ends near the screen are drawn
      auto v = geo::toWorld(p[i - 1].lat, p[i - 1].lon);
      int n = std::min(600, 1 + (int)(geo::distance(p[i - 1].lat, p[i - 1].lon, p[i].lat, p[i].lon) / 60));
      if (straight) n = std::max(n | 1, 21);
      for (int k = 1; k < n; k++) put({v.x + (w.x - v.x) * k / n, v.y + (w.y - v.y) * k / n}, straight && !(k & 1));
    }
    put(w, !i);
  }
  if (fit && !p.empty()) fitTo(la0, lo0, la1, lo1, 270, 210, 18);  // clear of the buttons and the bar on top
  dirty = true;
}
void clearPath() { pathPts.clear(); dirty = true; }
void clearRoute() { routePts.clear(); routePath.clear(); dirty = true; }
std::string route() { return routePath; }
float metersPerPx() { double a, b; center(a, b); return geo::metersPerPixel(a, z); }
Perf perf() { pf.turnMs = composeMs; pf.turns = composed; return pf; }
}  // namespace mapview
