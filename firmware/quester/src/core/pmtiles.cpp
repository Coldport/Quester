#include "pmtiles.h"
#include <algorithm>
#include <cstring>
#include "inflate.h"

namespace pmtiles {
static uint64_t u64(const uint8_t* p) { uint64_t v; memcpy(&v, p, 8); return v; }
static int32_t i32(const uint8_t* p) { int32_t v; memcpy(&v, p, 4); return v; }

uint64_t tileId(int z, uint32_t x, uint32_t y) {
  uint64_t base = ((1ull << (2 * z)) - 1) / 3, d = 0;
  for (uint32_t s = z ? 1u << (z - 1) : 0; s; s >>= 1) {
    uint32_t rx = (x & s) ? 1 : 0, ry = (y & s) ? 1 : 0;
    d += (uint64_t)s * s * ((3 * rx) ^ ry);
    if (!ry) {
      if (rx) { x = s - 1 - (x & (s - 1)); y = s - 1 - (y & (s - 1)); }
      std::swap(x, y);
    }
  }
  return base + d;
}

bool parseHeader(const uint8_t* b, size_t n, Header& h) {
  if (n < 127 || memcmp(b, "PMTiles\x03", 8)) return false;
  h.rootOff = u64(b + 8); h.rootLen = u64(b + 16); h.metaOff = u64(b + 24); h.metaLen = u64(b + 32);
  h.leafOff = u64(b + 40); h.leafLen = u64(b + 48); h.dataOff = u64(b + 56); h.dataLen = u64(b + 64);
  h.dirCompression = b[97]; h.tileCompression = b[98]; h.tileType = b[99];
  h.minZoom = b[100]; h.maxZoom = b[101];
  h.minLon = i32(b + 102) / 1e7; h.minLat = i32(b + 106) / 1e7;
  h.maxLon = i32(b + 110) / 1e7; h.maxLat = i32(b + 114) / 1e7;
  return h.maxZoom < 24;
}

static bool varint(const uint8_t*& p, const uint8_t* e, uint64_t& v) {
  v = 0;
  for (int s = 0; p < e && s < 64; s += 7) {
    uint8_t c = *p++;
    v |= (uint64_t)(c & 127) << s;
    if (!(c & 128)) return true;
  }
  return false;
}

bool parseDirectory(const uint8_t* b, size_t n, std::vector<Entry>& out) {
  const uint8_t *p = b, *e = b + n;
  uint64_t cnt, v, id = 0;
  if (!varint(p, e, cnt) || cnt == 0 || cnt > n) return false;
  out.resize(cnt);
  for (auto& x : out) { if (!varint(p, e, v)) return false; x.id = id += v; }
  for (auto& x : out) { if (!varint(p, e, v)) return false; x.run = (uint32_t)v; }
  for (auto& x : out) { if (!varint(p, e, v)) return false; x.len = (uint32_t)v; }
  for (size_t i = 0; i < cnt; i++) {
    if (!varint(p, e, v)) return false;
    if (v == 0 && i == 0) return false;
    out[i].off = v ? v - 1 : out[i - 1].off + out[i - 1].len;
  }
  return true;
}

bool Reader::loadDir(uint64_t off, uint32_t len, std::vector<Entry>& out) {
  if (len == 0 || len > (4u << 20)) return false;
  std::vector<uint8_t> raw(len), dec;
  if (!src_->read(off, len, raw.data())) return false;
  if (header.dirCompression == 2) {
    if (!gunzip(raw.data(), raw.size(), dec)) return false;
    raw.swap(dec);
  } else if (header.dirCompression != 1) {
    return false;
  }
  return parseDirectory(raw.data(), raw.size(), out);
}

bool Reader::open(Source* s) {
  src_ = s;
  failed_ = false;
  for (auto& l : leaves_) l = Leaf();
  uint8_t b[127];
  return s->read(0, 127, b) && parseHeader(b, 127, header) && loadDir(header.rootOff, (uint32_t)header.rootLen, root_);
}

bool Reader::find(int z, uint32_t x, uint32_t y, uint64_t& off, uint32_t& len) {
  uint64_t id = tileId(z, x, y);
  const std::vector<Entry>* dir = &root_;
  failed_ = false;
  for (int depth = 0; depth < 4; depth++) {
    auto it = std::upper_bound(dir->begin(), dir->end(), id, [](uint64_t v, const Entry& e) { return v < e.id; });
    if (it == dir->begin()) return false;
    --it;
    if (it->run) {
      if (id >= it->id + it->run) return false;
      off = header.dataOff + it->off;
      len = it->len;
      return true;
    }
    uint64_t lo = header.leafOff + it->off;
    Leaf* pick = &leaves_[0];
    bool hit = false;
    for (auto& l : leaves_) {
      if (l.off == lo) { pick = &l; hit = true; break; }
      if (l.used < pick->used) pick = &l;
    }
    if (!hit) {
      uint32_t ll = it->len;
      pick->off = ~0ull;
      if (!loadDir(lo, ll, pick->e)) { failed_ = true; return false; }
      pick->off = lo;
    }
    pick->used = ++tick_;
    dir = &pick->e;
  }
  return false;
}

bool Reader::readTile(int z, uint32_t x, uint32_t y, std::vector<uint8_t>& out) {
  uint64_t off; uint32_t len;
  if (!find(z, x, y, off, len) || len == 0 || len > (3u << 20)) return false;
  std::vector<uint8_t> raw(len);
  if (!src_->read(off, len, raw.data())) { failed_ = true; return false; }
  if (header.tileCompression == 2) return gunzip(raw.data(), len, out);
  out.swap(raw);
  return true;
}

static void put(std::vector<uint8_t>& o, uint64_t v) {
  while (v > 127) { o.push_back((uint8_t)(v | 128)); v >>= 7; }
  o.push_back((uint8_t)v);
}
static std::vector<uint8_t> serialize(const Entry* e, size_t n) {
  std::vector<uint8_t> o;
  o.reserve(n * 8);
  put(o, n);
  uint64_t last = 0;
  for (size_t i = 0; i < n; i++) { put(o, e[i].id - last); last = e[i].id; }
  for (size_t i = 0; i < n; i++) put(o, e[i].run);
  for (size_t i = 0; i < n; i++) put(o, e[i].len);
  for (size_t i = 0; i < n; i++)
    put(o, i && e[i].off == e[i - 1].off + e[i - 1].len ? 0 : e[i].off + 1);
  return o;
}

std::vector<uint8_t> buildPrefix(const std::vector<Entry>& en, Header h, const std::string& meta) {
  std::vector<uint8_t> root, leaves;
  constexpr size_t kLeaf = 1024;
  if (en.size() <= kLeaf) {
    root = serialize(en.data(), en.size());
  } else {
    std::vector<Entry> r;
    for (size_t i = 0; i < en.size(); i += kLeaf) {
      auto l = serialize(&en[i], std::min(kLeaf, en.size() - i));
      r.push_back({en[i].id, leaves.size(), (uint32_t)l.size(), 0});
      leaves.insert(leaves.end(), l.begin(), l.end());
    }
    root = serialize(r.data(), r.size());
  }
  std::vector<uint8_t> o(127, 0);
  memcpy(o.data(), "PMTiles\x03", 8);
  auto w64 = [&](int p, uint64_t v) { memcpy(&o[p], &v, 8); };
  auto w32 = [&](int p, double v) { int32_t i = (int32_t)(v * 1e7); memcpy(&o[p], &i, 4); };
  h.rootOff = 127; h.rootLen = root.size();
  h.metaOff = h.rootOff + h.rootLen; h.metaLen = meta.size();
  h.leafOff = h.metaOff + h.metaLen; h.leafLen = leaves.size();
  h.dataOff = h.leafOff + h.leafLen;
  w64(8, h.rootOff); w64(16, h.rootLen); w64(24, h.metaOff); w64(32, h.metaLen);
  w64(40, h.leafOff); w64(48, h.leafLen); w64(56, h.dataOff); w64(64, h.dataLen);
  w64(72, en.size()); w64(80, en.size()); w64(88, en.size());
  o[96] = 0; o[97] = 1; o[98] = h.tileCompression; o[99] = h.tileType; o[100] = h.minZoom; o[101] = h.maxZoom;
  w32(102, h.minLon); w32(106, h.minLat); w32(110, h.maxLon); w32(114, h.maxLat);
  o[118] = h.maxZoom;
  w32(119, (h.minLon + h.maxLon) / 2); w32(123, (h.minLat + h.maxLat) / 2);
  o.insert(o.end(), root.begin(), root.end());
  o.insert(o.end(), meta.begin(), meta.end());
  o.insert(o.end(), leaves.begin(), leaves.end());
  return o;
}
}  // namespace pmtiles
