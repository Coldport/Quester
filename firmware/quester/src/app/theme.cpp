#include "theme.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../assets/assets.h"
#include "../core/render.h"
#include "settings.h"
namespace theme {
static const Palette kThemes[Count] = {
    {"Trail sign", 0xF6EBCB, 0xB9AD8C, 0x4A2F1C, 0x6B4629, 0x8B6540, 0xF5B335, 0xD9482B, 0x4F7F3F, 0x0C130E},
    {"Compass", 0xF3E9D2, 0xA9B4BF, 0x1C2A38, 0x2F455A, 0xB08D4F, 0xE5BC68, 0xD8432F, 0x2F6E73, 0x0A1119},
    {"Street racer", 0xF2F7FF, 0x9AA8C2, 0x121724, 0x25304A, 0x00B8E6, 0xFFE100, 0xE0245E, 0x0B7A55, 0x05070C},
    {"Vice coast", 0xFFF1FA, 0xDDB6E6, 0x4A2468, 0x6E3A8E, 0xFF6FB5, 0xFFC23D, 0xE8306E, 0x127F8C, 0x1E0F33},
    // Dark ink on light parchment, so "ink" (used behind text) is the light one here.
    {"Fantasy map", 0x3A2414, 0x6E4E2E, 0xE0C890, 0xCDAF70, 0x8A5A2B, 0x9C2F1B, 0xDB8D6C, 0xB4BE82, 0xF1E2B8}};
uint8_t mapStyle(int id) { return id == Racer ? kRacer : id == Vice ? kVice : id == Fantasy ? kFantasy : kTopo; }
const Palette& palette(int id) { return kThemes[id >= 0 && id < Count ? id : 0]; }
static const Palette& cur() { return palette(settings.theme); }
static int pct = -1;
static bool chg = false, onUsb = false, sure = false, known = false;
static float heading = 0;
static constexpr float kRad = (float)M_PI / 180;
static uint16_t to565(uint32_t c) { return (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x7E0) | ((c >> 3) & 0x1F)); }

static void paintTrail(uint16_t* px, int N) {  // dusk ridgeline with pines
  static const uint32_t col[4] = {0x1B2C25, 0x15241C, 0x101C15, 0x0A130D};
  static const float base[4] = {292, 336, 378, 412}, amp[4] = {30, 24, 18, 9};
  for (int x = 0; x < N; x++) {
    float r[4];
    for (int k = 0; k < 4; k++) r[k] = base[k] + amp[k] * (sinf(x * .013f + k * 2.1f) + .55f * sinf(x * .031f + k * 4.7f) + .25f * sinf(x * .083f + k));
    float d = fabsf(fmodf((float)x, 26.f) - 13.f);
    int seed = (x / 26 * 7919) % 17;
    r[3] = std::min(r[3], r[3] - (26 + seed) + d * (2.6f + seed * .05f));
    for (int y = 0; y < N; y++) {
      int k = y >= r[3] ? 3 : y >= r[2] ? 2 : y >= r[1] ? 1 : y >= r[0] ? 0 : -1;
      uint32_t c;
      if (k >= 0) c = col[k];
      else {
        float g = std::min(1.f, y / 300.f); g *= g;
        c = (uint32_t)(10 + 62 * g) << 16 | (uint32_t)(16 + 30 * g) << 8 | (uint32_t)(20 + 14 * g);
        if (y < 200 && ((x * 7349 + y * 9151) % 4001) < 2) c = 0x8C8A78;
      }
      px[y * N + x] = to565(c);
    }
  }
}
static void paintCompass(uint16_t* px, int N) {  // engraved compass rose, low contrast so text stays readable
  float m = N / 2.f;
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
    float dx = x - m, dy = y - m, r = sqrtf(dx * dx + dy * dy), a = atan2f(dx, -dy);
    float v = std::max(0.f, 1 - r / (m * 1.25f));
    uint32_t c = (uint32_t)(8 + 10 * v) << 16 | (uint32_t)(14 + 18 * v) << 8 | (uint32_t)(21 + 26 * v);
    auto star = [&](float len, float off) {
      float q = fmodf(a - off + 4 * (float)M_PI, (float)M_PI / 2);  // 0..90 degrees between points
      float t = q < (float)M_PI / 4 ? q : (float)M_PI / 2 - q;
      return r * (cosf(t) + sinf(t) * 5.2f) < len ? (q < (float)M_PI / 4 ? 1 : 2) : 0;
    };
    int s = star(196, 0), w = s ? 0 : star(128, (float)M_PI / 4);
    if (s == 1) c = 0x31404C; else if (s == 2) c = 0x1D2A36; else if (w == 1) c = 0x263541; else if (w == 2) c = 0x182430;
    if (fabsf(r - 150) < 1 || fabsf(r - 208) < 1.4f) c = 0x4A4434;
    px[y * N + x] = to565(c);
  }
}
static uint32_t mix(uint32_t a, uint32_t b, float t) {
  t = std::min(1.f, std::max(0.f, t));
  auto ch = [&](int s) { float x = (a >> s) & 255, y = (b >> s) & 255; return (uint32_t)(x + (y - x) * t) << s; };
  return ch(16) | ch(8) | ch(0);
}
static void paintRacer(uint16_t* px, int N) {  // night road running to a city skyline
  const float h = N * .5f, m = N / 2.f;
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
    uint32_t c;
    if (y < h) {
      c = mix(0x05070C, 0x1B1740, y / h);
      int b = x / 22, top = 34 + (b * 7919 % 13) * 6;
      if (y > h - top) c = (x % 22 > 3 && x % 22 < 19 && (y / 7 + b) % 3 == 0 && (x / 5 * 31 + y / 7 * 17) % 5 < 2) ? 0x4A4420 : 0x090C15;
    } else {
      float d = (y - h) / (N - h), half = 10 + d * 210, off = fabsf(x - m);
      c = off < half ? mix(0x0C0F18, 0x171C2A, d) : 0x070A10;
      if (fabsf(off - half) < 1 + d * 4) c = 0x006A88;
      if (off < 1 + d * 5 && fmodf(6.f / (d + .08f), 1.6f) < .8f) c = 0x6E6410;
    }
    px[y * N + x] = to565(c);
  }
}
static void paintVice(uint16_t* px, int N) {  // striped sun over the sea
  const float h = N * .62f, m = N / 2.f;
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
    uint32_t c;
    if (y < h) {
      c = mix(0x1E0F33, 0x7A2A5C, y / h);
      float r = hypotf(x - m, y - h * .78f);
      if (r < 92 && (y < h * .7f || (y / 5) % 3)) c = mix(0x9A6A2C, 0x94305E, (y - h * .78f + 92) / 184);
    } else {
      c = mix(0x174A5C, 0x0D1E38, (y - h) / (N - h));
      if (fabsf(x - m) < 80 - (y - h) * .25f && (y / 4) % 3 == 0 && (x + y * 5) % 37 < 26) c = 0x8A4A5C;
    }
    px[y * N + x] = to565(c);
  }
}
static void paintFantasy(uint16_t* px, int N) {  // aged parchment with a ruled border
  const float m = N / 2.f;
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
    float r = hypotf(x - m, y - m) / m;
    float s = sinf(x * .021f + 2 * sinf(y * .017f)) + sinf(y * .033f + 1.7f * sinf(x * .011f));
    uint32_t c = mix(0xEBD9AE, 0xDCC48E, .5f + s * .22f);
    c = mix(c, 0x9A6E3A, (r - .72f) * 1.9f);
    if (((x * 7349 + y * 9151) % 997) < 5) c = mix(c, 0x9A6E3A, .3f);
    if (fabsf(r - .955f) < .006f || fabsf(r - .93f) < .003f) c = 0x7A4A20;
    px[y * N + x] = to565(c);
  }
}
void paint(int id, uint16_t* px, int n) {
  switch (id) {
    case Compass: return paintCompass(px, n);
    case Racer: return paintRacer(px, n);
    case Vice: return paintVice(px, n);
    case Fantasy: return paintFantasy(px, n);
    default: return paintTrail(px, n);
  }
}

static void line(lv_layer_t* l, float x0, float y0, float x1, float y1, int w, uint32_t c, lv_opa_t o = 255) {
  lv_draw_line_dsc_t d;
  lv_draw_line_dsc_init(&d);
  d.color = lv_color_hex(c); d.width = w; d.opa = o; d.round_start = d.round_end = 1;
  d.p1.x = (lv_value_precise_t)x0; d.p1.y = (lv_value_precise_t)y0; d.p2.x = (lv_value_precise_t)x1; d.p2.y = (lv_value_precise_t)y1;
  lv_draw_line(l, &d);
}
static void tri(lv_layer_t* l, float ax, float ay, float bx, float by, float cx, float cy, uint32_t c, lv_opa_t o = 255) {
  lv_draw_triangle_dsc_t d;
  lv_draw_triangle_dsc_init(&d);
  d.color = lv_color_hex(c); d.opa = o;
  d.p[0].x = (lv_value_precise_t)ax; d.p[0].y = (lv_value_precise_t)ay; d.p[1].x = (lv_value_precise_t)bx; d.p[1].y = (lv_value_precise_t)by; d.p[2].x = (lv_value_precise_t)cx; d.p[2].y = (lv_value_precise_t)cy;
  lv_draw_triangle(l, &d);
}
static void label(lv_layer_t* l, const char* t, const lv_font_t* f, uint32_t c, int x, int y, int w, int h) {
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.text = t; d.text_local = 1; d.font = f; d.color = lv_color_hex(c); d.align = LV_TEXT_ALIGN_CENTER;
  lv_area_t a{x, y, x + w - 1, y + h - 1};
  lv_draw_label(l, &d, &a);
}
static void arc(lv_layer_t* l, int x, int y, int r, int w, int a0, int a1, uint32_t c, lv_opa_t o = 255) {
  lv_draw_arc_dsc_t d;
  lv_draw_arc_dsc_init(&d);
  d.color = lv_color_hex(c); d.width = w; d.start_angle = a0; d.end_angle = a1; d.center.x = x; d.center.y = y; d.radius = (uint16_t)r; d.opa = o;
  lv_draw_arc(l, &d);
}

static void drawBattery(lv_event_t* e) {
  lv_layer_t* l = lv_event_get_layer(e);
  lv_area_t a;
  lv_obj_get_coords((lv_obj_t*)lv_event_get_target(e), &a);
  const Palette& p = cur();
  bool low = pct >= 0 && pct < 15 && !onUsb;
  int x = a.x1, y = a.y1;
  if (pct < 0) {  // no battery fitted
    label(l, "USB", &font_s, p.muted, x, y + 3, 74, 24);
    return;
  }
  char t[8];
  snprintf(t, sizeof t, "%d", pct);
  uint32_t on = low ? p.alert : chg ? (settings.theme == Fantasy ? 0x4C6A20 : 0x8FD16A) : settings.theme == TrailSign ? 0x7FB069 : p.accent;
  if (settings.theme == Compass) {
    // Brass gauge: the needle sweeps from empty (left) to full (right).
    int cx = x + 19, cy = y + 21;
    arc(l, cx, cy, 18, 4, 180, 360, p.edge, 110);
    if (pct > 2) arc(l, cx, cy, 18, 4, 180, 180 + pct * 180 / 100, on);
    float q = (180 + pct * 1.8f) * kRad;
    line(l, cx, cy, cx + 13 * cosf(q), cy + 13 * sinf(q), 3, p.text);
    arc(l, cx, cy, 4, 4, 0, 360, on);
  } else if (settings.theme == Racer) {
    // Slanted boost bars.
    for (int i = 0; i < 6; i++) {
      float bx = x + 3 + i * 6.f;
      line(l, bx, y + 22, bx + 5, y + 7, 4, pct > i * 100 / 6 ? (i < 2 && !chg ? p.alert : on) : p.lit);
    }
  } else if (settings.theme == Vice) {
    // Three stars that go out one after another.
    for (int i = 0; i < 3; i++) {
      float f = std::min(1.f, std::max(0.f, (pct - i * 33.4f) / 33.3f)), cx = x + 7 + i * 13.5f, cy = y + 14;
      auto star = [&](float R, uint32_t c, lv_opa_t o) {
        for (int k = 0; k < 5; k++) {
          float q = (k * 72 - 90) * kRad, w = 90 * kRad;
          tri(l, cx + R * cosf(q), cy + R * sinf(q), cx + R * .42f * cosf(q + w), cy + R * .42f * sinf(q + w), cx + R * .42f * cosf(q - w), cy + R * .42f * sinf(q - w), c, o);
        }
      };
      star(8, p.muted, 90);
      if (f > .05f) star(3 + 5 * f, on, 255);
    }
  } else if (settings.theme == Fantasy) {
    // Potion flask that drains.
    int cx = x + 20, cy = y + 17;
    float a = 90 - (20 + 160 * pct / 100.f) , z = 90 + (20 + 160 * pct / 100.f);
    arc(l, cx, cy, 10, 3, 0, 360, p.text);
    arc(l, cx, cy, 7, 7, (int)(a + 360) % 360, (int)z % 360 == (int)(a + 360) % 360 ? (int)z - 1 : (int)z % 360, on);
    line(l, cx - 3, cy - 10, cx - 3, cy - 15, 2, p.text);
    line(l, cx + 3, cy - 10, cx + 3, cy - 15, 2, p.text);
    line(l, cx - 5, cy - 15, cx + 5, cy - 15, 3, p.edge);
  } else {
    // Four pines, one for each quarter; the last one shrinks as it empties.
    for (int i = 0; i < 4; i++) {
      float f = std::min(1.f, std::max(0.f, (pct - i * 25) / 25.f)), bx = x + 6 + i * 10.5f, by = y + 24;
      tri(l, bx, by - 20, bx - 5.5f, by, bx + 5.5f, by, p.edge, 120);
      if (f > .05f) { float k = .35f + .65f * f; tri(l, bx, by - 20 * k, bx - 5.5f * k, by, bx + 5.5f * k, by, on); }
    }
  }
  label(l, t, &font_s, low ? p.alert : settings.saver ? (settings.theme == Fantasy ? 0x4C6A20 : 0x8FD16A) : p.text, x + 40, y + 3, 36, 24);
}
lv_obj_t* battery(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, 74, 28);
  lv_obj_remove_flag(o, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
  lv_obj_add_event_cb(o, drawBattery, LV_EVENT_DRAW_MAIN, nullptr);
  return o;
}
static int fake = -1;
void testBattery(int p) { fake = p; pct = p; onUsb = chg = false; }
void setPower(int p, bool c, bool u) { if (fake < 0) { pct = p; chg = c; onUsb = u; } }

static void drawRing(lv_event_t* e) {
  lv_layer_t* l = lv_event_get_layer(e);
  const lv_area_t clip = l->_clip_area;
  const Palette& p = cur();
  constexpr int c = 233;
  arc(l, c, c, c, kRing, 0, 360, p.ink, 205);
  arc(l, c, c, c - kRing + 2, 2, 0, 360, p.edge);
  auto seen = [&](float y, int m) { return y + m >= clip.y1 && y - m <= clip.y2; };
  for (int d = 0; d < 360; d += 5) {
    if (d % 90 == 0) continue;
    float s = sinf(d * kRad), k = -cosf(d * kRad);
    if (!seen(c + k * 220, 20)) continue;
    bool major = d % 30 == 0;
    if (major) {
      char t[5];
      snprintf(t, sizeof t, "%d", d);
      label(l, t, &font_s, p.muted, (int)(c + s * 215) - 20, (int)(c + k * 215) - 11, 40, 22);
    } else line(l, c + s * 230, c + k * 230, c + s * (d % 10 ? 224 : 219), c + k * (d % 10 ? 224 : 219), 2, p.edge, d % 10 ? 150 : 255);
  }
  static const char* pts[4] = {"N", "E", "S", "W"};
  for (int i = 0; i < 4; i++) {
    float s = sinf(i * 90 * kRad), k = -cosf(i * 90 * kRad);
    if (seen(c + k * 214, 22)) label(l, pts[i], &font_l, i ? p.text : settings.theme == Fantasy ? p.accent : p.alert, (int)(c + s * 214) - 20, (int)(c + k * 214) - 19, 40, 38);
  }
}
static float reach() { return settings.rim ? 195 : 213; }  // middle of the pointer; without the ring it sits at the edge of the screen
static void drawPointer(lv_event_t* e) {
  if (!known) return;
  lv_layer_t* l = lv_event_get_layer(e);
  const lv_area_t clip = l->_clip_area;
  const Palette& p = cur();
  constexpr int c = 233;
  const float s = sinf(heading * kRad), k = -cosf(heading * kRad), m = reach();
  if (c + k * m + 30 < clip.y1 || c + k * m - 30 > clip.y2) return;
  lv_opa_t o = sure ? 255 : 120;
  auto pt = [&](float r, float side, float& x, float& y) { x = c + s * r - k * side; y = c + k * r + s * side; };
  float x[3], y[3];
  pt(m + 17, 0, x[0], y[0]); pt(m - 17, -17, x[1], y[1]); pt(m - 17, 17, x[2], y[2]);
  tri(l, x[0], y[0], x[1], y[1], x[2], y[2], p.ink, o);
  pt(m + 12, 0, x[0], y[0]); pt(m - 14, -12, x[1], y[1]); pt(m - 14, 12, x[2], y[2]);
  tri(l, x[0], y[0], x[1], y[1], x[2], y[2], p.accent, o);
}
static lv_obj_t* overlay(lv_obj_t* parent, lv_event_cb_t draw) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, 466, 466);
  lv_obj_remove_flag(o, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
  lv_obj_add_event_cb(o, draw, LV_EVENT_DRAW_MAIN, nullptr);
  return o;
}
void compassRing(lv_obj_t* parent) { overlay(parent, drawRing); }
static lv_obj_t* pointer = nullptr;
void compassPointer(lv_obj_t* parent) {
  pointer = overlay(parent, drawPointer);
  lv_obj_add_event_cb(pointer, [](lv_event_t* e) { if (pointer == lv_event_get_target(e)) pointer = nullptr; }, LV_EVENT_DELETE, nullptr);
}
void setHeading(bool m, bool k, float d) {
  if (m == sure && k == known && fabsf(remainderf(d - heading, 360)) < 1) return;
  auto touch = [] {  // redraw only around the pointer
    if (!pointer || !known) return;
    int x = 233 + (int)(sinf(heading * kRad) * reach()), y = 233 - (int)(cosf(heading * kRad) * reach());
    lv_area_t a{x - 26, y - 26, x + 26, y + 26};
    lv_obj_invalidate_area(pointer, &a);
  };
  touch();
  sure = m; known = k; heading = d;
  touch();
}

}  // namespace theme
