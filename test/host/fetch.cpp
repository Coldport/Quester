// Host tool: exercise the PMTiles reader against the live planet archive and dump tile contents.
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include "../../firmware/quester/src/core/geo.h"
#include "../../firmware/quester/src/core/mvt.h"
#include "../../firmware/quester/src/core/pmtiles.h"
struct Curl : pmtiles::Source {
  std::string url; int reqs = 0; size_t bytes = 0;
  bool read(uint64_t off, uint32_t len, uint8_t* d) override {
    reqs++; bytes += len;
    std::string c = "curl -sf -r " + std::to_string(off) + "-" + std::to_string(off + len - 1) + " " + url;
    FILE* f = popen(c.c_str(), "r"); size_t n = fread(d, 1, len, f); pclose(f); return n == len;
  }
};
int main(int argc, char** argv) {  // url lat lon z outfile
  Curl s; s.url = argv[1];
  pmtiles::Reader r;
  if (!r.open(&s)) { puts("open failed"); return 1; }
  double lat = atof(argv[2]), lon = atof(argv[3]); int z = atoi(argv[4]);
  auto w = geo::toWorld(lat, lon); uint32_t x = w.x * (1u << z), y = w.y * (1u << z);
  std::vector<uint8_t> t; uint64_t o; uint32_t l;
  if (!r.find(z, x, y, o, l)) { puts("no tile"); return 1; }
  if (!r.readTile(z, x, y, t)) { puts("read failed"); return 1; }
  printf("maxz %d tile %d/%u/%u gz=%u raw=%zu reqs=%d dirbytes=%zu\n", r.header.maxZoom, z, x, y, l, t.size(), s.reqs, s.bytes);
  if (argc > 5) { FILE* f = fopen(argv[5], "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); }
  std::vector<mvt::Layer> ls; mvt::parseTile(t.data(), t.size(), ls);
  for (auto& L : ls) {
    std::map<std::string, int> kinds; int kk = L.key("kind"), kd = L.key("kind_detail"), nk = L.key("name"), n = 0;
    mvt::eachFeature(L, [&](const mvt::Feature& f) {
      auto g = [&](int k) { auto* v = f.get(L, k); return v ? std::string(v->s) : std::string("-"); };
      kinds[std::to_string(f.type) + ":" + g(kk) + "/" + g(kd) + (g(nk) != "-" ? "+name" : "")]++; n++; });
    printf("[%s] %d feats, keys:", std::string(L.name).c_str(), n);
    for (auto k : L.keys) printf(" %s", std::string(k).c_str());
    puts("");
    for (auto& k : kinds) printf("   %s x%d\n", k.first.c_str(), k.second);
  }
}
