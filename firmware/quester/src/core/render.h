// Turns vector map + elevation tiles into 256x256 RGB565 rasters and label candidates.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>
#include "dem.h"
#include "raster.h"

enum class LabelKind : uint8_t {
  Peak, Town, Place, Water, Hut, Camp, Spring, View, Parking, Station, Toilet, Picnic, Waterfall, Trail, Contour
};
struct Label {
  float x, y;  // tile pixels
  LabelKind kind;
  uint8_t prio;  // lower wins
  char text[40];
};

struct TileProvider {
  virtual ~TileProvider() = default;
  // Decompressed MVT for the tile, or its nearest stored ancestor. dz = levels up.
  virtual std::shared_ptr<std::vector<uint8_t>> tile(int z, uint32_t x, uint32_t y, int& dz) = 0;
};

struct RenderOptions {
  bool night = false, contours = true, relief = true, imperial = false;
};

class TileRenderer {
 public:
  bool begin() { return ras_.begin(); }
  // Returns false when no installed map covers the tile (px is then the "no map" pattern).
  bool render(TileProvider& tp, dem::Provider& dp, int z, uint32_t x, uint32_t y, const RenderOptions& o,
              uint16_t* px, std::vector<Label>& labels);

 private:
  void terrain(dem::Provider& dp, int z, uint32_t x, uint32_t y, const RenderOptions& o, uint16_t* px, std::vector<Label>& labels);
  Raster ras_;
  std::vector<Pt> pts_;
  std::vector<uint32_t> parts_;
};
