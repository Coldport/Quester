#include "raster.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#endif

static constexpr float kOne = 1024.f;

bool Raster::begin() {
  if (acc_) return true;
  size_t bytes = kStride * kBand * sizeof(int16_t);
#ifdef ESP_PLATFORM
  acc_ = (int16_t*)heap_caps_malloc_prefer(bytes, 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, MALLOC_CAP_SPIRAM);
#else
  acc_ = (int16_t*)malloc(bytes);
#endif
  if (acc_) memset(acc_, 0, bytes);
  return acc_ != nullptr;
}

void Raster::clear(uint16_t c) { std::fill(px_, px_ + N * N, c); }

void Raster::edge(float x0, float y0, float x1, float y1) {
  if (y0 == y1) return;
  float lo = std::min(y0, y1), hi = std::max(y0, y1);
  if (hi <= 0 || lo >= N) return;
  minY_ = std::min(minY_, lo);
  maxY_ = std::max(maxY_, hi);
  edges_.push_back({x0, y0, x1, y1});
}

void Raster::contour(const Pt* p, size_t n) {
  if (n < 3) return;
  for (size_t i = 0; i + 1 < n; i++) edge(p[i].x, p[i].y, p[i + 1].x, p[i + 1].y);
  edge(p[n - 1].x, p[n - 1].y, p[0].x, p[0].y);
}

void Raster::segment(Pt a, Pt b, float w, bool roundEnds) {
  float r = w * 0.5f, m = r + 1;
  if (std::max(a.x, b.x) < -m || std::min(a.x, b.x) > N + m || std::max(a.y, b.y) < -m || std::min(a.y, b.y) > N + m) return;
  float dx = b.x - a.x, dy = b.y - a.y, l = std::sqrt(dx * dx + dy * dy);
  if (l > 1e-4f) {
    float nx = -dy / l * r, ny = dx / l * r;
    Pt q[4] = {{a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}};
    contour(q, 4);
  }
  if (roundEnds && w > 1.8f) {
    // Octagon wound the same way as the quads above.
    static const float c[8] = {1, .7071f, 0, -.7071f, -1, -.7071f, 0, .7071f};
    Pt o[8];
    for (int i = 0; i < 8; i++) o[i] = {b.x + r * c[i], b.y - r * c[(i + 6) & 7]};
    contour(o, 8);
  }
}

void Raster::polyline(const Pt* p, size_t n, float w) {
  for (size_t i = 0; i + 1 < n; i++) segment(p[i], p[i + 1], w, i + 2 < n);
}

void Raster::dashed(const Pt* p, size_t n, float w, float on, float off) {
  float pos = 0, period = on + off;
  for (size_t i = 0; i + 1 < n; i++) {
    Pt a = p[i], b = p[i + 1];
    float dx = b.x - a.x, dy = b.y - a.y, l = std::sqrt(dx * dx + dy * dy);
    if (l < 1e-4f) continue;
    bool out = std::max(a.x, b.x) < -8 || std::min(a.x, b.x) > N + 8 || std::max(a.y, b.y) < -8 || std::min(a.y, b.y) > N + 8;
    if (out) { pos = std::fmod(pos + l, period); continue; }
    float t = 0;
    while (t < l) {
      bool draw = pos < on;
      float step = std::min((draw ? on : period) - pos, l - t);
      if (step < 1e-3f) step = 1e-3f;
      if (draw)
        segment({a.x + dx * t / l, a.y + dy * t / l}, {a.x + dx * (t + step) / l, a.y + dy * (t + step) / l}, w, false);
      t += step;
      pos += step;
      if (pos >= period - 1e-4f) pos = 0;
    }
  }
}

void Raster::accumulate(float x0, float y0, float x1, float y1) {
  // Split where the edge crosses the left or right border; outside parts become vertical.
  auto out = [](float v) { return v < 0 ? -1 : v > N ? 1 : 0; };
  int s0 = out(x0), s1 = out(x1);
  if (s0 != s1) {
    float bx = (s0 < 0 || s1 < 0) ? 0.f : (float)N;
    float t = (bx - x0) / (x1 - x0), ym = y0 + (y1 - y0) * t;
    if (s0 == -1 * s1 || t <= 0 || t >= 1) {
      if (t > 0 && t < 1) {
        // spans both borders: nudge the split point just inside so recursion terminates
        accumulate(x0 < 0 ? 0 : x0, y0, bx, ym);
        accumulate(bx, ym, x1, y1);
        return;
      }
      x0 = std::min(std::max(x0, 0.f), (float)N);
      x1 = std::min(std::max(x1, 0.f), (float)N);
    } else {
      if (s0) { accumulate(bx, y0, bx, ym); accumulate(bx, ym, x1, y1); }
      else { accumulate(x0, y0, bx, ym); accumulate(bx, ym, bx, y1); }
      return;
    }
  } else if (s0) {
    x0 = x1 = s0 < 0 ? 0.f : (float)N;
  }
  if (y0 == y1) return;
  float dir = kOne;
  if (y0 > y1) { std::swap(x0, x1); std::swap(y0, y1); dir = -kOne; }
  float dxdy = (x1 - x0) / (y1 - y0), x = x0;
  int yEnd = std::min((int)std::ceil(y1), kBand);
  for (int y = (int)y0; y < yEnd; y++) {
    float dy = std::min((float)(y + 1), y1) - std::max((float)y, y0);
    if (dy <= 0) continue;
    float xn = x + dxdy * dy, d = dy * dir;
    float a = x < xn ? x : xn, b = x < xn ? xn : x;
    a = std::max(a, 0.f);
    b = std::min(std::max(b, a), (float)N);
    int i0 = (int)a, i1 = (int)std::ceil(b);
    int16_t* row = acc_ + y * kStride;
    if (i0 < lo_[y]) lo_[y] = (int16_t)i0;
    int top = std::min(std::max(i1, i0 + 1), N + 1);
    if (top > hi_[y]) hi_[y] = (int16_t)top;
    int di = (int)std::lrintf(d);
    if (i1 <= i0 + 1) {
      int part = (int)std::lrintf(d * (1.f - (0.5f * (a + b) - i0)));
      row[i0] += (int16_t)part;
      row[i0 + 1] += (int16_t)(di - part);
    } else {
      float s = 1.f / (b - a), x0f = a - i0, a0 = 0.5f * s * (1 - x0f) * (1 - x0f), x1f = b - i1 + 1, am = 0.5f * s * x1f * x1f;
      int used = (int)std::lrintf(d * a0);
      row[i0] += (int16_t)used;
      if (i1 == i0 + 2) {
        int v = (int)std::lrintf(d * (1 - a0 - am));
        row[i0 + 1] += (int16_t)v;
        used += v;
      } else {
        float a1 = s * (1.5f - x0f);
        int v = (int)std::lrintf(d * (a1 - a0));
        row[i0 + 1] += (int16_t)v;
        used += v;
        int st = (int)std::lrintf(d * s);
        for (int xi = i0 + 2; xi < i1 - 1; xi++) { row[xi] += (int16_t)st; used += st; }
        float a2 = a1 + (i1 - i0 - 3) * s;
        v = (int)std::lrintf(d * (1 - a2 - am));
        row[i1 - 1] += (int16_t)v;
        used += v;
      }
      row[i1] += (int16_t)(di - used);
    }
    x = xn;
  }
}

void Raster::fill(uint16_t color, float opacity) {
  if (edges_.empty() || !acc_) return;
  int b0 = std::max(0, (int)minY_) / kBand, b1 = std::min(N - 1, (int)maxY_) / kBand;
  int op = (int)(opacity * 256);
  for (int b = b0; b <= b1; b++) {
    float top = (float)(b * kBand), bot = top + kBand;
    for (int i = 0; i < kBand; i++) { lo_[i] = N; hi_[i] = -1; }
    for (const Edge& e : edges_) {
      float x0 = e.x0, y0 = e.y0, x1 = e.x1, y1 = e.y1;
      if (std::max(y0, y1) <= top || std::min(y0, y1) >= bot) continue;
      float k = (x1 - x0) / (y1 - y0);
      auto clip = [&](float& x, float& y) {
        float c = y < top ? top : y > bot ? bot : y;
        if (c != y) { x += (c - y) * k; y = c; }
      };
      clip(x0, y0);
      clip(x1, y1);
      accumulate(x0, y0 - top, x1, y1 - top);
    }
    for (int y = 0; y < kBand; y++) {
      if (hi_[y] < 0) continue;
      int16_t* row = acc_ + y * kStride;
      uint16_t* d = px_ + (b * kBand + y) * N;
      int sum = 0, end = std::min((int)hi_[y], N - 1);
      for (int x = lo_[y]; x <= end; x++) {
        sum += row[x];
        row[x] = 0;
        int c = sum < 0 ? -sum : sum;
        if (c < 24) continue;
        if (c > 1000) c = 1024;
        uint32_t a = (uint32_t)(c * op) >> 13;  // 0..32
        if (a >= 32) d[x] = color;
        else if (a) d[x] = mix565(d[x], color, a);
      }
      row[N] = row[N + 1] = 0;
      if (lo_[y] <= hi_[y]) for (int x = end + 1; x <= hi_[y] && x < kStride; x++) row[x] = 0;
    }
  }
}
