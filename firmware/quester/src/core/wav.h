// The 44 byte header of a 16 kHz, 16 bit, mono WAV file.
#pragma once
#include <cstdint>
#include <cstring>
namespace wav {
constexpr uint32_t kRate = 16000, kHeader = 44;
inline void header(uint8_t* h, uint32_t data) {
  static const uint8_t k[kHeader] = {'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,0,0,0,0,0,0,0,0,2,0,16,0,'d','a','t','a',0,0,0,0};
  const uint32_t riff = data + 36, rate = kRate, bps = kRate * 2;
  memcpy(h, k, kHeader); memcpy(h + 4, &riff, 4); memcpy(h + 24, &rate, 4); memcpy(h + 28, &bps, 4); memcpy(h + 40, &data, 4);
}
inline uint32_t seconds(uint64_t fileSize) { return fileSize > kHeader ? (uint32_t)((fileSize - kHeader) / (kRate * 2)) : 0; }
}  // namespace wav
