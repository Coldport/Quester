#include "inflate.h"
#include <cstdlib>
#ifdef ESP_PLATFORM
#include <rom/miniz.h>
static bool raw(const uint8_t* in, size_t n, uint8_t* out, size_t& outLen, bool zlib) {
  auto* d = (tinfl_decompressor*)malloc(sizeof(tinfl_decompressor));
  if (!d) return false;
  tinfl_init(d);
  size_t inLen = n;
  int flags = TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF | (zlib ? TINFL_FLAG_PARSE_ZLIB_HEADER : 0);
  tinfl_status st = tinfl_decompress(d, in, &inLen, out, out, &outLen, flags);
  free(d);
  return st == TINFL_STATUS_DONE;
}
#else
#include <zlib.h>
static bool raw(const uint8_t* in, size_t n, uint8_t* out, size_t& outLen, bool zl) {
  z_stream s{};
  if (inflateInit2(&s, zl ? 15 : -15) != Z_OK) return false;
  s.next_in = (Bytef*)in; s.avail_in = (uInt)n;
  s.next_out = out; s.avail_out = (uInt)outLen;
  int r = inflate(&s, Z_FINISH);
  outLen = s.total_out;
  inflateEnd(&s);
  return r == Z_STREAM_END;
}
#endif

bool gunzip(const uint8_t* in, size_t n, std::vector<uint8_t>& out, size_t maxOut) {
  if (n < 18 || in[0] != 0x1f || in[1] != 0x8b || in[2] != 8) return false;
  uint8_t flg = in[3];
  size_t p = 10;
  if (flg & 4) { p += 2 + in[p] + (in[p + 1] << 8); }
  if (flg & 8) { while (p < n && in[p]) p++; p++; }
  if (flg & 16) { while (p < n && in[p]) p++; p++; }
  if (flg & 2) p += 2;
  if (p + 8 >= n) return false;
  uint32_t size = in[n - 4] | in[n - 3] << 8 | in[n - 2] << 16 | (uint32_t)in[n - 1] << 24;
  if (size == 0 || size > maxOut) return false;
  out.resize(size);
  size_t got = size;
  return raw(in + p, n - p - 8, out.data(), got, false) && got == size;
}

bool zlibInflate(const uint8_t* in, size_t n, uint8_t* out, size_t outLen) {
  size_t got = outLen;
  return raw(in, n, out, got, true) && got == outLen;
}
