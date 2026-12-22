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

enum RoadClass : uint8_t { kSkip, kFoot, kTrail, kFerrata, kTrack, kMinor, kMajor, kHighway, kRail, kLift };

RoadClass roadClass(std::string_view kind, std::string_view d) {
  if (kind == "path") {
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
}
}  // namespace

void TileRenderer::terrain(dem::Provider& dp, int z, uint32_t x, uint32_t y, const RenderOptions& o, uint16_t* px,
                           std::vector<Label>& labels) {
  constexpr int kStep = 8, G = 256 / kStep + 3;  // grid with a one-cell border
  static float h[G][G];
  const double s = std::ldexp((double)dem::kSize / 256.0, dem::kZoom - z);  // DEM pixels per screen pixel
  int valid = 0;
  float lo = 1e9f, hi = -1e9f;
  for (int j = 0; j < G; j++)
    for (int i = 0; i < G; i++) {
      float v = dem::sample(dp, (x * 256.0 + (i - 1) * kStep) * s, (y * 256.0 + (j - 1) * kStep) * s);
      h[j][i] = v;
      if (v > -9000) { valid++; lo = std::min(lo, v); hi = std::max(hi, v); }
    }
  if (valid < G * G / 2) return;
  const Palette& pal = o.night ? kNight : kDay;

  if (o.relief) {
    double n = geoCosLat(z, y);
    float cell = (float)(40075016.686 * n / (256.0 * (double)(1u << z))) * kStep;
    static float sh[G - 2][G - 2];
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
    const uint16_t dark = rgb565(o.night ? 0x000000 : 0x3B3A55), light = rgb565(o.night ? 0x6E7F73 : 0xFFFFFF);
    const float kd = o.night ? 30.f : 24.f, kl = o.night ? 16.f : 40.f;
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
    ras_.fill(rgb565(pass ? pal.contourMajor : pal.contour), pass ? 0.85f : 0.6f);
    if (pass && bestD < 90 * 90 && z >= 14) { lab.kind = LabelKind::Contour; lab.prio = 200; labels.push_back(lab); }
  }
}

bool TileRenderer::render(TileProvider& tp, dem::Provider& dp, int z, uint32_t x, uint32_t y, const RenderOptions& o,
                          uint16_t* px, std::vector<Label>& labels) {
  const Palette& P = o.night ? kNight : kDay;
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
      fillPoly(c, c == P.park ? 0.5f : 1.f);  // parks overlap other cover
    });
  };
  cover(layer("landcover"));
  cover(layer("landuse"));

  const mvt::Layer* water = layer("water");
  if (water) {
    int kk = water->key("kind"), nk = water->key("name");
    mvt::eachFeature(*water, [&](const mvt::Feature& f) {
      if (f.type == 1 || !geometry(*water, f)) return;
      if (f.type == 3) { fillPoly(P.water); stroke(P.waterLine, 1.1f, 0, 0, 0.7f); return; }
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
  if (const mvt::Layer* b = z >= 14 ? layer("buildings") : nullptr)
    mvt::eachFeature(*b, [&](const mvt::Feature& f) { if (f.type == 3 && geometry(*b, f)) fillPoly(P.building); });

  if (const mvt::Layer* b = layer("boundaries")) {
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
        if (c == kSkip || want != pass || (road && pass > 1)) return;
        const mvt::Value* tv = tk >= 0 ? f.get(*r, tk) : nullptr;
        bool tunnel = tv && tv->n > 0;
        if (tunnel && !road && c != kRail) return;
        if (!geometry(*r, f)) return;
        float w = (c == kHighway ? 6.f : c == kMajor ? 4.8f : 3.2f) * s;
        float op = tunnel ? 0.35f : 1.f;
        switch (c) {
          case kMinor: case kMajor: case kHighway:
            if (pass == 0) stroke(P.roadCasing, w + 1.6f, 0, 0, op);
            else stroke(c == kMinor ? P.road : P.roadMajor, w, 0, 0, op);
            break;
          case kRail: stroke(P.rail, 2.f * s, 0, 0, op); if (!tunnel) stroke(P.rail, 5.f * s, 1.5f, 7.f, 1.f); break;
          case kLift: stroke(P.rail, 1.2f); stroke(P.rail, 4.5f, 2.f, 14.f); break;
          case kFoot: stroke(P.trailHalo, 3.2f * s, 0, 0, 0.7f); stroke(P.track, 1.6f * s, 3.f, 2.5f); break;
          case kTrack: stroke(P.trailHalo, 4.2f * s, 0, 0, 0.7f); stroke(P.track, 2.3f * s, 9.f, 3.f); break;
          case kFerrata: stroke(P.trailHalo, 5.f * s, 0, 0, 0.9f); stroke(P.trail, 2.6f * s, 2.6f, 3.2f); break;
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
  return true;
}
