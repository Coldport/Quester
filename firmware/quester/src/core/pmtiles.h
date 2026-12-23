// PMTiles v3 reader and writer. Works over any random-access byte source, so the same code
// reads a file on the SD card and the 140 GB planet archive over HTTP range requests.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace pmtiles {
struct Source {
  virtual ~Source() = default;
  virtual bool read(uint64_t off, uint32_t len, uint8_t* dst) = 0;
};

struct Header {
  uint64_t rootOff = 0, rootLen = 0, metaOff = 0, metaLen = 0, leafOff = 0, leafLen = 0, dataOff = 0, dataLen = 0;
  uint8_t dirCompression = 1, tileCompression = 2, tileType = 1, minZoom = 0, maxZoom = 0;
  double minLon = 0, minLat = 0, maxLon = 0, maxLat = 0;
};

struct Entry {
  uint64_t id, off;
  uint32_t len, run;  // run == 0 means the entry points at a leaf directory
};

uint64_t tileId(int z, uint32_t x, uint32_t y);
bool parseHeader(const uint8_t* b, size_t n, Header& h);
bool parseDirectory(const uint8_t* b, size_t n, std::vector<Entry>& out);

class Reader {
 public:
  bool open(Source* s);
  bool find(int z, uint32_t x, uint32_t y, uint64_t& off, uint32_t& len) { return findId(tileId(z, x, y), off, len); }
  bool findId(uint64_t id, uint64_t& off, uint32_t& len);  // absolute offset
  bool readTile(int z, uint32_t x, uint32_t y, std::vector<uint8_t>& raw);  // decompressed
  bool failed() const { return failed_; }  // a read error, as opposed to a missing tile
  Header header;

 private:
  bool loadDir(uint64_t off, uint32_t len, std::vector<Entry>& out);
  struct Leaf { uint64_t off = ~0ull; uint32_t used = 0; std::vector<Entry> e; };
  Source* src_ = nullptr;
  std::vector<Entry> root_;
#ifdef ESP_PLATFORM
  static constexpr int kLeaves = 4;
#else
  static constexpr int kLeaves = 96;
#endif
  Leaf leaves_[kLeaves];
  uint32_t tick_ = 0;
  bool failed_ = false;
};

// Everything that precedes the tile data. Entry offsets are relative to the data section.
std::vector<uint8_t> buildPrefix(const std::vector<Entry>& entries, Header h, const std::string& metadata);
}  // namespace pmtiles
