// The encrypted connection between device and laptop on Wi-Fi. Both sides have the same 32 byte key, given to the device over USB.
// Client sends "NTR1" and 16 random bytes, the server answers with 16 random bytes. Each direction then has its own keys.
// Every record: length (2 bytes), AES-256-CTR ciphertext, first 16 bytes of HMAC-SHA256 over record number, length and ciphertext.
// A record that was changed, repeated, left out or made with another key does not open, and the connection is closed.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#ifdef __APPLE__
#include <CommonCrypto/CommonCrypto.h>
#else
#include <mbedtls/aes.h>
#include <mbedtls/md.h>
#endif
namespace secure {
constexpr int kPort = 7461;
constexpr size_t kMost = 8192, kHead = 2, kTag = 16;
struct Part { const void* p; size_t n; };
inline void hmac(const uint8_t key[32], const Part* v, size_t count, uint8_t out[32]) {
#ifdef __APPLE__
  CCHmacContext c; CCHmacInit(&c, kCCHmacAlgSHA256, key, 32);
  for (size_t i = 0; i < count; i++) CCHmacUpdate(&c, v[i].p, v[i].n);
  CCHmacFinal(&c, out);
#else
  mbedtls_md_context_t c; mbedtls_md_init(&c);
  mbedtls_md_setup(&c, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1);
  mbedtls_md_hmac_starts(&c, key, 32);
  for (size_t i = 0; i < count; i++) mbedtls_md_hmac_update(&c, (const uint8_t*)v[i].p, v[i].n);
  mbedtls_md_hmac_finish(&c, out); mbedtls_md_free(&c);
#endif
}
inline bool ctr(const uint8_t key[32], uint64_t number, const uint8_t* in, size_t n, uint8_t* out) {
  uint8_t iv[16] = {};  // record number, then the block counter: never the same twice for one key
  for (int i = 0; i < 8; i++) iv[i] = (uint8_t)(number >> (56 - 8 * i));
#ifdef __APPLE__
  CCCryptorRef c = nullptr;
  if (CCCryptorCreateWithMode(kCCEncrypt, kCCModeCTR, kCCAlgorithmAES, ccNoPadding, iv, key, 32, nullptr, 0, 0, kCCModeOptionCTR_BE, &c) != kCCSuccess) return false;
  size_t k = 0;
  const bool ok = CCCryptorUpdate(c, in, n, out, n, &k) == kCCSuccess && k == n;
  CCCryptorRelease(c);
  return ok;
#else
  mbedtls_aes_context c; mbedtls_aes_init(&c);
  size_t at = 0; uint8_t rest[16];
  const bool ok = mbedtls_aes_setkey_enc(&c, key, 256) == 0 && mbedtls_aes_crypt_ctr(&c, n, &at, iv, rest, in, out) == 0;
  mbedtls_aes_free(&c);
  return ok;
#endif
}
class Session {
 public:
  void begin(const uint8_t key[32], const uint8_t client[16], const uint8_t server[16], bool isClient) {
    auto derive = [&](const char* name, uint8_t out[32]) { const Part p[] = {{name, 7}, {client, 16}, {server, 16}}; hmac(key, p, 3, out); };
    derive("c2s-enc", isClient ? outKey_ : inKey_); derive("c2s-mac", isClient ? outMac_ : inMac_);
    derive("s2c-enc", isClient ? inKey_ : outKey_); derive("s2c-mac", isClient ? inMac_ : outMac_);
    outNo_ = inNo_ = 0;
  }
  // out needs n + 18 bytes. Returns the size of the record.
  size_t seal(const void* p, size_t n, uint8_t* out) {
    if (!n || n > kMost) return 0;
    out[0] = (uint8_t)n; out[1] = (uint8_t)(n >> 8);
    if (!ctr(outKey_, outNo_, (const uint8_t*)p, n, out + kHead)) return 0;
    uint8_t t[32]; tag(outMac_, outNo_++, out, n, t);
    memcpy(out + kHead + n, t, kTag);
    return kHead + n + kTag;
  }
  static size_t length(const uint8_t* head) { return head[0] | (size_t)head[1] << 8; }  // must be 1 to kMost
  // record: a whole one. Opens it in place; the text then starts at record + kHead.
  bool open(uint8_t* record) {
    const size_t n = length(record);
    uint8_t t[32]; tag(inMac_, inNo_, record, n, t);
    uint8_t diff = 0;
    for (size_t i = 0; i < kTag; i++) diff |= t[i] ^ record[kHead + n + i];
    return !diff && ctr(inKey_, inNo_++, record + kHead, n, record + kHead);
  }
 private:
  static void tag(const uint8_t key[32], uint64_t no, const uint8_t* record, size_t n, uint8_t out[32]) {
    uint8_t k[8]; for (int i = 0; i < 8; i++) k[i] = (uint8_t)(no >> (8 * i));
    const Part p[] = {{k, 8}, {record, kHead + n}}; hmac(key, p, 2, out);
  }
  uint8_t outKey_[32], outMac_[32], inKey_[32], inMac_[32];
  uint64_t outNo_ = 0, inNo_ = 0;
};
}  // namespace secure
