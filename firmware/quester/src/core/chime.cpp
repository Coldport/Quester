#include "chime.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace chime {
enum Voice : uint8_t { Soft, Wood, Bell, Reed, Beep };
struct Note { uint16_t hz, to, at, ms; };  // glides from hz to `to`; times in ms
struct Tune { Voice voice; float level; Note n[4]; };
static const Tune kTune[] = {
    {Soft, .30f, {{784, 784, 0, 300}, {1175, 1175, 110, 420}, {1568, 1568, 220, 480}}},                       // Trail sign: soft rising chime
    {Wood, .32f, {{1047, 1047, 0, 160}, {1397, 1397, 130, 300}}},                                             // Compass: two wooden taps
    {Reed, .24f, {{600, 1300, 0, 190}, {900, 2000, 200, 260}}},                                               // Racer: two gears up
    {Soft, .26f, {{880, 880, 0, 330}, {1109, 1109, 80, 350}, {1319, 1319, 160, 380}, {1661, 1661, 240, 460}}},  // Vice: dreamy chord
    {Bell, .26f, {{1175, 1175, 0, 300}, {1397, 1397, 120, 300}, {1760, 1760, 240, 480}}},                     // Fantasy: small harp
    {Wood, .32f, {{1568, 1568, 0, 90}, {1568, 1568, 100, 90}, {2093, 2093, 200, 220}}},                       // Blueprint: pencil taps
    {Beep, .22f, {{1200, 1200, 0, 60}, {1800, 1800, 80, 110}}},                                               // Terminal: old computer
    {Bell, .26f, {{2093, 2093, 0, 420}, {1568, 1568, 130, 420}, {2349, 2349, 260, 480}}},                     // Arctic: ice
    {Soft, .32f, {{700, 1050, 0, 340}, {1400, 1400, 260, 440}}},                                              // Red planet: radio sweep
    {Reed, .24f, {{587, 587, 0, 260}, {880, 880, 200, 280}, {1175, 1175, 400, 420}}},                         // Nordic: far horn
};
static_assert(sizeof kTune / sizeof *kTune == kTunes, "one tune for each theme");
static const Tune& pick(int t) { return kTune[t < 0 || t >= kTunes ? 0 : t]; }
int length(int tune) {
  int end = 0;
  for (auto& n : pick(tune).n) end = std::max(end, n.at + n.ms);
  return end * kRate / 1000;
}
static float wave(float cycles) { return sinf(2 * (float)M_PI * (cycles - floorf(cycles))); }
float sample(int tune, int i) {
  const Tune& u = pick(tune);
  float sum = 0;
  for (auto& n : u.n) {
    const float t = (float)i / kRate - n.at / 1000.f, len = n.ms / 1000.f;
    if (!n.ms || t < 0 || t >= len) continue;
    const float c = n.hz * t + (n.to - n.hz) * t * t / (2 * len), left = std::min(1.f, (len - t) / .03f), x = t / len;
    float v = wave(c), env = 1;
    switch (u.voice) {
      case Soft: v += .22f * wave(c * 2) * (1 - x); env = std::min(1.f, t / .008f) * expf(-4 * x); break;
      case Wood: v += .45f * wave(c * 4) * expf(-t / .015f); env = std::min(1.f, t / .002f) * expf(-6 * x); break;
      case Bell: v += .35f * wave(c * 2.76f) * expf(-7 * x); env = std::min(1.f, t / .003f) * expf(-4.5f * x); break;
      case Reed: v += .4f * wave(c * 2) + .2f * wave(c * 3); env = std::min(1.f, t / .04f) * (1 - .6f * x); break;
      case Beep: v += .3f * wave(c * 3); env = std::min(1.f, t / .003f); break;
    }
    sum += v * env * left;
  }
  return sum * u.level;
}
}  // namespace chime
