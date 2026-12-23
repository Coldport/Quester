// Elevation tiles: 128x128 heights per z12 tile, quantised to 0.25 m, delta-coded.
#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>

namespace dem {
constexpr int kZoom = 12, kSize = 128;
constexpr float kNoData = -9999.f;
inline float toMeters(uint16_t v) { return v * 0.25f - 500.f; }

// Decodes a 256x256 RGB "terrarium" PNG and averages it down to kSize x kSize.
bool fromTerrarium(const uint8_t* png, size_t n, std::vector<uint16_t>& grid);
std::vector<uint8_t> encode(const std::vector<uint16_t>& grid);
bool decode(const uint8_t* d, size_t n, uint16_t* grid);

struct Provider {
  virtual ~Provider() = default;
  virtual const uint16_t* tile(uint32_t x, uint32_t y) = 0;  // nullptr when absent
};
// Smoothed height at DEM pixel coordinates (kSize pixels per z12 tile).
float sample(Provider& p, double px, double py);

// File container, extension .qdem:
//   "QDEM" u32 count, then count * { u16 x, u16 y, u32 offset, u32 length }, then blobs.
struct IndexEntry { uint16_t x, y; uint32_t off, len; };
}  // namespace dem
