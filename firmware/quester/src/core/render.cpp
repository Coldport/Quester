#include "render.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <cstring>
#include "mvt.h"

namespace {
double geoCosLat(int z, uint32_t y) {
  double n = 3.14159265358979 * (1 - 2 * (y + 0.5) / (double)(1u << z));
  return 1.0 / std::cosh(n);  // cos(latitude) of the tile centre
}
struct Palette {
  uint32_t land, forest, scrub, grass, farmland, rock, sand, glacier, wetland, urban, park, water, waterLine, building,
      contour, contourMajor, cliff, road, roadMajor, roadCasing, trail, trailHalo, track, rail, boundary, empty, emptyLine;
};
// Day: printed topographic sheet. Night: the same sheet under a red-free dark lamp.
const Palette kDay = {0xF3EEDC, 0xC3D9A8, 0xD6E0B4, 0xE1E8C2, 0xEFE6C6, 0xDDD6C8, 0xF0E2B8, 0xE4F1F6, 0xCADFCB, 0xE4DACB,
                      0xD3E4B6, 0x8FC1DB, 0x4F98C2, 0xB8A48F, 0xC09468, 0x9C6A3C, 0x7A6A5C, 0xFFFFFF, 0xF6C766, 0x8A7B68,
                      0xC8321F, 0xFFFBEF, 0x8A5528, 0x5C5650, 0xA05FA0, 0xE9E2CC, 0xD9CFB2};
const Palette kNight = {0x141A15, 0x16291A, 0x1A2819, 0x1D2A1B, 0x23261A, 0x25262A, 0x2D2A1C, 0x24323B, 0x172B28, 0x2A2622,
                        0x18301D, 0x153A52, 0x2F7299, 0x4A4037, 0x4F3F2B, 0x7E6039, 0x6E645A, 0x7A766C, 0xB48B3A, 0x0A0E0B,
                        0xFF7A45, 0x0E130F, 0xC2894E, 0x8C8780, 0x7A4F7E, 0x0C100D, 0x18201A};

// Racer: neon roads on asphalt. Vice: pastel coast at sunset. Fantasy: ink on parchment.
const Palette kRacerMap = {0x0B0E16, 0x0E1A1C, 0x10191D, 0x111C1F, 0x14171F, 0x181B24, 0x1B1A20, 0x1C2836, 0x0D1D24, 0x151926,
                           0x0F2020, 0x06263D, 0x1590D0, 0x242B3D, 0x1E2A3C, 0x2C4059, 0x46506A, 0x7FE9FF, 0xFFE100, 0x03050A,
                           0xFF2D6F, 0x080A10, 0xFF8A1E, 0x6B7690, 0x7A3FF0, 0x07090E, 0x131826};
const Palette kViceMap = {0x3A2352, 0x2E4A63, 0x3B4468, 0x41496A, 0x553055, 0x54406A, 0xF2B48C, 0x8C86C0, 0x2C5468, 0x4B2A61,
                          0x2F5566, 0x138C9E, 0x5CF0E6, 0x6A3C7C, 0x6B4585, 0x9A5CA6, 0xB08AC4, 0xFFC2DF, 0xFF6FB5, 0x24123A,
                          0xFFD84D, 0x24123A, 0xFF9B54, 0xC9A6E0, 0xFF8AD0, 0x24163A, 0x33204C};
const Palette kFantasyMap = {0xEFE4C4, 0xDDD3A8, 0xE9E0BE, 0xECE2C0, 0xECE0BE, 0xE6DECA, 0xF3E8CA, 0xF6F1E2, 0xE4E0CC, 0xEBDDC2,
                             0xD6D0A6, 0xC9D3CB, 0x2E4652, 0xC8AE80, 0xB9A27A, 0x8E7450, 0x2A1C12, 0xFAF3DC, 0xA8301E, 0x24170C,
                             0xB0281A, 0xF3EAD0, 0x4A3420, 0x2A1C12, 0xB0281A, 0xE2D5B0, 0xCFBF94};
// Blueprint: drafting paper. Terminal: green phosphor. Arctic: snow and ice. Red planet: rust and dust.
const Palette kBlueprintMap = {0x12408A, 0x16498F, 0x144589, 0x15478C, 0x13438B, 0x1B4A92, 0x1E5096, 0x2A5EA6, 0x144C94, 0x123C82,
                               0x17508F, 0x0B2C66, 0x9CC8F5, 0x1D539F, 0x4E82C4, 0x8FB6E6, 0xC9E0FA, 0x12408A, 0x2E6BBB, 0xE6F1FF,
                               0xFFD866, 0x0E3474, 0xBCD8F7, 0xA7C7EE, 0xFF9E7A, 0x0D3270, 0x1D4F97};
const Palette kTerminalMap = {0x04100A, 0x082414, 0x061A0F, 0x061C10, 0x05160D, 0x0A1A12, 0x0C1C10, 0x0F2A1C, 0x06221A, 0x05130C,
                              0x082A18, 0x003A30, 0x1FD6A0, 0x0B2E1A, 0x0F4A28, 0x1C7A42, 0x2FA35C, 0x1E9E4E, 0x5CFF8A, 0x020805,
                              0xFFC04A, 0x020805, 0x2FD06A, 0x2A8A50, 0x9CFF5C, 0x020805, 0x0A2A16};
const Palette kArcticMap = {0xF2F6FA, 0xB4D0D6, 0xE4EEF2, 0xE9F1F4, 0xEEF2F5, 0xD3DAE3, 0xE9EBEA, 0xFFFFFF, 0xD9EEF6, 0xE3E9F0,
                            0xC4DCDA, 0x7FB4D6, 0x3E7FB0, 0xA0AEC4, 0x9DB8CE, 0x6D92B2, 0x56708A, 0xFFFFFF, 0x4F8FC9, 0x6F8AA6,
                            0xD8432F, 0xFFFFFF, 0x5A6F86, 0x4A5A6E, 0x8A5FB0, 0xDCE6EE, 0xC4D3DF};
const Palette kMarsMap = {0x7A3B24, 0x6A3E2C, 0x734026, 0x7A4428, 0x804428, 0x6E3A2C, 0x96532E, 0xC8A090, 0x5E3A34, 0x70341F,
                          0x6C4228, 0x2B4A5C, 0x6FB4C8, 0x9C5A38, 0x9A5A38, 0xC07A4C, 0x2E140C, 0xE8B68A, 0xFFD9A0, 0x3A180E,
                          0x7CF0E0, 0x3A180E, 0xF0C090, 0xD0A088, 0xFFB0D0, 0x4A2214, 0x5E2E1C};
// Nordic: tundra and snow under a grey sky.
const Palette kNordicMap = {0x4A514E, 0x24322C, 0x525748, 0x565C4F, 0x5E5D4B, 0x5A5F62, 0x6A6558, 0xA9B3BA, 0x42524F, 0x545554,
                            0x2C3C32, 0x1C3A52, 0x7FA3B5, 0x77756D, 0x6C7472, 0x99A19D, 0x151A1C, 0xB9B4A4, 0xE6DEC4, 0x1A1E20,
                            0xF0C75E, 0x1A1E20, 0xCFC6AC, 0x9AA0A2, 0xD0705E, 0x24292B, 0x343B3D};

const Palette& pick(const RenderOptions& o) {
  switch (o.style) {
    case kRacer: return kRacerMap;
    case kVice: return kViceMap;
    case kFantasy: return kFantasyMap;
    case kBlueprint: return kBlueprintMap;
    case kTerminal: return kTerminalMap;
    case kArctic: return kArcticMap;
    case kMars: return kMarsMap;
    case kNordic: return kNordicMap;
    default: return o.night ? kNight : kDay;
  }
}

enum RoadClass : uint8_t { kSkip, kFoot, kTrail, kFerrata, kTrack, kMinor, kMajor, kHighway, kRail, kLift };

RoadClass roadClass(std::string_view kind, std::string_view d) {
  if (kind == "path") {
    if (d == "sidewalk" || d == "crossing") return kSkip;  // they run beside every city street
    if (d == "track") return kTrack;
    if (d == "path" || d == "bridleway") return kTrail;
    if (d == "footway" || d == "steps" || d == "cycleway" || d == "pedestrian") return kFoot;
    if (d == "driveway" || d == "service") return kMinor;
    return kTrail;
  }
  if (d == "via_ferrata") return kFerrata;
  if (kind == "minor_road") return kMinor;
  if (kind == "major_road") return kMajor;
  if (kind == "highway") return kHighway;
  if (kind == "rail") return kRail;
  if (kind == "aerialway") return kLift;
  return kSkip;
}

void copyText(char* dst, size_t cap, std::string_view s) {
  size_t n = std::min(s.size(), cap - 1);
  while (n && n < s.size() && ((uint8_t)s[n] & 0xC0) == 0x80) n--;  // do not split UTF-8
  memcpy(dst, s.data(), n);
  dst[n] = 0;
  for (char* p; (p = strstr(dst, "\xE2\x80\x93")) || (p = strstr(dst, "\xE2\x80\x94"));) { *p = '-'; memmove(p + 1, p + 3, strlen(p + 3) + 1); }  // long dashes are not in the fonts
}
}  // namespace

void TileRenderer::terrain(dem::Provider& dp, int z, uint32_t x, uint32_t y, const RenderOptions& o, uint16_t* px,
                           std::vector<Label>& labels) {
  constexpr int kStep = 8, G = 256 / kStep + 3;  // grid with a one-cell border
  static_assert(G == kGrid, "grid size");
  auto& h = h_;
  const double s = std::ldexp((double)dem::kSize / 256.0, dem::kZoom - z);  // DEM pixels per screen pixel
  int valid = 0;
  float lo = 1e9f, hi = -1e9f;
  for (int j = 0; j < G; j++)
    for (int i = 0; i < G; i++) {
      float v = dem::sample(dp, (x * 256.0 + (i - 1) * kStep) * s, (y * 256.0 + (j - 1) * kStep) * s);
      h[j][i] = v;
      if (v > -9000) { valid++; lo = std::min(lo, v); hi = std::max(hi, v); }
    }
  heights_ = valid == G * G;
  if (valid < G * G / 2) return;
  const Palette& pal = pick(o);
  const bool night = darkMap(o);

  if (o.relief) {
    double n = geoCosLat(z, y);
    float cell = (float)(40075016.686 * n / (256.0 * (double)(1u << z))) * kStep;
    auto& sh = shade_;
    float exag = z <= 12 ? 1.8f : z == 13 ? 1.6f : 1.4f;
    for (int j = 1; j < G - 1; j++)
      for (int i = 1; i < G - 1; i++) {
        float v = 0;
        if (h[j][i - 1] > -9000 && h[j][i + 1] > -9000 && h[j - 1][i] > -9000 && h[j + 1][i] > -9000) {
          float gx = (h[j][i + 1] - h[j][i - 1]) / (2 * cell) * exag, gy = (h[j + 1][i] - h[j - 1][i]) / (2 * cell) * exag;
          // Light from the north-west at 45 degrees; flat ground is neutral.
          v = (0.5f * gx + 0.5f * gy + 0.7071f) / std::sqrt(1 + gx * gx + gy * gy) - 0.7071f;
        }
        sh[j - 1][i - 1] = v;
      }
    const uint16_t dark = rgb565(night ? 0x000000 : o.style == kFantasy ? 0x4A3420 : 0x3B3A55), light = rgb565(o.style == kVice ? 0xFF9AD0 : o.style == kMars ? 0xE09A66 : o.style == kBlueprint ? 0x7FB0F0 : o.style == kNordic ? 0xDDE5EA : night ? 0x6E7F73 : 0xFFFFFF);
    const float kd = night ? 30.f : o.style == kFantasy ? 13.f : 24.f, kl = night ? 16.f : 40.f;
    for (int cy = 0; cy < 256 / kStep; cy++)
      for (int cx = 0; cx < 256 / kStep; cx++) {
        float a = sh[cy][cx], b = sh[cy][cx + 1], c = sh[cy + 1][cx], d = sh[cy + 1][cx + 1];
        for (int v = 0; v < kStep; v++) {
          float t = (v + 0.5f) / kStep, l = a + (c - a) * t, r = b + (d - b) * t, inc = (r - l) / kStep, q = l + inc * 0.5f;
          uint16_t* row = px + (cy * kStep + v) * 256 + cx * kStep;
          for (int u = 0; u < kStep; u++, q += inc) {
            if (q < 0) { int k = (int)(-q * kd + 0.5f); if (k) row[u] = mix565(row[u], dark, std::min(k, 20)); }
            else { int k = (int)(q * kl + 0.5f); if (k) row[u] = mix565(row[u], light, std::min(k, 16)); }
          }
        }
      }
  }

  if (!o.contours || z < 12) return;
  const float unit = o.imperial ? 0.3048f : 1.f;
  float step = o.imperial ? (z <= 12 ? 500 : z == 13 ? 200 : z == 14 ? 100 : 40) : (z <= 12 ? 100 : z == 13 ? 50 : 20);
  if (!o.imperial && z >= 16 && hi - lo < 120) step = 10;
  const int every = 5;
  for (int pass = 0; pass < 2; pass++) {
    ras_.reset();
    float bestD = 1e9f;
    Label lab{};
    for (int k = (int)std::floor(lo / unit / step); k <= (int)std::ceil(hi / unit / step); k++) {
      if ((k % every == 0) != (pass == 1)) continue;
      float lv = k * step * unit + 0.01f;
      for (int j = 1; j < G - 2; j++)
        for (int i = 1; i < G - 2; i++) {
          float a = h[j][i], b = h[j][i + 1], c = h[j + 1][i + 1], d = h[j + 1][i];
          int m = (a > lv) | (b > lv) << 1 | (c > lv) << 2 | (d > lv) << 3;
          if (m == 0 || m == 15 || std::min(std::min(a, b), std::min(c, d)) < -9000) continue;
          float X = (float)((i - 1) * kStep), Y = (float)((j - 1) * kStep);
          Pt e[4] = {{X + kStep * (lv - a) / (b - a), Y}, {X + kStep, Y + kStep * (lv - b) / (c - b)},
                     {X + kStep * (lv - d) / (c - d), Y + kStep}, {X, Y + kStep * (lv - a) / (d - a)}};
          static const int8_t seg[16][4] = {{-1}, {3, 0, -1}, {0, 1, -1}, {3, 1, -1}, {1, 2, -1}, {3, 0, 1, 2}, {0, 2, -1}, {3, 2, -1},
                                            {2, 3, -1}, {2, 0, -1}, {0, 1, 2, 3}, {2, 1, -1}, {1, 3, -1}, {1, 0, -1}, {0, 3, -1}, {-1}};
          const int8_t* q = seg[m];
          ras_.segment(e[q[0]], e[q[1]], pass ? 1.9f : 1.1f, false);
          if (m == 5 || m == 10) ras_.segment(e[q[2]], e[q[3]], pass ? 1.9f : 1.1f, false);
          if (pass) {
            float dx = X - 124, dy = Y - 90, dist = dx * dx + dy * dy;
            if (dist < bestD) { bestD = dist; lab.x = e[q[0]].x; lab.y = e[q[0]].y; snprintf(lab.text, sizeof lab.text, "%d", (int)(k * step)); }
          }
        }
    }
    ras_.fill(rgb565(pass ? pal.contourMajor : pal.contour), (pass ? 0.85f : 0.6f) * (o.style == kTopo ? 1.f : 0.5f));
    if (pass && bestD < 90 * 90 && z >= 14) { lab.kind = LabelKind::Contour; lab.prio = 200; labels.push_back(lab); }
  }
}

static uint16_t showBit(LabelKind k) {
  switch (k) {
    case LabelKind::Peak: return kShowPeaks;
    case LabelKind::Town: case LabelKind::Place: return kShowPlaces;
    case LabelKind::Water: return kShowWaterNames;
    case LabelKind::Hut: case LabelKind::Camp: return kShowCamps;
    case LabelKind::Spring: return kShowWaterPoints;
    case LabelKind::View: case LabelKind::Waterfall: return kShowViews;
    case LabelKind::Parking: return kShowParking;
    case LabelKind::Station: return kShowStations;
    case LabelKind::Toilet: case LabelKind::Picnic: return kShowToilets;
    case LabelKind::Trail: case LabelKind::Street: return kShowStreetNames;
    default: return 0;
  }
}
// Hand-drawn symbols. Each stays inside its own 32-pixel cell, so neighbouring tiles never cut one in half.
void TileRenderer::decorate(int z, uint32_t x, uint32_t y, const RenderOptions& o, uint16_t* px) {
  const Palette& P = pick(o);
  if (o.style == kBlueprint) {  // drafting grid
    const uint16_t fine = rgb565(0x5F97DC), bold = rgb565(0xA9CDF7);
    for (int v = 0; v < 256; v++) for (int u = 0; u < 256; u++) if (!(u & 31) || !(v & 31)) { uint16_t& q = px[v * 256 + u]; q = mix565(q, (u & 127) && (v & 127) ? fine : bold, 7); }
  }
  if (o.style == kTerminal)  // scan lines
    for (int v = 0; v < 256; v += 4) for (int u = 0; u < 256; u++) { uint16_t& q = px[v * 256 + u]; q = mix565(q, rgb565(0x3CE07A), 3); }
  if (o.style != kFantasy && o.style != kVice && o.style != kArctic && o.style != kMars && o.style != kNordic) return;
  const uint16_t land = rgb565(P.land);
  const uint16_t forest = rgb565(P.forest), park = rgb565(P.park), water = rgb565(P.water), house = rgb565(o.style == kFantasy ? 0xF0DFC0 : P.building);
  auto poly = [&](std::initializer_list<Pt> p, uint32_t c, float op = 1.f) { ras_.reset(); ras_.contour(p.begin(), p.size()); ras_.fill(rgb565(c), op); };
  auto line = [&](std::initializer_list<Pt> p, float w, uint32_t c, float op = 1.f) { ras_.reset(); ras_.polyline(p.begin(), p.size(), w); ras_.fill(rgb565(c), op); };
  auto blob = [&](float cx, float cy, float r, uint32_t c) {
    Pt p[10];
    for (int i = 0; i < 10; i++) { float a = i * 0.6283f, q = r * (i & 1 ? 0.9f : 1.08f); p[i] = {cx + q * std::cos(a), cy + q * std::sin(a)}; }
    ras_.reset(); ras_.contour(p, 10); ras_.fill(rgb565(c));
  };
  auto near = [](uint16_t a, uint16_t b) { return std::abs((a >> 11) - (b >> 11)) + std::abs((a >> 5 & 63) - (b >> 5 & 63)) / 2 + std::abs((a & 31) - (b & 31)) <= 5; };
  constexpr int C = 32;
  const uint32_t ink = o.style == kNordic ? 0x0E1416 : o.style == kArctic ? 0x3E6076 : 0x24170C;
  for (int cy = 0; cy < 256 / C; cy++) for (int cx = 0; cx < 256 / C; cx++) {
    uint32_t h = (x * 8 + cx) * 73856093u ^ (y * 8 + cy) * 19349663u;
    h ^= h >> 13; h *= 0x5bd1e995; h ^= h >> 15;
    const float X = cx * C + 12 + (h & 7), Y = cy * C + 13 + (h >> 3 & 7);
    auto at = [&](int dx, int dy) { return px[std::clamp((int)Y + dy, 0, 255) * 256 + std::clamp((int)X + dx, 0, 255)]; };
    int nw = 0, nf = 0, np = 0, nh = 0, nl = 0;
    for (auto& q : {Pt{0, 0}, Pt{-8, 0}, Pt{8, 0}, Pt{0, -7}, Pt{0, 7}}) {
      uint16_t v = at((int)q.x, (int)q.y);
      nw += near(v, water); nf += near(v, forest); np += near(v, park); nh += v == house; nl += near(v, land);
    }
    if (nw == 5) {
      if (h >> 8 & 1) continue;
      if (o.style == kMars) continue;
      if (o.style == kFantasy) {
        for (int r = 0; r < 2; r++) line({{X - 9 + r * 4, Y + r * 5}, {X - 6 + r * 4, Y - 3 + r * 5}, {X - 3 + r * 4, Y + r * 5}, {X + r * 4, Y - 3 + r * 5}, {X + 3 + r * 4, Y + r * 5}}, 1.2f, P.waterLine, 0.75f);
      } else line({{X - 7, Y}, {X + 7, Y}}, 1.6f, P.waterLine, 0.45f);
      continue;
    }
    if (o.style == kMars) {  // a few faint craters on open ground
      if (nl == 5 && h % 7 == 0) {
        const float r = 5.f + (h >> 10 & 3);
        Pt a[13], b[7];
        for (int i = 0; i < 13; i++) a[i] = {X + 1 + r * std::cos(i * .5236f), Y + r * .8f * std::sin(i * .5236f)};
        for (int i = 0; i < 7; i++) b[i] = {X + 1 + r * std::cos(3.1416f + i * .5236f), Y + r * .8f * std::sin(3.1416f + i * .5236f)};
        ras_.reset(); ras_.contour(a, 12); ras_.fill(rgb565(0x4A2012), 0.35f);
        ras_.reset(); ras_.polyline(a, 13, 1.4f); ras_.fill(rgb565(0xC87E50), 0.5f);
        ras_.reset(); ras_.polyline(b, 7, 1.8f); ras_.fill(rgb565(0x2E140C), 0.55f);
      }
      continue;
    }
    if ((o.style == kFantasy || o.style == kNordic) && heights_ && z >= 11) {  // steep ground becomes a drawn mountain
      int gi = 1 + (cx * C + 16) / 8, gj = 1 + (cy * C + 16) / 8;
      float lo = 1e9f, hi = -1e9f;
      for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++) { float v = h_[gj + j][gi + i]; lo = std::min(lo, v); hi = std::max(hi, v); }
      const float across = 4 * 8 * (float)(40075016.686 * geoCosLat(z, y) / (256.0 * (double)(1u << z)));
      const float steep = (hi - lo) / across;
      if (lo > -9000 && steep > 0.32f && ((cx + cy) & 1) && (h >> 12 & 3)) {
        float s = std::min(1.f, 0.55f + steep * 0.35f + (h >> 14 & 3) * 0.08f), w = 12 * s, t = 23 * s, bx = cx * C + 13.f + (h >> 16 & 7), by = cy * C + 25.f + (h >> 19 & 3);
        // Pen and ink: a blank face to the west, strokes running down the shaded side.
        const Pt top{bx, by - t}, sh{bx + w * .4f, by - t * .6f}, foot{bx + w, by};
        if (o.style == kNordic) {  // rock with snow on top
          poly({{bx - w, by}, {bx - w * .35f, by - t * .72f}, top, sh, foot}, 0x6B7478);
          poly({top, sh, foot, {bx + w * .1f, by}, {bx + w * .15f, by - t * .5f}}, 0x2F383C);
          poly({{bx - w * .5f, by - t * .55f}, {bx - w * .35f, by - t * .72f}, top, sh, {bx + w * .52f, by - t * .44f}, {bx + w * .2f, by - t * .56f}, {bx, by - t * .4f}, {bx - w * .22f, by - t * .6f}}, 0xE6ECEF);
          line({{bx - w, by}, {bx - w * .35f, by - t * .72f}, top, sh, foot}, 1.2f, ink);
          continue;
        }
        poly({{bx - w, by}, {bx - w * .35f, by - t * .72f}, top, sh, foot}, 0xF5ECD2);
        for (int k = 0; k < 5; k++) {
          const float q = (k + .5f) / 5, ax = q < .5f ? top.x + (sh.x - top.x) * q * 2 : sh.x + (foot.x - sh.x) * (q * 2 - 1), ay = q < .5f ? top.y + (sh.y - top.y) * q * 2 : sh.y + (foot.y - sh.y) * (q * 2 - 1);
          line({{ax, ay}, {ax - w * .28f, std::min(by, ay + t * .5f * (1 - q * .5f))}}, 1.1f, ink, .85f);
        }
        line({top, {bx - w * .08f, by - t * .62f}, {bx + w * .1f, by - t * .35f}}, 1.1f, ink, .8f);
        line({{bx - w, by}, {bx - w * .35f, by - t * .72f}, top, sh, foot}, 1.6f, ink);
        continue;
      }
    }
    if (heights_ && h_[1 + (cy * C + 16) / 8][1 + (cx * C + 16) / 8] > 2400) continue;  // above any forest: shaded ground can look like one
    if (nf >= 4 || (np >= 4 && (h >> 9 & 1))) {
      if (o.style != kVice) {  // inked woods, or firs under snow
        const uint32_t leaf = o.style == kNordic ? 0x5F7A6A : o.style == kArctic ? 0xFFFFFF : 0xE6DDB4;
        for (int k = 0; k < (nf >= 4 ? 2 : 1); k++) {
          float tx = X + (k ? 7 : -3), ty = Y + (k ? 5 : 0);
          line({{tx, ty + 2}, {tx, ty + 8}}, 1.6f, ink);
          if (o.style == kArctic || o.style == kNordic || (h >> (10 + k) & 1)) { poly({{tx, ty - 9}, {tx + 6, ty + 4}, {tx - 6, ty + 4}}, ink); poly({{tx, ty - 6.5f}, {tx + 4, ty + 2.8f}, {tx - 4, ty + 2.8f}}, leaf); line({{tx + 1.5f, ty - 3}, {tx + 3.2f, ty + 2}}, 1.1f, ink, .7f); }
          else { blob(tx, ty - 2, 6, ink); blob(tx, ty - 2, 4.7f, leaf); line({{tx + .5f, ty + 1}, {tx + 2.6f, ty - .5f}, {tx + 2.8f, ty - 3}}, 1.2f, ink, .75f); }
        }
      } else {
        const float top = Y - 5, lean = (h >> 10 & 1) ? 2.5f : -2.5f, tx = X + lean;
        line({{X, Y + 10}, {X + lean * .3f, Y + 3}, {tx, top}}, 2.f, 0xC98A6A);
        for (auto& q : {Pt{-8, 1}, Pt{-6, -5}, Pt{0, -7}, Pt{6, -5}, Pt{8, 1}}) line({{tx, top}, {tx + q.x * .6f, top + q.y - 1.5f}, {tx + q.x, top + q.y + 2}}, 1.9f, 0x3FD6A0);
      }
      continue;
    }
    if (o.style == kFantasy && z <= 15 && nh >= 1 && (h >> 12 & 3)) {
      float bx = X, by = Y + 6;
      poly({{bx - 6, by}, {bx - 6, by - 7}, {bx + 6, by - 7}, {bx + 6, by}}, 0xF5ECD2);
      poly({{bx - 8, by - 6}, {bx, by - 14}, {bx + 8, by - 6}}, (h >> 11 & 1) ? 0xB0281A : 0x5A4028);
      line({{bx - 6, by - 6}, {bx - 6, by}, {bx + 6, by}, {bx + 6, by - 6}}, 1.2f, ink);
      line({{bx - 8, by - 6}, {bx, by - 14}, {bx + 8, by - 6}, {bx - 8, by - 6}}, 1.2f, ink);
      line({{bx, by}, {bx, by - 4}}, 2.2f, ink);
    }
  }
}

bool TileRenderer::render(TileProvider& tp, dem::Provider& dp, int z, uint32_t x, uint32_t y, const RenderOptions& o,
                          uint16_t* px, std::vector<Label>& labels) {
  const Palette& P = pick(o);
  auto show = [&](uint16_t bit) { return !(o.hide & bit); };
  heights_ = false;
  labels.clear();
  ras_.target(px);
  int dz = 0;
  auto data = tp.tile(z, x, y, dz);
  if (!data) {
    ras_.clear(rgb565(P.empty));
    uint16_t c = rgb565(P.emptyLine);
    for (int i = 0; i < 256 * 256; i++) if ((((i & 255) + (i >> 8)) & 31) < 2) px[i] = c;
    return false;
  }
  ras_.clear(rgb565(P.land));
  std::vector<mvt::Layer> layers;
  mvt::parseTile(data->data(), data->size(), layers);
  auto layer = [&](const char* n) -> const mvt::Layer* {
    for (auto& l : layers) if (l.name == n) return &l;
    return nullptr;
  };
  const uint32_t sub = 1u << dz;
  const float ox = (float)(x & (sub - 1)) * 256.f, oy = (float)(y & (sub - 1)) * 256.f;
  auto geometry = [&](const mvt::Layer& l, const mvt::Feature& f) {
    pts_.clear();
    parts_.clear();
    const float k = 256.f * sub / l.extent;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    auto add = [&](int px_, int py_) {
      Pt p{px_ * k - ox, py_ * k - oy};
      x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
      pts_.push_back(p);
    };
    mvt::eachCommand(f.geom, [&](int a, int b) { parts_.push_back((uint32_t)pts_.size()); add(a, b); }, add, [] {});
    parts_.push_back((uint32_t)pts_.size());
    return x1 >= -12 && y1 >= -12 && x0 <= 268 && y0 <= 268;
  };
  auto eachPart = [&](auto fn) {
    for (size_t i = 0; i + 1 < parts_.size(); i++) if (parts_[i + 1] > parts_[i]) fn(&pts_[parts_[i]], parts_[i + 1] - parts_[i]);
  };
  auto fillPoly = [&](uint32_t c, float op = 1.f) {
    ras_.reset();
    eachPart([&](const Pt* p, size_t n) { ras_.contour(p, n); });
    ras_.fill(rgb565(c), op);
  };
  auto stroke = [&](uint32_t c, float w, float on = 0, float off = 0, float op = 1.f) {
    ras_.reset();
    eachPart([&](const Pt* p, size_t n) { on > 0 ? ras_.dashed(p, n, w, on, off) : ras_.polyline(p, n, w); });
    ras_.fill(rgb565(c), op);
  };
  auto text = [](const mvt::Value* v) { return v ? v->s : std::string_view(); };

  // Ground cover
  const mvt::Layer* earth = layer("earth");
  auto cover = [&](const mvt::Layer* l) {
    if (!l) return;
    int kk = l->key("kind");
    mvt::eachFeature(*l, [&](const mvt::Feature& f) {
      if (f.type != 3) return;
      auto k = text(f.get(*l, kk));
      uint32_t c = 0;
      if (k == "forest" || k == "wood") c = P.forest;
      else if (k == "scrub" || k == "heath") c = P.scrub;
      else if (k == "grass" || k == "grassland" || k == "meadow" || k == "village_green") c = P.grass;
      else if (k == "farmland" || k == "orchard" || k == "vineyard" || k == "farmyard" || k == "allotments") c = P.farmland;
      else if (k == "bare_rock" || k == "scree" || k == "barren" || k == "quarry") c = P.rock;
      else if (k == "sand" || k == "beach") c = P.sand;
      else if (k == "glacier") c = P.glacier;
      else if (k == "wetland") c = P.wetland;
      else if (k == "residential" || k == "urban_area" || k == "commercial" || k == "industrial" || k == "school" || k == "retail") c = P.urban;
      else if (k == "park" || k == "nature_reserve" || k == "golf_course" || k == "cemetery" || k == "recreation_ground") c = P.park;
      if (!c || !geometry(*l, f)) return;
      fillPoly(c, c == P.park && o.style == kTopo ? 0.5f : 1.f);  // parks overlap other cover
    });
  };
  if (show(kShowNature)) { cover(layer("landcover")); cover(layer("landuse")); }

  const mvt::Layer* water = layer("water");
  if (water) {
    int kk = water->key("kind"), nk = water->key("name");
    mvt::eachFeature(*water, [&](const mvt::Feature& f) {
      if (f.type == 1 || !geometry(*water, f)) return;
      if (f.type == 3) {
        if (o.style == kFantasy) { stroke(P.waterLine, 14.f, 0, 0, 0.16f); stroke(P.land, 11.5f); stroke(P.waterLine, 8.f, 0, 0, 0.3f); stroke(P.land, 5.5f); }  // inked shore
        if (o.style == kRacer) stroke(P.waterLine, 6.f, 0, 0, 0.3f);
        fillPoly(P.water);
        stroke(P.waterLine, o.style == kTopo ? 1.1f : 1.7f, 0, 0, o.style == kTopo ? 0.7f : 0.95f);
        return;
      }
      auto k = text(f.get(*water, kk));
      stroke(P.waterLine, k == "river" ? (z >= 14 ? 3.2f : 2.2f) : z >= 15 ? 1.9f : 1.3f);
    });
    mvt::eachFeature(*water, [&](const mvt::Feature& f) {
      auto nm = text(f.get(*water, nk));
      if (nm.empty() || f.type != 1 || !geometry(*water, f)) return;
      Label l{pts_[0].x, pts_[0].y, LabelKind::Water, 45, {}};
      if (l.x < 0 || l.y < 0 || l.x >= 256 || l.y >= 256) return;
      copyText(l.text, sizeof l.text, nm);
      labels.push_back(l);
    });
  }

  if (z >= 11 && (o.relief || o.contours)) terrain(dp, z, x, y, o, px, labels);

  if (earth && z >= 13) {
    int kk = earth->key("kind");
    mvt::eachFeature(*earth, [&](const mvt::Feature& f) {
      if (f.type == 2 && text(f.get(*earth, kk)) == "cliff" && geometry(*earth, f)) stroke(P.cliff, 2.2f, 3.f, 2.f, 0.8f);
    });
  }
  if (const mvt::Layer* b = z >= 14 && show(kShowBuildings) ? layer("buildings") : nullptr)
    mvt::eachFeature(*b, [&](const mvt::Feature& f) {
      if (f.type != 3 || !geometry(*b, f)) return;
      if (o.style == kVice) {  // raised blocks
        const float lift = z >= 16 ? 4.f : z == 15 ? 2.5f : 1.5f;
        for (auto& p : pts_) { p.x += lift * .5f; p.y += lift * .5f; }
        fillPoly(0x1C0D30, 0.75f);
        for (auto& p : pts_) { p.x -= lift; p.y -= lift; }
        fillPoly(P.building);
        if (z >= 15) stroke(0xB06AC0, 0.9f, 0, 0, 0.7f);
      } else if (o.style == kBlueprint || o.style == kTerminal) {  // outlines
        fillPoly(P.building, 0.7f);
        if (z >= 15) stroke(o.style == kBlueprint ? 0xBFDBFA : 0x2FBF68, 1.f, 0, 0, 0.75f);
      } else if (o.style == kRacer) {
        if (z >= 16) { fillPoly(P.building, 0.5f); stroke(0x2F5F9A, 1.f, 0, 0, 0.8f); }  // wireframe city
        else fillPoly(P.building, 0.6f);
      } else {
        fillPoly(o.style == kFantasy && z <= 15 ? 0xF0DFC0 : P.building);  // faint: the drawn houses stand for the blocks
        if (o.style == kFantasy && z >= 16) stroke(0x24170C, 1.2f);
      }
    });
  decorate(z, x, y, o, px);

  if (const mvt::Layer* b = show(kShowBorders) ? layer("boundaries") : nullptr) {
    int kk = b->key("kind");
    mvt::eachFeature(*b, [&](const mvt::Feature& f) {
      auto k = text(f.get(*b, kk));
      if (f.type == 2 && (k == "country" || k == "region") && geometry(*b, f)) stroke(P.boundary, k == "country" ? 2.4f : 1.6f, 9, 4, 0.7f);
    });
  }

  if (const mvt::Layer* r = layer("roads")) {
    int kk = r->key("kind"), kd = r->key("kind_detail"), nk = r->key("name"), rk = r->key("ref"), tk = r->key("is_tunnel");
    const float s = z <= 12 ? 0.55f : z == 13 ? 0.75f : z == 14 ? 0.9f : z == 15 ? 1.f : z == 16 ? 1.25f : 1.6f;
    // 0: road casings, 1: road fills, 2: rail and lifts, 3: tracks and footways, 4: trails on top.
    for (int pass = 0; pass < 5; pass++)
      mvt::eachFeature(*r, [&](const mvt::Feature& f) {
        if (f.type != 2) return;
        RoadClass c = roadClass(text(f.get(*r, kk)), text(f.get(*r, kd)));
        bool road = c == kMinor || c == kMajor || c == kHighway;
        int want = road ? pass : c == kRail || c == kLift ? 2 : c == kTrack || c == kFoot ? 3 : 4;
        if ((c == kMinor && !show(kShowSideStreets)) || ((c == kRail || c == kLift) && !show(kShowRail)) || ((c == kFoot || c == kTrail || c == kTrack || c == kFerrata) && !show(kShowPaths))) return;
        if (c == kSkip || want != pass || (road && pass > 1)) return;
        const mvt::Value* tv = tk >= 0 ? f.get(*r, tk) : nullptr;
        bool tunnel = tv && tv->n > 0;
        if (tunnel && !road && c != kRail) return;
        if (!geometry(*r, f)) return;
        float w = (c == kHighway ? 6.f : c == kMajor ? 4.8f : 3.2f) * s;
        float op = tunnel ? 0.35f : 1.f;
        switch (c) {
          case kMinor: case kMajor: case kHighway:
            if (o.style == kRacer) {  // light trails: a glow, then a bright core
              uint32_t glow = c == kMinor ? 0x1FA8D8 : c == kMajor ? 0xFF9A00 : 0xFF3D00;
              if (pass == 0) { if (c != kMinor) stroke(glow, w + 9.f, 0, 0, 0.16f * op); stroke(glow, w + (c == kMinor ? 1.f : 4.f), 0, 0, 0.32f * op); }
              else { stroke(c == kMinor ? 0x3FA9C9 : P.roadMajor, c == kMinor ? w * .5f : w * .8f, 0, 0, op); if (c != kMinor) stroke(0xFFFFFF, w * .25f, 0, 0, 0.9f * op); }
            } else if (o.style == kVice) {  // chunky game-map roads
              const float wide = w * (c == kMinor ? 1.35f : 1.5f);
              if (pass == 0) stroke(P.roadCasing, wide + 3.f, 0, 0, op);
              else { stroke(c == kMinor ? 0xC9A3D6 : P.roadMajor, wide, 0, 0, op); if (c != kMinor && z >= 14) stroke(0xFFE9F5, 1.1f, 7.f, 6.f, 0.9f); }
            } else if (o.style == kFantasy) {  // ink: footways between houses, double lines for the king's roads
              if (c == kMinor) { if (pass) stroke(0x4A3420, 1.6f * s, 5.f, 2.6f, op); }
              else if (pass == 0) stroke(P.roadCasing, w + 2.2f, 0, 0, op);
              else { stroke(c == kHighway ? P.roadMajor : P.road, w * .85f, 0, 0, op); if (c == kHighway) stroke(P.roadCasing, 1.2f, 4.f, 4.f, op); }
            } else if (pass == 0) stroke(P.roadCasing, w + 1.6f, 0, 0, op);
            else stroke(c == kMinor ? P.road : P.roadMajor, w, 0, 0, op);
            if (pass == 1 && z >= 15 && !tunnel && pts_.size() > 1) {
              auto nm = text(f.get(*r, nk));
              Pt m{0, 0};
              float best = 0;
              for (size_t i = 1; i < pts_.size(); i++) { float d = std::hypot(pts_[i].x - pts_[i - 1].x, pts_[i].y - pts_[i - 1].y); if (d > best) { best = d; m = {(pts_[i].x + pts_[i - 1].x) / 2, (pts_[i].y + pts_[i - 1].y) / 2}; } }
              if (nm.empty() || best < 24 || m.x < 0 || m.y < 0 || m.x >= 256 || m.y >= 256) return;
              for (auto& l : labels) if (l.kind == LabelKind::Street && nm.substr(0, 39) == l.text) return;
              Label l{m.x, m.y, LabelKind::Street, (uint8_t)(c == kMinor ? 90 : 48), {}};
              copyText(l.text, sizeof l.text, nm);
              labels.push_back(l);
            }
            break;
          case kRail: stroke(P.rail, 2.f * s, 0, 0, op); if (!tunnel) stroke(P.rail, 5.f * s, 1.5f, 7.f, 1.f); break;
          case kLift: stroke(P.rail, 1.2f); stroke(P.rail, 4.5f, 2.f, 14.f); break;
          case kFoot: stroke(P.trailHalo, 3.2f * s, 0, 0, 0.7f); stroke(P.track, 1.6f * s, 3.f, 2.5f); break;
          case kTrack: stroke(P.trailHalo, 4.2f * s, 0, 0, 0.7f); stroke(P.track, 2.3f * s, 9.f, 3.f); break;
          case kFerrata: stroke(P.trailHalo, 5.f * s, 0, 0, 0.9f); stroke(P.trail, 2.6f * s, 2.6f, 3.2f); break;
          case kTrail: if (o.style == kFantasy) { stroke(P.trail, 3.2f * s, 7.f, 6.f); break; } [[fallthrough]];  // treasure-map dashes
          default: stroke(P.trailHalo, 5.f * s, 0, 0, 0.8f); stroke(P.trail, 2.6f * s, 7.f, 3.f); break;
        }
        if (pass == 4 && z >= 14) {
          auto nm = text(f.get(*r, nk));
          if (nm.empty()) nm = text(f.get(*r, rk));
          if (nm.empty() || pts_.size() < 2) return;
          const Pt& m = pts_[pts_.size() / 2];
          if (m.x < 0 || m.y < 0 || m.x >= 256 || m.y >= 256) return;
          for (auto& l : labels) if (l.kind == LabelKind::Trail && nm.substr(0, 39) == l.text) return;
          Label l{m.x, m.y, LabelKind::Trail, 60, {}};
          copyText(l.text, sizeof l.text, nm);
          labels.push_back(l);
        }
      });
  }

  if (const mvt::Layer* p = layer("pois")) {
    int kk = p->key("kind"), nk = p->key("name"), ek = p->key("elevation");
    static const struct { const char* k; LabelKind kind; uint8_t prio; uint8_t minZ; } kinds[] = {
        {"peak", LabelKind::Peak, 5, 11}, {"volcano", LabelKind::Peak, 5, 11}, {"saddle", LabelKind::Peak, 12, 13},
        {"alpine_hut", LabelKind::Hut, 8, 12}, {"wilderness_hut", LabelKind::Hut, 8, 12}, {"shelter", LabelKind::Hut, 14, 14},
        {"camp_site", LabelKind::Camp, 16, 13}, {"spring", LabelKind::Spring, 18, 14}, {"drinking_water", LabelKind::Spring, 17, 14},
        {"viewpoint", LabelKind::View, 20, 14}, {"parking", LabelKind::Parking, 40, 14}, {"trailhead", LabelKind::Parking, 15, 13},
        {"station", LabelKind::Station, 30, 13}, {"toilets", LabelKind::Toilet, 42, 15}, {"picnic_site", LabelKind::Picnic, 44, 15},
        {"waterfall", LabelKind::Waterfall, 15, 13}};
    mvt::eachFeature(*p, [&](const mvt::Feature& f) {
      if (f.type != 1) return;
      auto k = text(f.get(*p, kk));
      for (auto& e : kinds) {
        if (k != e.k || z < e.minZ) continue;
        if (!geometry(*p, f)) return;
        Label l{pts_[0].x, pts_[0].y, e.kind, e.prio, {}};
        if (l.x < 0 || l.y < 0 || l.x >= 256 || l.y >= 256) return;
        copyText(l.text, sizeof l.text, text(f.get(*p, nk)));
        const mvt::Value* ev = f.get(*p, ek);
        float el = ev ? (ev->s.empty() ? ev->n : (float)atof(std::string(ev->s).c_str())) : 0;
        if (el > 0 && e.kind == LabelKind::Peak) {
          size_t n = strlen(l.text);
          snprintf(l.text + n, sizeof l.text - n, "%s%d", n ? "\n" : "", (int)(o.imperial ? el / 0.3048f : el));
        }
        labels.push_back(l);
        return;
      }
    });
  }
  if (const mvt::Layer* p = layer("places")) {
    int kd = p->key("kind_detail"), nk = p->key("name");
    mvt::eachFeature(*p, [&](const mvt::Feature& f) {
      if (f.type != 1) return;
      auto d = text(f.get(*p, kd));
      bool town = d == "city" || d == "town" || d == "village";
      if (!town && z < (d == "hamlet" ? 13 : 14)) return;
      if (!geometry(*p, f)) return;
      Label l{pts_[0].x, pts_[0].y, town ? LabelKind::Town : LabelKind::Place, (uint8_t)(d == "city" ? 1 : d == "town" ? 2 : town ? 6 : d == "hamlet" ? 25 : 50), {}};
      if (l.x < 0 || l.y < 0 || l.x >= 256 || l.y >= 256) return;
      copyText(l.text, sizeof l.text, text(f.get(*p, nk)));
      if (l.text[0]) labels.push_back(l);
    });
  }
  labels.erase(std::remove_if(labels.begin(), labels.end(), [&](const Label& l) { return (o.hide & showBit(l.kind)) != 0; }), labels.end());
  return true;
}

uint32_t landColor(const RenderOptions& o) { return pick(o).land; }
bool darkMap(const RenderOptions& o) { return o.style == kRacer || o.style == kVice || o.style == kBlueprint || o.style == kTerminal || o.style == kMars || o.style == kNordic || (o.style == kTopo && o.night); }
const LabelColors& labelColors(const RenderOptions& o) {
  static const LabelColors day = {0x2E2A22, 0x5A5345, 0x1F6A97, 0x2F6B2B, 0x8A5B2E, 0xA32716, 0xF8F4E6, 0x7B3FE4, 0xF08A00},
                           night = {0xE9E0C4, 0xB9B198, 0x7CC4E8, 0x9CCB7E, 0xB79468, 0xFF9A6B, 0x141A15, 0x7B3FE4, 0xF08A00},
                           racer = {0xF2F7FF, 0xA9B6CC, 0x4FD0FF, 0x5CFFB0, 0xFFB14A, 0xFF6C9A, 0x05070C, 0x00F0FF, 0x7CFF2E},
                           vice = {0xFFF1FA, 0xE5C3EA, 0x7DF5EC, 0x9CF2B4, 0xFFC58A, 0xFFE27A, 0x24123A, 0x3DF5E6, 0xFFD23F},
                           fantasy = {0x1E140C, 0xA02818, 0x2A4A58, 0x3E4A1C, 0x6A3E1C, 0xA02818, 0xF3EAD0, 0x5B2A86, 0xB03A12},
                           blueprint = {0xF4F9FF, 0xBFD8F5, 0xA9DCFF, 0xB6F2C8, 0xFFD9A0, 0xFFB199, 0x0C2E66, 0xFFE94A, 0x7CFF9E},
                           terminal = {0xB8FFCB, 0x6FD890, 0x5CF2CC, 0x8CFF6A, 0xFFC870, 0xFFB040, 0x020805, 0xFFE066, 0xFF9A2E},
                           arctic = {0x1E2A38, 0x4E6074, 0x1B5F94, 0x2C6B4A, 0x7A5A3A, 0xB5301C, 0xFFFFFF, 0x7B3FE4, 0xF08A00},
                           mars = {0xFFF0E0, 0xE8C2A4, 0x9CE0F0, 0xC8E8A0, 0xFFC890, 0xFFD060, 0x3A180E, 0x5CF0FF, 0xE8FF5A},
                           nordic = {0xF6F4EC, 0xCDD0CA, 0xA6CDE0, 0xB9CD9E, 0xDABB8C, 0xF0C75E, 0x14181A, 0x5CC8FF, 0xF0A830};

  switch (o.style) {
    case kRacer: return racer;
    case kVice: return vice;
    case kFantasy: return fantasy;
    case kBlueprint: return blueprint;
    case kTerminal: return terminal;
    case kArctic: return arctic;
    case kMars: return mars;
    case kNordic: return nordic;
    default: return o.night ? night : day;
  }
}
