#include "theme.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../assets/assets.h"
#include "../core/render.h"
#include "mapview.h"
#include "settings.h"
namespace theme {
static const Palette kThemes[Count] = {
    {"Trail sign", 0xF6EBCB, 0xB9AD8C, 0x4A2F1C, 0x6B4629, 0x8B6540, 0xF5B335, 0xD9482B, 0x4F7F3F, 0x0C130E},
    {"Compass", 0xF3E9D2, 0xA9B4BF, 0x1C2A38, 0x2F455A, 0xB08D4F, 0xE5BC68, 0xD8432F, 0x2F6E73, 0x0A1119},
    {"Street racer", 0xF2F7FF, 0x9AA8C2, 0x121724, 0x25304A, 0x00B8E6, 0xFFE100, 0xE0245E, 0x0B7A55, 0x05070C},
    {"Vice coast", 0xFFF1FA, 0xDDB6E6, 0x4A2468, 0x6E3A8E, 0xFF6FB5, 0xFFC23D, 0xE8306E, 0x127F8C, 0x1E0F33},
    // Dark ink on light parchment, so "ink" (used behind text) is the light one here.
    {"Fantasy map", 0x24170C, 0x5E4630, 0xE6D8B0, 0xD3BD86, 0x3A2716, 0x9C2314, 0xDB8D6C, 0xB4BE82, 0xF3EAD0},
    {"Blueprint", 0xF4F9FF, 0xA9C6EC, 0x164A9C, 0x2463BE, 0xCFE3FB, 0xFFD866, 0xD9542F, 0x1E8A6A, 0x0A2658},
    {"Terminal", 0xB8FFCB, 0x5FAF78, 0x0A2415, 0x12402A, 0x2FBF68, 0x5CFF8A, 0xC2461E, 0x157A3E, 0x020805},
    {"Arctic", 0x1E2A38, 0x56697E, 0xDCE8F1, 0xBFD3E2, 0x6F94B5, 0x1F6FB2, 0xE79A86, 0x9CD0B4, 0xF4F8FB},  // light, like Fantasy
    {"Red planet", 0xFFF0E0, 0xE0B595, 0x5A2616, 0x7C3A22, 0xC9713E, 0xFFB25A, 0xD8402A, 0x3D7F78, 0x2A100A},
    {"Nordic", 0xF1EFE6, 0xA7ABA8, 0x1B1F21, 0x343B3E, 0x8C918F, 0xDCD0A8, 0xA8322B, 0x3F5F4A, 0x0B0D0E}};
uint8_t mapStyle(int id) { return id == Racer ? kRacer : id == Vice ? kVice : id >= Fantasy && id < Count ? kFantasy + (id - Fantasy) : kTopo; }
static bool light() { return settings.theme == Fantasy || settings.theme == Arctic; }
uint32_t good() { return light() ? 0x3F7A2E : 0x8FD16A; }
const lv_font_t* face(const lv_font_t* f) {
  if (settings.theme == Nordic) return f == &font_s ? &nord_s : f == &font_m ? &nord_m : f == &font_l ? &nord_l : f;
  if (settings.theme != Fantasy) return f;
  return f == &font_s ? &fable_s : f == &font_m ? &fable_m : f == &font_l ? &fable_l : f;
}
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
static void paintFantasy(uint16_t* px, int N) {  // a page from an old traveller's book: ink ranges on parchment
  const float m = N / 2.f;
  struct Hill { float x, h, w; };
  static const Hill far[] = {{60, 60, 52}, {128, 84, 60}, {205, 66, 56}, {262, 78, 54}, {338, 128, 74}, {412, 70, 56}}, close[] = {{20, 46, 50}, {92, 58, 58}, {170, 44, 52}, {250, 52, 60}, {322, 42, 52}, {396, 60, 60}, {460, 40, 48}};
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
    float r = hypotf(x - m, y - m) / m;
    float s = sinf(x * .021f + 2 * sinf(y * .017f)) + sinf(y * .033f + 1.7f * sinf(x * .011f));
    uint32_t c = mix(0xF1E7C9, 0xE6D7AE, .5f + s * .22f);
    c = mix(c, 0xA8824C, (r - .74f) * 1.7f);
    float ink = 0;
    auto range = [&](const Hill* H, int n, float base) {  // the nearest peak in front hides those behind it
      for (int i = n - 1; i >= 0; i--) {
        float dx = x - H[i].x, w = H[i].w, k = 1 - fabsf(dx) / w;
        if (k <= 0 || y > base) continue;
        float top = base - H[i].h * (k + .10f * sinf(dx * .55f + i * 2) * k * (1 - k) * 4);
        if (y < top - 1) continue;
        ink = y < top + 1.2f ? 1 : dx > 0 && y < top + H[i].h * .62f * k + 4 && fmodf(x * 1.f + (y - top) * .45f, 7.f) < 1.3f ? .75f : fabsf(dx + (y - top) * .12f) < .8f && y < top + 16 ? .6f : 0;
        return true;
      }
      return false;
    };
    if (!range(close, 7, 396)) range(far, 6, 368);
    if (y > 402 && y < 440 && (y - 402) % 11 < 1.f + (sinf(x * .16f + y) > .55f) && sinf(x * .05f + y * 1.7f) > .1f) ink = .5f;
    if (ink > 0) c = mix(c, 0x3A2716, ink * .34f);
    if (fabsf(r - .968f) < .005f || fabsf(r - .94f) < .0025f) c = 0x3A2716;
    else if (r > .945f && r < .963f && fmodf(atan2f(y - m, x - m) * 40 / (float)M_PI + 80, 2.f) < .9f) c = 0x9C2314;
    px[y * N + x] = to565(c);
  }
}
static void paintBlueprint(uint16_t* px, int N) {  // a drafting sheet
  const float m = N / 2.f;
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
    float dx = x - m, dy = y - m, r = hypotf(dx, dy);
    uint32_t c = mix(0x12408A, 0x0A2658, r / m * .8f);
    if (!((x + 7) % 20) || !((y + 7) % 20)) c = mix(c, 0x6FA3E4, ((x + 7) % 100) && ((y + 7) % 100) ? .16f : .32f);
    if (fabsf(r - 200) < 1 || (fabsf(r - 120) < .8f && fmodf(atan2f(dy, dx) * 30, 2.f) > 0)) c = mix(c, 0xCFE3FB, .35f);
    if ((fabsf(dx) < .8f && y % 24 < 16) || (fabsf(dy) < .8f && x % 24 < 16)) c = mix(c, 0xCFE3FB, .3f);
    px[y * N + x] = to565(c);
  }
}
static void paintTerminal(uint16_t* px, int N) {  // a radar screen
  const float m = N / 2.f;
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
    float dx = x - m, dy = y - m, r = hypotf(dx, dy), a = fmodf(atan2f(dy, dx) / (2 * (float)M_PI) + 1.62f, 1.f);
    uint32_t c = mix(0x06190E, 0x020805, r / m);
    c = mix(c, 0x2FBF68, a > .8f ? (a - .8f) * 1.1f : 0);
    if (fmodf(r, 58) < 1.3f || fabsf(dx) < .8f || fabsf(dy) < .8f) c = mix(c, 0x2FBF68, .28f);
    if (y % 4 == 0) c = mix(c, 0x000000, .45f);
    px[y * N + x] = to565(c);
  }
}
static void paintArctic(uint16_t* px, int N) {  // snowy peaks under a pale sky
  for (int x = 0; x < N; x++) {
    auto ridge = [&](float base, float amp, float f, float o) { float t = fmodf(x * f + o, 2.f), u = fmodf(x * f * 2.7f + o * 3, 2.f); return base - amp * (1 - fabsf(t - 1)) - amp * .28f * (1 - fabsf(u - 1)); };
    float a = ridge(330, 120, .0082f, .35f), b = ridge(390, 80, .0121f, 1.2f), c0 = 412 + 8 * sinf(x * .02f);
    bool sa = fmodf(x * .0082f + .35f, 2.f) > 1, sb = fmodf(x * .0121f + 1.2f, 2.f) > 1;  // the side away from the sun
    for (int y = 0; y < N; y++) {
      uint32_t c = mix(0xC3DAEB, 0xF3F6F8, y / 300.f);
      if (y >= a) c = mix(sa ? 0xC2D3E2 : 0xEDF3F8, 0xDDE8F0, (y - a) / 110);
      if (y >= b) c = mix(sb ? 0xB6CADC : 0xF6FAFC, 0xE2ECF3, (y - b) / 80);
      if (y >= c0) c = 0xF7FAFC;
      px[y * N + x] = to565(c);
    }
  }
}
static void paintMars(uint16_t* px, int N) {  // dunes and two small moons
  for (int x = 0; x < N; x++) {
    float r1 = 300 + 22 * sinf(x * .011f + 1) + 7 * sinf(x * .05f), r2 = 350 + 24 * sinf(x * .008f + 3.4f), r3 = 402 + 14 * sinf(x * .013f + .6f);
    if (x > 300 && x < 390) r1 = std::min(r1, 262 + std::max(0.f, fabsf(x - 345.f) - 26) * 3);  // a flat-topped hill
    for (int y = 0; y < N; y++) {
      uint32_t c = mix(0x1C0B0A, 0x7A3A22, y * (float)y / 90000);
      if (y < 220 && ((x * 7349 + y * 9151) % 4001) < 3) c = 0xA8806A;
      float m1 = hypotf(x - 118, y - 96), m2 = hypotf(x - 338, y - 62);
      if (m1 < 15) c = mix(0xC9A084, 0x5A3426, (m1 + (x - 118) * .8f) / 22);
      if (m2 < 7) c = 0xB08A70;
      if (y >= r1) c = mix(0x6E3220, 0x54241A, (y - r1) / 50);
      if (y >= r2) c = mix(0x54241A, 0x3E1911, (y - r2) / 50);
      if (y >= r3) c = 0x2A100A;
      px[y * N + x] = to565(c);
    }
  }
}
static void paintNordic(uint16_t* px, int N) {  // a lone peak in the mist, constellations above it, a carved ring around
  const float m = N / 2.f;
  static const uint8_t star[][2] = {{110, 74}, {134, 58}, {160, 66}, {178, 92}, {206, 84}, {150, 98}, {62, 112}, {84, 96}, {100, 122}, {40, 132}};  // halves of pixels
  static const uint8_t join[][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 4}, {2, 5}, {6, 7}, {7, 8}, {6, 9}};
  for (int x = 0; x < N; x++) {
    auto jag = [&](float f, float o) { const float t = fmodf(x * f + o, 2.f); return 1 - fabsf(t - 1); };
    const float dx = x - 236.f, peak = 150 + fabsf(dx) * (dx < 0 ? .92f : 1.06f) + 13 * jag(.071f, .3f) + 7 * jag(.19f, 1.1f);
    const float mid = 352 - 46 * jag(.013f, .2f) - 14 * jag(.047f, .8f), low = 404 - 20 * jag(.019f, 1.3f) - 6 * jag(.08f, .1f);
    for (int y = 0; y < N; y++) {
      const float fog = .5f + .25f * sinf(x * .013f + 2 * sinf(y * .011f)) + .25f * sinf(y * .029f + 1.6f * sinf(x * .009f));
      uint32_t c = mix(0x0B0D0E, 0x2A3134, y / 420.f * (.65f + .5f * fog));
      if (y >= peak) {  // snow on the ledges, bare rock on the side in shadow
        const float d = y - peak, lit = dx + 22 * sinf(y * .06f) < 0 ? 1 : .45f, snow = std::max(0.f, 1 - d / (95 + 40 * sinf(x * .11f + y * .05f)));
        c = mix(0x20272A, mix(0x2E373B, 0x7D898E, lit), snow * .8f);
        c = mix(c, 0x2A3134, std::min(1.f, d / 210));
      }
      if (y >= mid) c = mix(0x20272A, 0x181D1F, (y - mid) / 70);
      if (y >= low) c = 0x101415;
      for (auto& j : join) {
        const float ax = star[j[0]][0] * 2, ay = star[j[0]][1] * 2 - 60, bx = star[j[1]][0] * 2, by = star[j[1]][1] * 2 - 60, l = (bx - ax) * (bx - ax) + (by - ay) * (by - ay);
        const float t = std::min(1.f, std::max(0.f, ((x - ax) * (bx - ax) + (y - ay) * (by - ay)) / l)), d = hypotf(x - ax - t * (bx - ax), y - ay - t * (by - ay));
        if (y < peak && d < .9f) c = mix(c, 0x9FC4D8, .28f);
        const float e = std::min(hypotf(x - ax, y - ay), hypotf(x - bx, y - by));
        if (y < peak && e < 4) c = mix(c, 0xE8F4FA, (1 - e / 4) * .9f);
      }
      const float ex = x - m, ey = y - m, r = hypotf(ex, ey) / m;
      if (r > .9f) {  // two plaited strands between plain bands
        const float q = atan2f(ey, ex) * 18, a = .952f + .016f * sinf(q), b = .952f - .016f * sinf(q);
        const bool over = cosf(q) > 0;
        c = mix(c, 0x0B0D0E, .75f);
        if (fabsf(r - .985f) < .003f || fabsf(r - .919f) < .003f) c = 0x6E7472;
        const float da = fabsf(r - a), db = fabsf(r - b), top = over ? da : db, under = over ? db : da;
        if (top < .0055f) c = 0x8C918F; else if (top > .009f && under < .0055f) c = 0x5E6462;
      }
      px[y * N + x] = to565(c);
    }
  }
}
void paint(int id, uint16_t* px, int n) {
  switch (id) {
    case Compass: return paintCompass(px, n);
    case Racer: return paintRacer(px, n);
    case Vice: return paintVice(px, n);
    case Fantasy: return paintFantasy(px, n);
    case Blueprint: return paintBlueprint(px, n);
    case Terminal: return paintTerminal(px, n);
    case Arctic: return paintArctic(px, n);
    case Mars: return paintMars(px, n);
    case Nordic: return paintNordic(px, n);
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
  d.text = t; d.text_local = 1; d.font = face(f); d.color = lv_color_hex(c); d.align = LV_TEXT_ALIGN_CENTER;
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
  uint32_t on = low ? p.alert : chg ? good() : settings.theme == TrailSign ? 0x7FB069 : p.accent;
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
  } else if (settings.theme == Blueprint) {
    // A dimensioned drawing of a cell.
    const float x0 = x + 3, x1 = x + 33, y0 = y + 7, y1 = y + 21, f = x0 + 4 + (x1 - x0 - 8) * pct / 100;
    line(l, x0, y0, x1, y0, 2, p.text); line(l, x0, y1, x1, y1, 2, p.text); line(l, x0, y0, x0, y1, 2, p.text); line(l, x1, y0, x1, y1, 2, p.text);
    line(l, x1 + 3, y + 12, x1 + 3, y + 16, 3, p.text);
    for (float q = x0 + 4; q <= f; q += 4) line(l, q, y1 - 3, q + 2, y0 + 3, 2, on);
  } else if (settings.theme == Terminal) {
    for (int i = 0; i < 8; i++) { float q = x + 4 + i * 4.4f; line(l, q, y + 7, q, y + 21, 3, pct > i * 100 / 8 ? on : p.lit); }
  } else if (settings.theme == Arctic) {
    // Snowflake whose arms melt one after another.
    const float cx = x + 20, cy = y + 14;
    for (int i = 0; i < 6; i++) {
      const float q = (i * 60 - 90) * kRad, c = cosf(q), s = sinf(q);
      const uint32_t k = pct > i * 100 / 6 ? on : p.lit;
      line(l, cx, cy, cx + 12 * c, cy + 12 * s, 2, k);
      for (float d : {-.7f, .7f}) line(l, cx + 7 * c, cy + 7 * s, cx + 7 * c + 4 * cosf(q + d), cy + 7 * s + 4 * sinf(q + d), 2, k);
    }
  } else if (settings.theme == Nordic) {
    // A bar that empties from both ends towards the middle, between two pointed caps.
    const float cx = x + 19, cy = y + 14, half = 11.f * pct / 100;
    line(l, cx - 12, cy, cx + 12, cy, 9, p.edge, 170); line(l, cx - 12, cy, cx + 12, cy, 6, p.ink);
    if (pct > 2) line(l, cx - half, cy, cx + half, cy, 4, low ? p.alert : chg ? good() : 0x4FA3C7);
    for (int k : {-1, 1}) { tri(l, cx + k * 19, cy, cx + k * 14, cy - 5, cx + k * 14, cy + 5, p.edge); line(l, cx + k * 14, cy - 6, cx + k * 14, cy + 6, 2, p.text); }
  } else if (settings.theme == Mars) {
    // Planet with a ring that empties.
    const int cx = x + 20, cy = y + 14;
    arc(l, cx, cy, 7, 7, 0, 360, low ? p.alert : 0xC9552E);
    arc(l, cx, cy, 13, 3, 0, 360, p.lit);
    if (pct > 2) arc(l, cx, cy, 13, 3, 270, 270 + (int)(pct * 3.59f), on);
  } else {
    // Four pines, one for each quarter; the last one shrinks as it empties.
    for (int i = 0; i < 4; i++) {
      float f = std::min(1.f, std::max(0.f, (pct - i * 25) / 25.f)), bx = x + 6 + i * 10.5f, by = y + 24;
      tri(l, bx, by - 20, bx - 5.5f, by, bx + 5.5f, by, p.edge, 120);
      if (f > .05f) { float k = .35f + .65f * f; tri(l, bx, by - 20 * k, bx - 5.5f * k, by, bx + 5.5f * k, by, on); }
    }
  }
  label(l, t, &font_s, low ? p.alert : settings.saver ? good() : p.text, x + 40, y + 3, 36, 24);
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

// The rim is a real compass: it turns so that N and the arrow point to true north, and the top is where the device points.
// Without a heading it stays with north up, like the map.
static float onRim(float bearing) { return known ? bearing - heading : bearing; }
static void drawRing(lv_event_t* e) {
  lv_layer_t* l = lv_event_get_layer(e);
  const lv_area_t clip = l->_clip_area;
  const Palette& p = cur();
  constexpr int c = 233;
  const int W = settings.rimWidth;
  const float mid = c - W / 2.f;
  if (!lv_event_get_user_data(e) || !mapview::turn()) {  // a turned map already has the plain rim in its picture
    arc(l, c, c, c, W, 0, 360, p.ink, 205);
    arc(l, c, c, c - W + 2, 2, 0, 360, p.edge);
  }
  auto seen = [&](float y, int m) { return y + m >= clip.y1 && y - m <= clip.y2; };
  for (int d = 0; d < 360; d += 5) {
    if (d % 90 == 0) continue;
    float s = sinf(onRim(d) * kRad), k = -cosf(onRim(d) * kRad);
    if (!seen(c + k * mid, W / 2 + 14)) continue;
    bool major = d % 30 == 0;
    if (major) {
      char t[5];
      snprintf(t, sizeof t, "%d", d);
      label(l, t, &font_s, p.muted, (int)(c + s * (mid + 1)) - 32, (int)(c + k * (mid + 1)) - 11, 64, 23);
    } else if (d % 10 && mapview::swinging()) continue;  // the small marks return when it is still
    else { const float e = 230 - W * (d % 10 ? .16f : .29f); line(l, c + s * 230, c + k * 230, c + s * e, c + k * e, 2, p.edge, d % 10 ? 150 : 255); }
  }
  static const char* pts[4] = {"N", "E", "S", "W"};
  for (int i = 0; i < 4; i++) {
    float s = sinf(onRim(i * 90) * kRad), k = -cosf(onRim(i * 90) * kRad);
    const lv_font_t* f = W >= 34 ? &font_l : W >= 26 ? &font_m : &font_s;
    const int h = face(f)->line_height;
    if (seen(c + k * mid, 24)) label(l, pts[i], f, i ? p.text : light() ? p.accent : p.alert, (int)(c + s * mid) - 20, (int)(c + k * mid) - h / 2, 40, h);
  }
}
static float reach() { return settings.rim ? 233 - settings.rimWidth : 213; }  // middle of the pointer; without the ring it sits at the edge of the screen
static bool aimed = false;
static float aim = 0;
static constexpr int kAimHalf = 9;  // the bar spans twice this many degrees
static void drawTarget(lv_layer_t* l) {  // on the ring, or along the edge of the screen without it
  constexpr int c = 233;
  const int w = settings.rim ? settings.rimWidth : 12, a = (int)lroundf(onRim(aim)) + 990;
  const bool on = known && fabsf(remainderf(aim - heading, 360)) < 8;  // facing it
  arc(l, c, c, c, w, (a - kAimHalf - 1) % 360, (a + kAimHalf + 1) % 360, 0xFFFFFF);
  arc(l, c, c, c - 2, w - 4, (a - kAimHalf) % 360, (a + kAimHalf) % 360, on ? 0x18A558 : 0x1273E6);
  if (w < 26) return;
  const float r = c - w / 2.f;
  label(l, IC_FLAG, &icon_s, 0xFFFFFF, (int)(c + sinf(onRim(aim) * kRad) * r) - 14, (int)(c - cosf(onRim(aim) * kRad) * r) - 12, 28, 24);
}
static void drawPointer(lv_event_t* e) {
  if (aimed) drawTarget(lv_event_get_layer(e));
  if (!known) return;
  lv_layer_t* l = lv_event_get_layer(e);
  const lv_area_t clip = l->_clip_area;
  const Palette& p = cur();
  constexpr int c = 233;
  const float s = sinf(onRim(0) * kRad), k = -cosf(onRim(0) * kRad), m = reach();
  if (c + k * m + 30 < clip.y1 || c + k * m - 30 > clip.y2) return;
  lv_opa_t o = sure ? 255 : 120;
  auto pt = [&](float r, float side, float& x, float& y) { x = c + s * r - k * side; y = c + k * r + s * side; };
  float x[3], y[3];
  pt(m + 17, 0, x[0], y[0]); pt(m - 17, -17, x[1], y[1]); pt(m - 17, 17, x[2], y[2]);
  tri(l, x[0], y[0], x[1], y[1], x[2], y[2], p.ink, o);
  pt(m + 12, 0, x[0], y[0]); pt(m - 14, -12, x[1], y[1]); pt(m - 14, 12, x[2], y[2]);
  tri(l, x[0], y[0], x[1], y[1], x[2], y[2], p.accent, o);
}
static lv_obj_t* overlay(lv_obj_t* parent, lv_event_cb_t draw, void* onMap = nullptr) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, 466, 466);
  lv_obj_remove_flag(o, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
  lv_obj_add_event_cb(o, draw, LV_EVENT_DRAW_MAIN, onMap);
  return o;
}
lv_obj_t* compassRing(lv_obj_t* parent, bool onMap) { return overlay(parent, drawRing, onMap ? (void*)1 : nullptr); }
static lv_obj_t* pointer = nullptr;
void compassPointer(lv_obj_t* parent) {
  pointer = overlay(parent, drawPointer);
  lv_obj_add_event_cb(pointer, [](lv_event_t* e) { if (pointer == lv_event_get_target(e)) pointer = nullptr; }, LV_EVENT_DELETE, nullptr);
}
static void touchAt(float bearing, float r, int half) {
  int x = 233 + (int)(sinf(onRim(bearing) * kRad) * r), y = 233 - (int)(cosf(onRim(bearing) * kRad) * r);
  lv_area_t a{x - half, y - half, x + half, y + half};
  lv_obj_invalidate_area(pointer, &a);
}
static void touchTarget() { if (pointer && aimed) touchAt(aim, 233 - (settings.rim ? settings.rimWidth : 12) / 2.f, 54); }
static void touchRim() {  // all of the ring in small pieces, which leaves the map inside it alone
  if (!pointer) return;
  if (!settings.rim) { if (known) touchAt(0, reach(), 26); touchTarget(); return; }
  constexpr int n = 24;
  const float in = 214 - settings.rimWidth;
  for (int i = 0; i < n; i++) {
    float x0 = 466, y0 = 466, x1 = 0, y1 = 0;
    for (int k = 0; k < 3; k++) for (float q : {in, 235.f}) {
      const float a = (i + k * .5f) * 360 / n * kRad, x = 233 + sinf(a) * q, y = 233 - cosf(a) * q;
      x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y);
    }
    lv_area_t a{(int)x0 - 1, (int)y0 - 1, (int)x1 + 1, (int)y1 + 1};
    lv_obj_invalidate_area(pointer, &a);
  }
}
bool setHeading(bool m, bool k, float d) {
  if (m == sure && k == known && (!k || fabsf(remainderf(d - heading, 360)) < 1.5f)) return false;
  touchRim();
  sure = m; known = k; heading = d;
  if (!settings.rim) touchRim();
  return true;
}
void setTarget(bool k, float d) {
  if (k == aimed && fabsf(remainderf(d - aim, 360)) < 1) return;
  touchTarget();
  aimed = k; aim = d;
  touchTarget();
}

}  // namespace theme
