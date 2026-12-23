// Installed maps on both volumes, exposed to the renderer as one seamless source.
#pragma once
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "../core/dem.h"
#include "../core/pmtiles.h"
#include "../core/render.h"
#include "../core/transit.h"
#include "../hal/storage.h"

struct MapInfo {
  std::string path, name;
  storage::Where where;
  uint64_t size;
  double minLon, minLat, maxLon, maxLat;
  int maxZoom;
  bool relief, lines;
};

class MapStore : public TileProvider, public dem::Provider {
 public:
  void rescan();
  std::vector<MapInfo> list();
  bool remove(const std::string& path);
  // Render-task interface; hold lock() for the duration of a tile.
  std::unique_lock<std::mutex> lock() { return std::unique_lock<std::mutex>(m_); }
  std::shared_ptr<std::vector<uint8_t>> tile(int z, uint32_t x, uint32_t y, int& dz) override;
  const uint16_t* tile(uint32_t x, uint32_t y) override;
  FILE* lines(geo::LatLon a, geo::LatLon b, transit::Data& out);  // public transport saved with a map that holds both places; close the file
  float elevation(double lat, double lon);

 private:
  struct FileSource : pmtiles::Source {
    FILE* f = nullptr;
    ~FileSource() { if (f) fclose(f); }
    bool read(uint64_t off, uint32_t len, uint8_t* d) override { return f && !fseek(f, (long)off, SEEK_SET) && fread(d, 1, len, f) == len; }
  };
  struct Map {
    MapInfo info;
    FileSource src, dem;
    pmtiles::Reader rd;
    std::vector<dem::IndexEntry> demIndex;
  };
  struct Cached { int z; uint32_t x, y; std::shared_ptr<std::vector<uint8_t>> d; };
  struct DemSlot { uint32_t x = ~0u, y = 0, used = 0; bool ok = false; uint16_t* g = nullptr; };
  std::mutex m_;
  std::vector<std::unique_ptr<Map>> maps_;
  std::vector<Cached> cache_;
  DemSlot dem_[18];
  uint32_t tick_ = 0;
};
extern MapStore maps;
std::string demPath(const std::string& mapPath);
std::string linesPath(const std::string& mapPath);
