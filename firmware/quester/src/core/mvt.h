// Zero-copy Mapbox Vector Tile reader.
#pragma once
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

namespace mvt {
struct Pbf {
  const uint8_t *p, *e;
  uint32_t tag = 0;
  bool next() { if (p >= e) return false; tag = (uint32_t)varint(); return tag != 0; }
  uint32_t field() const { return tag >> 3; }
  uint64_t varint() {
    uint64_t v = 0;
    for (int s = 0; p < e && s < 64; s += 7) { uint8_t c = *p++; v |= (uint64_t)(c & 127) << s; if (!(c & 128)) break; }
    return v;
  }
  uint32_t varint32() {
    uint32_t v = 0;
    for (int s = 0; p < e && s < 35; s += 7) { uint8_t c = *p++; v |= (uint32_t)(c & 127) << s; if (!(c & 128)) break; }
    return v;
  }
  Pbf sub() {
    uint64_t n = varint();
    if (n > (uint64_t)(e - p)) n = e - p;
    Pbf r{p, p + n};
    p += n;
    return r;
  }
  std::string_view str() { Pbf s = sub(); return {(const char*)s.p, (size_t)(s.e - s.p)}; }
  void skip() {
    size_t left = e - p, n = 0;
    switch (tag & 7) {
      case 0: varint(); return;
      case 1: n = 8; break;
      case 2: sub(); return;
      case 5: n = 4; break;
      default: p = e; return;
    }
    p += n < left ? n : left;
  }
};

struct Value { std::string_view s; float n = 0; };

struct Layer {
  std::string_view name;
  uint32_t extent = 4096;
  std::vector<std::string_view> keys;
  std::vector<Value> values;
  Pbf body{nullptr, nullptr};
  int key(std::string_view k) const {
    for (size_t i = 0; i < keys.size(); i++) if (keys[i] == k) return (int)i;
    return -1;
  }
};

struct Feature {
  uint8_t type = 0;  // 1 point, 2 line, 3 polygon
  Pbf tags{nullptr, nullptr}, geom{nullptr, nullptr};
  const Value* get(const Layer& l, int key) const {
    if (key < 0) return nullptr;
    Pbf t = tags;
    while (t.p < t.e) {
      uint32_t k = t.varint32(), v = t.varint32();
      if ((int)k == key) return v < l.values.size() ? &l.values[v] : nullptr;
    }
    return nullptr;
  }
};

inline void parseTile(const uint8_t* d, size_t n, std::vector<Layer>& out) {
  out.clear();
  Pbf t{d, d + n};
  while (t.next()) {
    if (t.tag != ((3 << 3) | 2)) { t.skip(); continue; }
    out.emplace_back();
    Layer& l = out.back();
    l.body = t.sub();
    Pbf b = l.body;
    while (b.next()) {
      switch (b.field()) {
        case 1: l.name = b.str(); break;
        case 3: l.keys.push_back(b.str()); break;
        case 4: {
          Pbf v = b.sub();
          Value val;
          while (v.next()) {
            switch (v.field()) {
              case 1: val.s = v.str(); break;
              case 2: { float f = 0; if (v.e - v.p >= 4) memcpy(&f, v.p, 4); v.skip(); val.n = f; break; }
              case 3: { double f = 0; if (v.e - v.p >= 8) memcpy(&f, v.p, 8); v.skip(); val.n = (float)f; break; }
              case 6: { uint64_t z = v.varint(); val.n = (float)(int64_t)((z >> 1) ^ (~(z & 1) + 1)); break; }
              case 4: case 5: case 7: val.n = (float)(int64_t)v.varint(); break;
              default: v.skip();
            }
          }
          l.values.push_back(val);
          break;
        }
        case 5: l.extent = b.varint32(); if (!l.extent) l.extent = 4096; break;
        default: b.skip();
      }
    }
  }
}

template <class F> void eachFeature(const Layer& l, F f) {
  Pbf b = l.body;
  while (b.next()) {
    if (b.field() != 2) { b.skip(); continue; }
    Pbf m = b.sub();
    Feature ft;
    while (m.next()) {
      switch (m.field()) {
        case 2: ft.tags = m.sub(); break;
        case 3: ft.type = (uint8_t)m.varint32(); break;
        case 4: ft.geom = m.sub(); break;
        default: m.skip();
      }
    }
    f(ft);
  }
}

// Calls move(x,y), line(x,y), close() in tile units.
template <class M, class L, class C> void eachCommand(Pbf g, M move, L line, C close) {
  int32_t x = 0, y = 0;
  while (g.p < g.e) {
    uint32_t c = g.varint32(), n = c >> 3;
    c &= 7;
    if (c == 7) { close(); continue; }
    if (c != 1 && c != 2) return;
    while (n-- && g.p < g.e) {
      uint32_t a = g.varint32(), b = g.varint32();
      x += (int32_t)((a >> 1) ^ (~(a & 1) + 1));
      y += (int32_t)((b >> 1) ^ (~(b & 1) + 1));
      if (c == 1) move(x, y); else line(x, y);
    }
  }
}
}  // namespace mvt
