// Anti-aliased polygon and stroke rasteriser for RGB565 tiles.
// Signed-area accumulation, processed in 64-row bands so the hot buffer stays in internal RAM.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

struct Pt { float x, y; };

inline uint16_t rgb565(uint32_t c) { return (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x1F)); }
inline uint16_t mix565(uint16_t bg, uint16_t fg, uint32_t a32) {  // a32: 0..32
  uint32_t b = (bg | (uint32_t)bg << 16) & 0x07E0F81F, f = (fg | (uint32_t)fg << 16) & 0x07E0F81F;
  uint32_t r = (b + (((f - b) * a32) >> 5)) & 0x07E0F81F;
  return (uint16_t)(r | r >> 16);
}

class Raster {
 public:
  static constexpr int N = 256, kBand = 64, kStride = N + 2;
  bool begin();                       // allocates the accumulation buffer
  void target(uint16_t* px) { px_ = px; }
  void clear(uint16_t c);
  // Path building: closed contours, any number, consistent winding.
  void reset() { edges_.clear(); minY_ = 1e9f; maxY_ = -1e9f; }
  void trim() { if (edges_.capacity() * sizeof(Edge) > 200000) std::vector<Edge>().swap(edges_); }  // give back what a dense tile needed
  void contour(const Pt* p, size_t n);
  void segment(Pt a, Pt b, float width, bool roundEnds);
  void polyline(const Pt* p, size_t n, float width);
  void dashed(const Pt* p, size_t n, float width, float on, float off);
  void fill(uint16_t color, float opacity = 1.f);

 private:
  struct Edge { float x0, y0, x1, y1; };
  void edge(float x0, float y0, float x1, float y1);
  void accumulate(float x0, float y0, float x1, float y1);  // band-relative y in [0,kBand]
  int16_t* acc_ = nullptr;
  uint16_t* px_ = nullptr;
  std::vector<Edge> edges_;
  float minY_ = 0, maxY_ = 0;
  int16_t lo_[kBand], hi_[kBand];
};
