// MD5 (RFC 1321). Only used because it is the one checksum the ESP32 ROM loader can compute.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
inline std::string md5Hex(const uint8_t* d, size_t n) {
  static const int rot[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
  uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476}, k[64];
  for (int i = 0; i < 64; i++) k[i] = (uint32_t)std::floor(std::fabs(std::sin(i + 1.0)) * 4294967296.0);
  std::vector<uint8_t> m(d, d + n);
  m.push_back(0x80);
  while (m.size() % 64 != 56) m.push_back(0);
  for (int i = 0; i < 8; i++) m.push_back((uint8_t)((uint64_t)n * 8 >> (8 * i)));
  for (size_t o = 0; o < m.size(); o += 64) {
    uint32_t w[16], a = h[0], b = h[1], c = h[2], e = h[3];
    for (int i = 0; i < 16; i++) w[i] = m[o + i * 4] | m[o + i * 4 + 1] << 8 | m[o + i * 4 + 2] << 16 | (uint32_t)m[o + i * 4 + 3] << 24;
    for (int i = 0; i < 64; i++) {
      uint32_t f = i < 16 ? (b & c) | (~b & e) : i < 32 ? (e & b) | (~e & c) : i < 48 ? b ^ c ^ e : c ^ (b | ~e);
      int g = i < 16 ? i : i < 32 ? (5 * i + 1) % 16 : i < 48 ? (3 * i + 5) % 16 : 7 * i % 16, r = rot[i / 16][i % 4];
      f += a + k[i] + w[g];
      a = e; e = c; c = b; b += f << r | f >> (32 - r);
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += e;
  }
  char s[33];
  for (int i = 0; i < 16; i++) snprintf(s + i * 2, 3, "%02x", h[i / 4] >> (8 * (i % 4)) & 255);
  return s;
}
