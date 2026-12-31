#include "orb.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
// How it is fast enough: for every pixel the distance from the middle and the direction are known. Each frame first fills small tables, by
// distance (zone) and by direction (1024 steps), and a pixel is then little more than one look into each.
namespace notter::orb {
namespace {
constexpr float kPi = 3.14159265f;
constexpr int kDir = 1024, kZones = 2048;  // directions, and distances of 1/16 pixel
enum Theme { Trail, Compass, Racer, Vice, Fantasy, Blueprint, Terminal, Arctic, Mars, Nordic, Count };
struct Look { uint32_t mood[5], second, hot; };  // rests, listens, thinks, speaks, trouble; a second color; the brightest spots
constexpr Look kLooks[Count] = {
    {{0xA9793F, 0xF5B335, 0xE8782E, 0xFFC65A, 0xD9482B}, 0x7FA860, 0xFFF3CF}, {{0x9C8350, 0xE5BC68, 0x6FB3B8, 0xF3DDA4, 0xD8432F}, 0x5E7C93, 0xFFFFFF},
    {{0x0A86AA, 0x00B8E6, 0xFFE100, 0x35D2FF, 0xE0245E}, 0xFF2D6B, 0xFFFFFF}, {{0xB0579F, 0xFF6FB5, 0xFF9A4D, 0xFF7FBF, 0xE8306E}, 0x3FD0DD, 0xFFE28A},
    {{0x9A6B4A, 0x9C2314, 0x6B4A22, 0xB02A18, 0xC46A48}, 0x5E4630, 0x4A0E08}, {{0x8FB4E4, 0xFFD866, 0xCFE3FB, 0xFFE9A8, 0xFF8A5F}, 0xA9C6EC, 0xFFFFFF},
    {{0x2FBF68, 0x5CFF8A, 0xB6FF5C, 0x7CFFA2, 0xFF7A3C}, 0x238A4C, 0xE8FFEF}, {{0x6F94B5, 0x1F6FB2, 0x2F8F86, 0x155A96, 0xC05A44}, 0x8FB0CA, 0x0E3C66},
    {{0xA85C34, 0xF08A45, 0x5FB8AE, 0xFFA45E, 0xD8402A}, 0xE8B98C, 0xFFF0E0}, {{0x8C918F, 0xDCD0A8, 0x8FB59C, 0xEDE6CC, 0xC2483E}, 0x7B8486, 0xFFFFFF}};
struct Way { float speed, glow, size; };
constexpr Way kWays[] = {{.35f, .45f, .9f}, {.9f, .9f, 1.f}, {2.6f, .8f, .96f}, {1.1f, 1.f, 1.f}, {.15f, .4f, .86f}};
enum Kind : uint8_t { None, Band, Reach, Braid, Core };
struct Zone { uint8_t kind, prof, much; };  // much: 0..64
struct Tables {
  Zone zone[kZones];
  int16_t warp[kDir], reach[kDir], strand[2][kDir];  // in 1/64 pixel
  uint16_t inverse[kDir];                            // of the core's edge
  uint8_t prof[6][kDir];                             // two bits: which color, six bits: how much of it
  uint8_t shade[256];                                // of the core, by its own edge: 128
  uint16_t color[256];
};
Tables* T = nullptr;
uint16_t *far_ = nullptr, *dir_ = nullptr, *out_ = nullptr;
int side_ = 0, theme_ = 0;
uint32_t back_ = 0, seed_ = 9;
float turn_ = 0, breath_ = 0, level_ = 0, speed_ = .35f, glow_ = .45f, size_ = .9f, rgb_[3], ray_[48];

float mod(float a, float n) { a = std::fmod(a, n); return a < 0 ? a + n : a; }
float unit(float v) { return std::clamp(v, 0.f, 1.f); }
uint8_t mix(int which, float v) { return (uint8_t)(which << 6 | (int)(unit(v) * 63)); }
float hash(int i) { uint32_t x = (uint32_t)i * 2654435761u; x ^= x >> 15; return (x * 2246822519u >> 16 & 1023) / 1023.f; }
// How far direction i (as a turn, 0..1) is from the nearest of n spokes, in turns, and which one that is.
float spoke(float at, int n, int* which = nullptr) { const float x = mod(at, 1) * n; const int k = (int)std::floor(x + .5f); if (which) *which = k % n; return std::fabs(x - k) / n; }
// A point of a star: 1 at the tip, narrow for a large "thin"
float point(float turns, float thin) { const float q = turns * 2 * kPi; return 1 / (std::cos(q) + thin * std::sin(q)); }

struct Paint {
  float R;
  void band(int prof, float in, float out, float much = 1, Kind kind = Band) const {
    const float a = in * R, b = out * R;
    for (int i = std::max(0, (int)((a - 1) * 16)); i < std::min(kZones, (int)((b + 1) * 16)); i++) {
      const float r = i / 16.f, m = std::min({1.f, r - a + .5f, b - r + .5f});
      if (m > 0) T->zone[i] = {kind, (uint8_t)prof, (uint8_t)(m * much * 64)};
    }
  }
  void line(int prof, float at, float width, float much = 1) const { band(prof, at - width / 2 / R, at + width / 2 / R, much); }  // width in pixels
  template <class F> void fill(int prof, F f) const { for (int i = 0; i < kDir; i++) T->prof[prof][i] = f(i / (float)kDir, i); }  // f(turns, i) gives mix()
  // The core reaches size * edge(turns). shade(x): 1 at its edge, up to 2 outside
  template <class E, class S> void core(float size, float most, E edge, S shade) const {
    for (int i = 0; i < kDir; i++) T->inverse[i] = (uint16_t)std::min(65535.f, 128 * 1024.f / std::max(1.f, size * R * edge(i / (float)kDir) * 64) * 64);
    for (int i = 0; i < 256; i++) T->shade[i] = shade(i / 128.f);
    for (int i = 0; i < std::min(kZones, (int)(most * R * 16)); i++) T->zone[i] = {Core, 0, 64};
  }
};
float soft(float x, float edge, float width) { return unit((edge - x) / width + .5f); }

void design(float R) {
  const Paint p{R};
  const float t = turn_, g = .35f + .65f * glow_, v = level_, b = std::sin(breath_);
  const auto ray = [](float at, int n) { return ray_[(int)(mod(at, 1) * n) % n]; };
  std::memset(T->zone, 0, sizeof T->zone); std::memset(T->warp, 0, sizeof T->warp);
  const auto glowing = [&](float x) { return mix(0, x < 1 ? (.62f + .38f * unit((.75f - x) * 2)) * (.6f + .4f * glow_) : .3f * g * unit((1.6f - x) / .6f)); };
  switch (theme_) {
    case Trail: {  // a campfire inside the lines of a map, with pines around it
      for (int i = 0; i < kDir; i++) { const float a = i * 2 * kPi / kDir; T->warp[i] = (int16_t)(64 * R * .022f * (std::sin(a * 3 + 1) + .7f * std::sin(a * 5 + t * .3f) + .4f * std::sin(a * 8 + 2))); }
      p.core(.17f + .01f * b + .035f * v, .54f, [&](float at) {  // three tongues that lean and flicker
        const float a = at * 2 * kPi + .1f * std::sin(t * 3);
        const auto tongue = [&](float lean, float sharp, float tall) { return tall * std::pow(std::max(0.f, -std::sin(a + lean)), sharp); };
        return 1 + .1f * std::cos(2 * a) + (.8f + .3f * v) * (tongue(0, 9, 1.1f + .15f * std::sin(t * 6)) + tongue(0, 2, .25f) + tongue(-.75f, 16, .45f + .2f * std::sin(t * 8 + 1)) + tongue(.7f, 16, .38f + .2f * std::sin(t * 7 + 3))); }, glowing);
      p.fill(0, [&](float at, int) { return mix(1, (.4f + .6f * unit(std::cos((at - t * .04f) * 2 * kPi))) * g); });
      p.fill(1, [&](float at, int) { return mix(0, (.35f + .65f * unit(std::cos((at + t * .07f) * 2 * kPi))) * g); });
      p.line(1, .56f, 1.6f); p.line(0, .64f, 1.4f); p.line(1, .72f, 1.6f);
      p.fill(2, [&](float, int) { return mix(1, .85f * g); });
      for (int i = 0; i < kDir; i++) { int k; const float q = spoke(i / (float)kDir, 40, &k) * 80; T->reach[i] = (int16_t)(64 * R * (.8f + (.07f + .05f * hash(k) + .1f * ray_[k]) * (1 - q))); }
      p.band(2, .79f, .995f, 1, Reach);
      break; }
    case Compass: {  // a rose that swings, inside its scale
      const float swing = .06f * std::sin(t * .9f) + (speed_ > 1.5f ? t * .06f : 0);
      p.core(1, .7f, [&](float at) { const float x = at + .25f - swing; return std::max({.1f, (.56f + .1f * v + .02f * b) * point(spoke(x, 4), 5.2f), (.36f + .08f * v) * point(spoke(x + .125f, 4), 4.6f)}); },
             [&](float x) { return mix(0, x < 1 ? (.42f + .3f * x) * (.7f + .3f * glow_) + (x > .9f ? .25f : 0) : 0); });
      p.fill(0, [&](float, int) { return mix(1, .8f * g); });
      p.fill(1, [&](float at, int) { int k; const float q = spoke(at + .25f, 72, &k) * R * .84f * 2 * kPi; const bool major = k % 6 == 0; return mix(major ? 0 : 1, soft(q, major ? 1.6f : .8f, 1) * (major ? 1 : .8f) * g); });
      p.fill(2, [&](float at, int) { const float q = spoke(at + .25f - swing, 1); return mix(0, std::max(soft(q, .02f, .004f), .9f * unit(ray(at, 48) * 1.2f))); });
      p.line(0, .75f, 1.4f); p.band(1, .78f, .88f); p.line(0, .91f, 1.4f); p.band(2, .94f, .99f);
      break; }
    case Racer: {  // a rev counter
      const float rev = speed_ > 1.5f ? .55f + .35f * std::sin(t * 1.7f) : .08f + .03f * b + 1.05f * v;
      const auto along = [](float at) { return mod(at - .375f, 1) / .75f; };  // 0..1 on the dial, clockwise from the lower left
      p.core(.15f, .24f, [](float) { return 1.f; }, glowing);
      p.fill(0, [&](float at, int) { const float x = along(at), n = x * 32, f = n - std::floor(n); if (x >= 1) return mix(0, 0); const bool red = x > .78f; const float cut = std::min(soft(.14f, f, .06f), soft(f, .86f, .06f)); return mix(red ? 1 : 0, cut * ((std::floor(n) + .5f) / 32 < rev ? 1 : .2f * g)); });
      p.fill(1, [&](float at, int) { const float x = along(at); if (x > 1.02f && x < 1.31f) return mix(0, 0); const float n = x * 8, q = std::fabs(n - std::floor(n + .5f)) / 8 * .75f * 2 * kPi * R * .57f; return mix(x > .77f && x < 1.03f ? 1 : 0, soft(q, 1.2f, 1) * .8f * g); });
      p.fill(2, [&](float at, int) { float q = mod(at - .375f - .75f * std::min(rev, 1.f) + .5f, 1) - .5f; q = std::fabs(q) * 2 * kPi * R * .36f; return mix(1, soft(q, 1.7f, 1.2f)); });
      p.fill(3, [&](float at, int) { const float x = along(at); return mix(x > .78f ? 1 : 0, x < 1 ? .75f * g : 0); });
      p.band(2, .17f, .52f); p.band(1, .53f, .61f); p.band(0, .66f, .88f); p.line(3, .95f, 2.4f);
      break; }
    case Vice: {  // the sun going down over neon
      p.core(.46f + .015f * b + .05f * v, .6f, [](float) { return 1.f; }, [&](float x) { return mix(0, x < 1 ? .74f : .32f * g * unit((1.35f - x) / .35f)); });
      p.fill(0, [&](float, int) { return mix(0, .9f * g); });
      p.fill(1, [&](float at, int) { const float q = spoke(at, 48) * 96; return mix(1, soft(q, .6f, .3f) * g); });
      for (int i = 0; i < kDir; i++) T->reach[i] = (int16_t)(64 * R * (.72f + .02f + .19f * ray(i / (float)kDir + .5f / 48, 48)));
      p.fill(2, [&](float at, int) { const float q = mod(at - t * .05f, .25f) * 4; return mix(q < .55f ? 1 : 0, std::min(soft(.03f, q, .02f), soft(q, q < .55f ? .5f : .95f, .02f)) * (q < .55f || q > .62f ? .9f : 0) * g); });
      p.line(0, .665f, 2.4f); p.band(1, .71f, .93f, 1, Reach); p.line(2, .97f, 2.6f);
      break; }
    case Fantasy: {  // a wax seal in a ring of runes
      p.core(.36f + .01f * b + .06f * v, .52f, [&](float at) { const float a = at * 2 * kPi; return 1 + .045f * std::sin(a * 7 + 1) + .03f * std::sin(a * 11 + 4) + .02f * v * std::sin(a * 5 + t * 4); },
             [&](float x) { const bool ring = std::fabs(x - .72f) < .035f, eye = x < .2f || std::fabs(x - .42f) < .03f; return mix(0, x > 1.04f ? 0 : ring || eye ? .98f : x > .9f ? .82f : .7f); });
      p.fill(0, [&](float, int) { return mix(1, .8f); });
      p.fill(1, [&](float at, int) {  // three strokes for each of 24 runes, none quite like another
        const float x = mod(at + t * .012f, 1) * 24; const int k = (int)x; const float f = x - k; float m = 0;
        for (int s = 0; s < 3; s++) if (hash(k * 3 + s) > .28f) m = std::max(m, soft(std::fabs(f - .2f - s * .28f), .055f, .05f));
        return mix(1, m * (.75f + .25f * g)); });
      p.fill(2, [&](float at, int) { const float x = mod(at + t * .012f, 1) * 24; const int k = (int)x; const float f = x - k; return mix(1, hash(k + 77) > .4f && f > .14f && f < .82f ? .9f : 0); });
      p.fill(3, [&](float at, int) { const float f = mod(at * 30 - t * .5f, 1); return mix(0, std::min(soft(.08f, f, .06f), soft(f, .56f, .06f))); });
      p.fill(4, [&](float at, int) { return mix(0, unit(ray(at, 48) * 1.4f)); });
      p.line(4, .6f, 3.f); p.line(0, .665f, 1.4f); p.band(1, .705f, .85f); p.line(2, .74f, 2.f); p.line(0, .89f, 2.2f); p.line(3, .965f, 3.f);
      break; }
    case Blueprint: {  // a gear on the drawing board
      p.core(.38f + .05f * v, .56f, [&](float at) { const float q = spoke(at + t * .03f, 12) * 24; return .84f + .2f * soft(q, .5f, .12f); },
             [&](float x) { const auto l = [&](float at, float w) { return soft(std::fabs(x - at), w, .025f); }; return mix(0, std::max({l(.975f, .03f), l(.5f, .022f), l(.2f, .022f), x < 1 ? .13f : 0.f}) * (.6f + .4f * glow_)); });
      p.fill(0, [&](float at, int) { const float f = mod(at * 36, 1); return mix(1, (f < .55f ? .8f : f > .72f && f < .82f ? .8f : 0) * g); });
      p.fill(1, [&](float at, int) { const float q = spoke(at, 48) * 96; return mix(0, soft(q, .3f, .2f)); });
      for (int i = 0; i < kDir; i++) T->reach[i] = (int16_t)(64 * R * (.655f + .2f * ray(i / (float)kDir + .5f / 48, 48)));
      p.fill(2, [&](float at, int) { const float q = spoke(at - t * .02f, 3); return mix(0, q < .13f ? .85f * g : 0); });
      p.fill(3, [&](float at, int) { const float q = spoke(at, 24) * 2 * kPi * R * .95f; return mix(1, soft(q, .7f, 1) * .8f * g); });
      p.line(0, .62f, 1.5f); p.band(1, .645f, .865f, 1, Reach); p.line(2, .89f, 2.f); p.band(3, .92f, .985f);
      break; }
    case Terminal: {  // a radar; the voice shakes its trace
      for (int i = 0; i < kDir; i++) { const float at = i / (float)kDir; T->strand[0][i] = T->strand[1][i] = (int16_t)(64 * R * (.6f + .13f * level_ * std::sin(at * 2 * kPi * 14 + t * 5) + .1f * (ray(at, 48) - .3f) * (level_ + (speed_ > 1.5f ? .8f : 0)))); }
      const auto sweep = [&](float at) { const float q = mod(t * .11f - at, 1); return q < .3f ? (1 - q / .3f) * (1 - q / .3f) : 0; };
      p.core(.1f + .04f * v, .16f, [](float) { return 1.f; }, glowing);
      p.fill(0, [&](float at, int) { return mix(0, .5f * sweep(at) * g); });
      p.fill(1, [&](float at, int) { return mix(1, std::max(.6f, sweep(at)) * g); });
      p.fill(2, [&](float, int) { return mix(0, 1); });
      p.fill(3, [&](float at, int) { const float q = spoke(at, 36) * 2 * kPi * R * .93f; return mix(1, std::max(soft(q, 1.1f, 1), sweep(at) * .5f) * g); });
      p.band(0, .16f, .86f); p.line(1, .3f, 1.4f); p.band(2, .43f, .78f, 1, Braid); p.line(1, .87f, 1.8f); p.band(3, .9f, .98f);
      break; }
    case Arctic: {  // a snow crystal: bands that bend at its arms become branches
      const float spin = t * .012f;
      for (int i = 0; i < kDir; i++) T->warp[i] = (int16_t)(64 * R * 1.9f * std::min(spoke(i / (float)kDir + spin, 6), .07f));
      const float w = .7f + .6f * v;
      p.core(1, .34f, [&](float at) { return std::max(.13f, (.27f + .05f * v) * point(spoke(at + spin + 1 / 12.f, 6), 2.6f)); }, [&](float x) { return mix(0, x < 1 ? .45f + .3f * x + (x > .86f ? .25f : 0) : 0); });
      const auto arms = [&](int prof, float at, float wide, float wing) {  // the arm itself, and the branches at this distance
        p.fill(prof, [&](float turns, int) { const float q = spoke(turns + spin, 6); return mix(q < wing * .8f || prof < 3 ? 0 : 1, std::max(soft(q * 2 * kPi * R * at, wide, 1), prof < 3 ? 0.f : soft(q, wing * w, .012f) * .95f) * (.55f + .45f * g)); }); };
      arms(0, .5f, 1.9f, 0); arms(3, .5f, 1.9f, .045f); arms(4, .68f, 1.9f, .055f); arms(5, .84f, 1.7f, .034f);
      p.band(0, .3f, .96f); p.line(3, .47f, 3.2f); p.line(4, .65f, 3.4f); p.line(5, .82f, 3.f);
      break; }
    case Mars: {  // the planet, its two moons and dust in the wind
      p.core(.4f + .008f * b, .47f, [](float) { return 1.f; }, [&](float x) { return mix(0, x < 1 ? .76f : .4f * g * unit((1.18f - x) / .18f)); });
      p.fill(0, [&](float at, int) { return mix(1, .42f * g + .3f * unit(std::cos((at - t * .1f) * 2 * kPi))); });
      p.fill(1, [&](float at, int) { const float q = spoke(at - t * .1f, 1) * 2 * kPi * R * .7f; return mix(1, std::max(soft(q, 4.2f, 1.2f), 0.f)); });
      p.fill(2, [&](float at, int) { const float q = spoke(at + t * .043f + .3f, 1) * 2 * kPi * R * .93f; return mix(1, soft(q, 3.f, 1.2f)); });
      p.fill(3, [&](float at, int) { const float q = spoke(at + t * .03f, 48) * 96; return mix(0, soft(q, .5f, .4f) * unit(ray(at + t * .03f + .5f / 48, 48) * 1.5f)); });
      for (int i = 0; i < kDir; i++) T->reach[i] = (int16_t)(64 * R * (.48f + .15f * ray(i / (float)kDir + t * .03f + .5f / 48, 48)));
      p.band(3, .475f, .64f, 1, Reach); p.line(1, .7f, 8.4f); p.line(0, .7f, 1.4f); p.line(2, .93f, 6.f); p.line(0, .93f, 1.2f);
      break; }
    case Nordic: default: {  // a shield with a woven border
      p.core(.15f + .01f * b + .04f * v, .22f, [](float) { return 1.f; }, [&](float x) { return mix(0, x < .8f ? .85f : x < 1 ? .45f : 0); });
      p.fill(0, [&](float at, int) { const float f = mod(at * 8 + t * .1f, 2); return mix(f < 1 ? 0 : 1, std::min(soft(.04f, mod(f, 1), .04f), soft(mod(f, 1), .96f, .04f)) * (f < 1 ? .72f : .34f) * g); });
      p.fill(1, [&](float, int) { return mix(0, .9f * g); });
      p.fill(2, [&](float at, int) { return mix(0, .75f * g + .25f * unit(std::cos((at - t * .08f) * 4 * kPi))); });
      for (int i = 0; i < kDir; i++) { const float a = i * 2 * kPi / kDir, s = (.05f + .035f * ray(i / (float)kDir, 48)) * std::sin(a * 12 + t * .5f); T->strand[0][i] = (int16_t)(64 * R * (.83f + s)); T->strand[1][i] = (int16_t)(64 * R * (.83f - s)); }
      p.band(0, .22f, .62f + .03f * v); p.line(1, .68f, 2.2f); p.band(2, .72f, .94f, 1, Braid); p.line(1, .975f, 2.2f);
      break; }
  }
}

void draw() {
  const float R = side_ / 2.f * size_;
  design(R);
  const Look& l = kLooks[theme_];
  const auto part = [](uint32_t c, int k) { return (float)(c >> (16 - 8 * k) & 255); };
  for (int i = 0; i < 256; i++) {  // from the background to the color, and in the last quarter on to the brightest one
    const float at = (i & 63) / 63.f, a = std::min(1.f, at / .76f), h = at > .76f ? (at - .76f) / .24f * .8f : 0;
    int c[3];
    for (int k = 0; k < 3; k++) { const float full = i >> 6 & 1 ? part(l.second, k) : rgb_[k]; float x = part(back_, k); x += (full - x) * a; x += (part(l.hot, k) - x) * h; c[k] = (int)x; }
    T->color[i] = (uint16_t)((c[0] >> 3) << 11 | (c[1] >> 2) << 5 | c[2] >> 3);
  }
  // Nordic's field is a spiral: directions shift with the distance.
  const int twist = theme_ == Nordic ? (int)(65536 * .16f / (R * 64) * 256) : 0, half = side_ / 2;
  const float sun = R * .46f, planet = R * .4f;
  for (int y = 0; y < side_; y++) {
    // What only depends on the line: the stripes of the sun, the lines of a screen, the bands of a planet
    int gap = 0, lift = 0, dim = 64;
    const float dy = y - half + .5f;
    if (theme_ == Vice) { const float s = dy / sun; lift = (int)(-s * 16); if (s > -.05f) { const float f = mod(s * 6 - turn_ * .12f, 1); gap = f < .16f + .38f * s; } }
    else if (theme_ == Terminal) dim = y % 3 == 2 ? 40 : 64;
    else if (theme_ == Mars) lift = (int)(9 * std::sin(dy / planet * 7 + .8f * std::sin(dy / planet * 13 + turn_ * .2f)));
    const uint16_t *f = far_ + y * side_, *w = dir_ + y * side_;
    uint16_t* o = out_ + y * side_;
    for (int x = 0; x < side_; x++) {
      const int a = w[x] >> 6;
      const int far = f[x], z = std::max(0, far + T->warp[a]) >> 2;
      int v = 0;
      if (z < kZones) {
        const Zone k = T->zone[z];
        switch (k.kind) {
          case None: break;
          case Band: { const uint8_t q = T->prof[k.prof][twist ? ((w[x] + (far * twist >> 8)) >> 6) & (kDir - 1) : a]; v = (q & 192) | (q & 63) * k.much * dim >> 12; break; }
          case Reach: { const uint8_t q = T->prof[k.prof][a]; v = (q & 192) | (q & 63) * k.much * std::clamp(T->reach[a] - far + 32, 0, 64) >> 12; break; }
          case Braid: { const uint8_t q = T->prof[k.prof][a]; const int d = std::min(std::abs(far - T->strand[0][a]), std::abs(far - T->strand[1][a])); v = (q & 192) | (q & 63) * std::clamp(150 - d, 0, 64) * dim >> 12;
            if (theme_ == Terminal && !(v & 63)) { const uint8_t s = T->prof[0][a]; v = (s & 192) | (s & 63) * dim >> 6; } break; }
          case Core: {
            const int rel = std::min(255, (int)((uint32_t)far * T->inverse[a] >> 16));
            v = T->shade[rel];
            if (rel < 128 && (lift || gap || theme_ == Mars)) {
              int s = v & 63;
              if (gap) s = 0;
              else { s += lift; if (theme_ == Mars) s += (half - x) * 26 / half * 2 - 6; s = std::clamp(s, 6, 63); }
              v = (v & 192) | s;
            }
            break; }
        }
      }
      o[x] = T->color[v];
    }
  }
}
}  // namespace

void end() { std::free(T); std::free(far_); std::free(dir_); std::free(out_); T = nullptr; far_ = dir_ = out_ = nullptr; }
bool begin(int side, int theme, uint32_t back) {
  end();
  side_ = side; theme_ = theme >= 0 && theme < Count ? theme : 0; back_ = back;
  const size_t n = (size_t)side * side * 2;
  T = (Tables*)std::calloc(1, sizeof(Tables)); far_ = (uint16_t*)std::malloc(n); dir_ = (uint16_t*)std::malloc(n); out_ = (uint16_t*)std::malloc(n);
  if (!T || !far_ || !dir_ || !out_) { end(); return false; }
  for (int y = 0; y < side; y++) for (int x = 0; x < side; x++) {
    const float dx = x - (side - 1) / 2.f, dy = y - (side - 1) / 2.f;
    far_[y * side + x] = (uint16_t)std::min(65535.f, std::sqrt(dx * dx + dy * dy) * 64);
    dir_[y * side + x] = (uint16_t)(int)std::lround(std::atan2(dy, dx) * 10430.378f);
  }
  turn_ = breath_ = level_ = 0; speed_ = kWays[0].speed; glow_ = kWays[0].glow; size_ = kWays[0].size;
  for (int k = 0; k < 3; k++) rgb_[k] = (float)(kLooks[theme_].mood[0] >> (16 - 8 * k) & 255);
  for (float& r : ray_) r = 0;
  draw();
  return true;
}
const uint16_t* pixels() { return out_; }
void step(float dt, Mood m, float level) {
  if (!T) return;
  dt = std::clamp(dt, 0.f, .1f);
  const float k = std::min(1.f, dt * 6);
  const Way& w = kWays[m];
  speed_ += (w.speed - speed_) * k; glow_ += (w.glow - glow_) * k; size_ += (w.size - size_) * k;
  for (int i = 0; i < 3; i++) rgb_[i] += ((float)(kLooks[theme_].mood[m] >> (16 - 8 * i) & 255) - rgb_[i]) * k;
  turn_ = std::fmod(turn_ + speed_ * dt, 3600.f); breath_ = std::fmod(breath_ + dt * (m == Rest || m == Trouble ? 1.6f : 3.2f), 2 * kPi);
  const float want = m == Listen || m == Speak ? unit(level) : 0;
  level_ += (want - level_) * std::min(1.f, dt * (want > level_ ? 22 : 7));  // up at once, down slowly
  for (int i = 0; i < 48; i++) {
    seed_ = seed_ * 1664525 + 1013904223;
    const float x = m == Think ? .5f + .5f * std::sin(i * 2 * kPi * 3 / 48 - turn_ * 5) : level_ * (.35f + .65f * ((seed_ >> 16 & 255) / 255.f));  // thinking: a wave runs around
    ray_[i] += (x - ray_[i]) * std::min(1.f, dt * 14);
  }
  draw();
}
uint32_t color() { return (uint32_t)rgb_[0] << 16 | (uint32_t)rgb_[1] << 8 | (uint32_t)rgb_[2]; }
float turn() { return turn_; }
}  // namespace notter::orb
