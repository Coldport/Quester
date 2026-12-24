// Turns vector map + elevation tiles into 256x256 RGB565 rasters and label candidates.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>
#include "dem.h"
#include "raster.h"

enum class LabelKind : uint8_t {
  Peak, Town, Place, Water, Hut, Camp, Spring, View, Parking, Station, Toilet, Picnic, Waterfall, Trail, Contour, Street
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
  uint8_t style = 0;  // MapStyle
  uint16_t hide = 0;  // Show bits that are switched off
};
// Topo follows the day or night setting; the others have one fixed set of colours.
// What can be switched off. The order is shared with the laptop app and saved settings: only append.
enum Show : uint16_t {
  kShowBuildings = 1, kShowSideStreets = 2, kShowPaths = 4, kShowRail = 8, kShowBorders = 16, kShowPlaces = 32, kShowStreetNames = 64, kShowPeaks = 128,
  kShowWaterPoints = 256, kShowParking = 512, kShowStations = 1024, kShowToilets = 2048, kShowCamps = 4096, kShowViews = 8192, kShowWaterNames = 16384, kShowNature = 32768
};
enum MapStyle : uint8_t { kTopo, kRacer, kVice, kFantasy, kBlueprint, kTerminal, kArctic, kMars, kNordic, kStyles };
struct LabelColors { uint32_t ink, place, blue, green, brown, red, halo, route, live; };
bool darkMap(const RenderOptions& o);
uint32_t landColor(const RenderOptions& o);
const LabelColors& labelColors(const RenderOptions& o);

class TileRenderer {
 public:
  bool begin() { return ras_.begin(); }
  void trim() { ras_.trim(); if (pts_.capacity() * sizeof(Pt) > 100000) std::vector<Pt>().swap(pts_); }
  // Returns false when no installed map covers the tile (px is then the "no map" pattern).
  bool render(TileProvider& tp, dem::Provider& dp, int z, uint32_t x, uint32_t y, const RenderOptions& o,
              uint16_t* px, std::vector<Label>& labels);

 private:
  void terrain(dem::Provider& dp, int z, uint32_t x, uint32_t y, const RenderOptions& o, uint16_t* px, std::vector<Label>& labels);
  void decorate(int z, uint32_t x, uint32_t y, const RenderOptions& o, uint16_t* px);
  bool heights_ = false;
  static constexpr int kGrid = 35;
  float h_[kGrid][kGrid], shade_[kGrid - 2][kGrid - 2];
  Raster ras_;
  std::vector<Pt> pts_;
  std::vector<uint32_t> parts_;
};
