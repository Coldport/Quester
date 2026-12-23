#include "dem.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include "inflate.h"

namespace dem {
bool fromTerrarium(const uint8_t* b, size_t n, std::vector<uint16_t>& grid) {
  static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
  if (n < 57 || memcmp(b, sig, 8)) return false;
  auto be = [&](size_t p) { return (uint32_t)b[p] << 24 | b[p + 1] << 16 | b[p + 2] << 8 | b[p + 3]; };
  uint32_t w = be(16), h = be(20);
  if (w != 256 || h != 256 || b[24] != 8 || (b[25] != 2 && b[25] != 6) || b[28] != 0) return false;
  const int bpp = b[25] == 2 ? 3 : 4;
  std::vector<uint8_t> z;
  z.reserve(n);
  for (size_t p = 8; p + 12 <= n;) {
    uint32_t len = be(p);
    if (len > n - p - 12) return false;
    if (!memcmp(b + p + 4, "IDAT", 4)) z.insert(z.end(), b + p + 8, b + p + 8 + len);
    p += len + 12;
  }
  const size_t stride = w * bpp;
  std::vector<uint8_t> raw((stride + 1) * h);
  if (!zlibInflate(z.data(), z.size(), raw.data(), raw.size())) return false;
  std::vector<uint8_t> zero(stride, 0);
  std::vector<float> sum(kSize, 0.f);
  grid.assign(kSize * kSize, 0);
  for (uint32_t y = 0; y < h; y++) {
    uint8_t* r = &raw[y * (stride + 1)];
    uint8_t f = *r++;
    const uint8_t* up = y ? r - (stride + 1) : zero.data();
    for (size_t i = 0; i < stride; i++) {
      int a = i >= (size_t)bpp ? r[i - bpp] : 0, u = up[i], c = i >= (size_t)bpp ? up[i - bpp] : 0, p = 0;
      if (f == 1) p = a;
      else if (f == 2) p = u;
      else if (f == 3) p = (a + u) >> 1;
      else if (f == 4) {
        int pa = std::abs(u - c), pb = std::abs(a - c), pc = std::abs(a + u - 2 * c);
        p = pa <= pb && pa <= pc ? a : pb <= pc ? u : c;
      }
      r[i] = (uint8_t)(r[i] + p);
    }
    for (int x = 0; x < 256; x++) {
      const uint8_t* q = r + x * bpp;
      sum[x >> 1] += q[0] * 256.f + q[1] + q[2] / 256.f - 32768.f;
    }
    if (y & 1) {
      for (int x = 0; x < kSize; x++) {
        float m = (sum[x] * 0.25f + 500.f) * 4.f;
        grid[(y >> 1) * kSize + x] = (uint16_t)(m < 0 ? 0 : m > 65535 ? 65535 : m + 0.5f);
        sum[x] = 0;
      }
    }
  }
  return true;
}

static int predict(const uint16_t* g, int x, int y) {
  if (x && y) return g[-1] + g[-kSize] - g[-kSize - 1];
  return x ? g[-1] : y ? g[-kSize] : 0;
}

std::vector<uint8_t> encode(const std::vector<uint16_t>& grid) {
  std::vector<uint8_t> o;
  o.reserve(kSize * kSize + 2048);
  for (int i = 0; i < kSize * kSize; i++) {
    int d = grid[i] - predict(&grid[i], i % kSize, i / kSize);
    uint32_t z = ((uint32_t)d << 1) ^ (uint32_t)(d >> 31);
    while (z > 127) { o.push_back((uint8_t)(z | 128)); z >>= 7; }
    o.push_back((uint8_t)z);
  }
  return o;
}

bool decode(const uint8_t* d, size_t n, uint16_t* g) {
  const uint8_t* e = d + n;
  for (int i = 0; i < kSize * kSize; i++) {
    uint32_t z = 0;
    for (int s = 0;; s += 7) {
      if (d >= e || s > 28) return false;
      uint8_t c = *d++;
      z |= (uint32_t)(c & 127) << s;
      if (!(c & 128)) break;
    }
    g[i] = (uint16_t)(predict(g + i, i % kSize, i / kSize) + (int)((z >> 1) ^ (~(z & 1) + 1)));
  }
  return true;
}

float sample(Provider& p, double px, double py) {
  px -= 0.5; py -= 0.5;
  double fx = std::floor(px), fy = std::floor(py);
  int ix = (int)fx, iy = (int)fy;
  float tx = (float)(px - fx), ty = (float)(py - fy);
  auto weights = [](float t, float* w) {  // cubic B-spline: keeps contours smooth
    float t2 = t * t, t3 = t2 * t;
    w[0] = (1 - 3 * t + 3 * t2 - t3) / 6;
    w[1] = (4 - 6 * t2 + 3 * t3) / 6;
    w[2] = (1 + 3 * t + 3 * t2 - 3 * t3) / 6;
    w[3] = t3 / 6;
  };
  float wx[4], wy[4], sum = 0, wsum = 0;
  weights(tx, wx);
  weights(ty, wy);
  int lx = -1, ly = -1;
  const uint16_t* g = nullptr;
  for (int j = 0; j < 4; j++)
    for (int i = 0; i < 4; i++) {
      int sx = ix + i - 1, sy = iy + j - 1;
      if (sx < 0 || sy < 0) continue;
      if (sx / kSize != lx || sy / kSize != ly) {
        lx = sx / kSize; ly = sy / kSize;
        g = p.tile((uint32_t)lx, (uint32_t)ly);
      }
      if (!g) continue;
      float w = wx[i] * wy[j];
      sum += w * toMeters(g[(sy % kSize) * kSize + sx % kSize]);
      wsum += w;
    }
  return wsum > 0.3f ? sum / wsum : kNoData;
}
}  // namespace dem
