// Host tool: render a viewport from live (disk-cached) data to a PPM, using the device renderer.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <sys/stat.h>
#include "../../firmware/quester/src/core/geo.h"
#include "../../firmware/quester/src/core/pmtiles.h"
#include "../../firmware/quester/src/core/render.h"
static std::string cache;
static bool curl(const std::string& url, const std::string& range, std::string& out) {
  std::string key = cache + "/" + std::to_string(std::hash<std::string>()(url + range));
  struct stat st;
  if (stat(key.c_str(), &st) || !st.st_size) system(("curl -sf " + (range.empty() ? "" : "-r " + range + " ") + "-o " + key + " " + url).c_str());
  FILE* f = fopen(key.c_str(), "rb"); if (!f) return false;
  char b[65536]; size_t n; while ((n = fread(b, 1, sizeof b, f))) out.append(b, n); fclose(f); return true;
}
struct Http : pmtiles::Source {
  std::string url;
  bool read(uint64_t o, uint32_t l, uint8_t* d) override { std::string s; if (!curl(url, std::to_string(o) + "-" + std::to_string(o + l - 1), s) || s.size() != l) return false; memcpy(d, s.data(), l); return true; }
};
struct Tiles : TileProvider {
  pmtiles::Reader r; int maxz = 15;
  std::shared_ptr<std::vector<uint8_t>> tile(int z, uint32_t x, uint32_t y, int& dz) override {
    dz = z > maxz ? z - maxz : 0; auto v = std::make_shared<std::vector<uint8_t>>();
    return r.readTile(z - dz, x >> dz, y >> dz, *v) ? v : nullptr;
  }
};
struct Dem : dem::Provider {
  std::map<uint64_t, std::vector<uint16_t>> m;
  const uint16_t* tile(uint32_t x, uint32_t y) override {
    auto& g = m[(uint64_t)x << 32 | y];
    if (g.empty()) {
      std::string s; std::vector<uint16_t> raw;
      if (!curl("https://s3.amazonaws.com/elevation-tiles-prod/terrarium/12/" + std::to_string(x) + "/" + std::to_string(y) + ".png", "", s) || !dem::fromTerrarium((const uint8_t*)s.data(), s.size(), raw)) return nullptr;
      auto e = dem::encode(raw); g.resize(raw.size());
      if (!dem::decode(e.data(), e.size(), g.data()) || g != raw) { puts("DEM ROUNDTRIP MISMATCH"); exit(1); }
      printf("dem %u/%u: %zu bytes\n", x, y, e.size());
    }
    return g.data();
  }
};
int main(int c, char** a) {  // url cache lat lon z night out [style [hide]]
  cache = a[2]; Http h; h.url = a[1]; Tiles t; Dem d; TileRenderer R; R.begin();
  if (!t.r.open(&h)) { puts("open failed"); return 1; }
  int z = atoi(a[5]); auto w = geo::toWorld(atof(a[3]), atof(a[4]));
  double px = w.x * 256 * (1 << z) - 233, py = w.y * 256 * (1 << z) - 233;
  std::vector<uint8_t> img(466 * 466 * 3); std::vector<uint16_t> buf(65536); std::vector<Label> L; RenderOptions o; o.night = atoi(a[6]); if (c > 8) o.style = (uint8_t)atoi(a[8]); if (c > 9) o.hide = (uint16_t)atoi(a[9]);
  for (int ty = py / 256; ty <= (int)((py + 465) / 256); ty++) for (int tx = px / 256; tx <= (int)((px + 465) / 256); tx++) {
    R.render(t, d, z, tx, ty, o, buf.data(), L);
    auto t0 = std::chrono::steady_clock::now(); R.render(t, d, z, tx, ty, o, buf.data(), L);
    printf("tile %d/%d %.2f ms, %zu labels:", tx, ty, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), L.size());
    for (auto& l : L) { for (char* q = l.text; *q; q++) if (*q == '\n') *q = '^'; printf(" %s;", l.text); } puts("");
    for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) {
      int X = tx * 256 + x - (int)px, Y = ty * 256 + y - (int)py; if (X < 0 || Y < 0 || X > 465 || Y > 465) continue;
      uint16_t p = buf[y * 256 + x]; uint8_t* q = &img[(Y * 466 + X) * 3]; q[0] = (p >> 11) << 3; q[1] = ((p >> 5) & 63) << 2; q[2] = (p & 31) << 3;
    }
  }
  FILE* f = fopen(a[7], "wb"); fprintf(f, "P6 466 466 255\n"); fwrite(img.data(), 1, img.size(), f); fclose(f);
}
