// Host unit tests for the portable core.
#include <cmath>
#include <cstdio>
#include <cstring>
#include "../../firmware/quester/src/core/geo.h"
#include "../../firmware/quester/src/core/gpx.h"
#include "../../firmware/quester/src/core/nmea.h"
#include "../../firmware/quester/src/core/pmtiles.h"
static int bad = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); bad++; } } while (0)
struct Mem : pmtiles::Source { std::vector<uint8_t> d; bool read(uint64_t o, uint32_t l, uint8_t* p) override { if (o + l > d.size()) return false; memcpy(p, &d[o], l); return true; } };
int main() {
  CHECK(pmtiles::tileId(0, 0, 0) == 0); CHECK(pmtiles::tileId(1, 0, 0) == 1); CHECK(pmtiles::tileId(1, 1, 0) == 4); CHECK(pmtiles::tileId(2, 0, 0) == 5);
  CHECK(pmtiles::tileId(12, 3423, 1763) == 19078479);  // value from the PMTiles spec test-suite
  for (int count : {10, 5000}) {  // single root, then root + leaves
    std::vector<pmtiles::Entry> e; std::vector<uint8_t> data;
    for (int i = 0; i < count; i++) { uint8_t b = (uint8_t)(i * 7); e.push_back({(uint64_t)pmtiles::tileId(10, 0, 0) + i * 3, data.size(), 2, 1}); data.push_back(b); data.push_back((uint8_t)~b); }
    pmtiles::Header h; h.tileCompression = 1; h.minZoom = 8; h.maxZoom = 14; h.dataLen = data.size(); h.minLon = -1.5; h.maxLat = 46.25;
    Mem m; m.d = pmtiles::buildPrefix(e, h, "{\"name\":\"t\"}"); m.d.insert(m.d.end(), data.begin(), data.end());
    pmtiles::Reader r; CHECK(r.open(&m)); CHECK(r.header.rootOff + r.header.rootLen <= 16384); CHECK(std::fabs(r.header.minLon + 1.5) < 1e-6);
    int found = 0;
    for (uint32_t x = 0; x < 128; x++) for (uint32_t y = 0; y < 128; y++) {
      uint64_t d = pmtiles::tileId(10, x, y) - pmtiles::tileId(10, 0, 0); std::vector<uint8_t> t; bool want = d % 3 == 0 && d / 3 < (uint64_t)count;
      bool got = r.readTile(10, x, y, t); CHECK(got == want);
      if (got) { found++; CHECK(t.size() == 2 && t[0] == (uint8_t)(d / 3 * 7)); }
    }
    CHECK(found == count);
  }
  Nmea n; int ep = 0;
  for (const char* body : {"GNGGA,123519.000,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,", "GNRMC,123519.000,A,4807.038,N,01131.000,E,022.4,084.4,230326,,,A"}) {
    uint8_t c = 0; for (const char* q = body; *q; q++) c ^= (uint8_t)*q;
    char line[128]; snprintf(line, sizeof line, "$%s*%02X\r\n", body, c);
    for (char* q = line; *q; q++) ep += n.feed(*q);
  }
  for (const char* q = "$GNRMC,1*00\r\n"; *q; q++) n.feed(*q);
  CHECK(ep == 1); CHECK(n.sentences == 2); CHECK(n.badChecksums == 1); CHECK(n.fix.used == 8); CHECK(std::fabs(n.fix.alt - 545.4f) < 0.01f);
  printf("nmea sentences=%u bad=%u\n", n.sentences, n.badChecksums);
  CHECK(std::fabs(n.fix.lat - 48.1173) < 1e-4); CHECK(std::fabs(n.fix.lon - 11.51667) < 1e-4); CHECK(n.fix.utc == 1774269319u);
  CHECK(unixTime(1970, 1, 1, 0, 0, 0) == 0); CHECK(unixTime(2026, 12, 22, 0, 0, 0) == 1797897600u);
  FILE* f = tmpfile(); fputs("<gpx><trk><trkseg><trkpt lat=\"46.0\" lon=\"7.0\"><ele>1000.5</ele><time>2026-07-01T10:00:00Z</time></trkpt>\n<trkpt lon='7.0' lat='46.001'><ele>1100</ele><time>2026-07-01T10:01:40Z</time></trkpt></trkseg><trkseg><trkpt lat=\"47\" lon=\"7\"/></trkseg></trk>", f); rewind(f);
  TrackStats st; int gaps = 0; readGpx(f, [&](const TrackPoint& p) { st.add(p); gaps += p.gap; });
  CHECK(st.points == 3); CHECK(gaps == 2); CHECK(std::fabs(st.dist - 111.2f) < 0.5f); CHECK(st.moving == 100); CHECK(st.up > 20);
  auto w = geo::toWorld(46.5, 7.9); auto l = geo::toLatLon(w.x, w.y); CHECK(std::fabs(l.lat - 46.5) < 1e-9 && std::fabs(l.lon - 7.9) < 1e-9);
  CHECK(std::fabs(geo::bearing(46, 7, 47, 7)) < 0.01f);
  puts(bad ? "FAILED" : "ALL PASS"); return bad != 0;
}
