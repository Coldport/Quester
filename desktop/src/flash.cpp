#include "flash.h"
#include <zlib.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include "../../firmware/quester/src/core/version.h"
#include "md5.h"
#include "serial.h"

// Protocol: https://docs.espressif.com/projects/esptool/en/latest/esp32s3/advanced-topics/serial-protocol.html
namespace flash {
static void put32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; i++) v.push_back((uint8_t)(x >> (8 * i))); }
static std::vector<uint8_t> words(std::initializer_list<uint32_t> w) { std::vector<uint8_t> v; for (auto x : w) put32(v, x); return v; }
static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

Firmware load(const std::string& path) {
  Firmware f;
  FILE* h = fopen(path.c_str(), "rb");
  if (!h) { f.error = "Could not open that file"; return f; }
  fseek(h, 0, SEEK_END); long n = ftell(h); rewind(h);
  if (n > (long)kAppAt + 100000 && n <= 16 << 20) { f.image.resize((size_t)n); if (fread(f.image.data(), 1, (size_t)n, h) != (size_t)n) f.image.clear(); }
  fclose(h);
  auto& b = f.image;
  auto s3 = [&](size_t at) { return b[at] == 0xE9 && b[at + 12] == 9 && b[at + 13] == 0; };  // image header, chip id ESP32-S3
  static const char mark[] = QUESTER_MARK;
  if (!b.empty() && s3(0) && s3(kAppAt) && b[0x8000] == 0xAA && b[0x8001] == 0x50) {
    auto it = std::search(b.begin() + kAppAt, b.end(), mark, mark + sizeof mark - 1);
    if (it != b.end()) for (it += sizeof mark - 1; it != b.end() && *it != ';' && f.version.size() < 15; ++it) f.version += (char)*it;
  }
  if (f.version.empty()) { f.error = "That is not a Quester firmware file"; b.clear(); }
  return f;
}
int compare(const std::string& a, const std::string& b) {
  int x[3] = {}, y[3] = {};
  sscanf(a.c_str(), "%d.%d.%d", x, x + 1, x + 2); sscanf(b.c_str(), "%d.%d.%d", y, y + 1, y + 2);
  for (int i = 0; i < 3; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
  return 0;
}

struct Rom {
  enum { Sync = 0x08, WriteReg = 0x09, ReadReg = 0x0A, SpiParams = 0x0B, SpiAttach = 0x0D, DeflBegin = 0x10, DeflData = 0x11, Md5 = 0x13 };
  serial::Port tty;
  uint8_t in[4096]; size_t at = 0, have = 0;
  bool open(const std::string& port) { at = have = 0; return tty.open(port); }
  void enterLoader() {  // the USB block turns this DTR/RTS pattern into "reset with BOOT held"
    tty.rts(false); tty.dtr(false); sleepMs(100);
    tty.dtr(true); tty.rts(false); sleepMs(100);
    tty.rts(true); tty.dtr(false); tty.rts(true); sleepMs(100);
    tty.dtr(false); tty.rts(false);
  }
  void restart() { tty.dtr(false); tty.rts(true); sleepMs(200); tty.rts(false); sleepMs(200); }
  bool send(const std::vector<uint8_t>& p) {
    std::vector<uint8_t> o{0xC0};  // SLIP framing
    for (uint8_t c : p) { if (c == 0xC0) { o.push_back(0xDB); o.push_back(0xDC); } else if (c == 0xDB) { o.push_back(0xDB); o.push_back(0xDD); } else o.push_back(c); }
    o.push_back(0xC0);
    return tty.write(o.data(), o.size(), 3000);
  }
  int byte(std::chrono::steady_clock::time_point end) {
    if (at == have) {
      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()).count();
      if (ms <= 0) return -1;
      int k = tty.read(in, sizeof in, (int)ms);
      if (k <= 0) return -1;
      at = 0; have = (size_t)k;
    }
    return in[at++];
  }
  bool receive(std::vector<uint8_t>& p, std::chrono::steady_clock::time_point end) {
    int c;
    while ((c = byte(end)) != 0xC0) if (c < 0) return false;
    for (p.clear();;) {
      if ((c = byte(end)) < 0) return false;
      if (c == 0xC0) { if (p.empty()) continue; return true; }
      if (c == 0xDB) { c = byte(end); if (c < 0) return false; c = c == 0xDC ? 0xC0 : 0xDB; }
      p.push_back((uint8_t)c);
    }
  }
  // True when the loader answered with success. Its reply body, before the status bytes, goes to out.
  bool command(uint8_t op, const std::vector<uint8_t>& d, int ms, uint32_t check = 0, std::string* out = nullptr, uint32_t* val = nullptr) {
    std::vector<uint8_t> p{0, op, (uint8_t)d.size(), (uint8_t)(d.size() >> 8)};
    put32(p, check);
    p.insert(p.end(), d.begin(), d.end());
    if (!send(p)) return false;
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    size_t body = out ? 32 : 0;
    while (receive(p, end)) {
      if (p.size() < 8 || p[0] != 1 || p[1] != op) continue;
      if (val) memcpy(val, &p[4], 4);
      if (p.size() < 8 + body + 2 || p[8 + body]) return false;
      if (out) out->assign(p.begin() + 8, p.begin() + 8 + (long)body);
      return true;
    }
    return false;
  }
  bool poke(uint32_t a, uint32_t v, uint32_t mask = 0xFFFFFFFF) { return command(WriteReg, words({a, v, mask, 0}), 3000); }
  bool peek(uint32_t a, uint32_t& v) { return command(ReadReg, words({a}), 3000, 0, nullptr, &v); }
  bool connect(const std::string& port) {
    std::vector<uint8_t> hello{7, 7, 0x12, 0x20};
    hello.insert(hello.end(), 32, 0x55);
    for (int t = 0; t < 6; t++) {
      if (!open(port)) { sleepMs(500); continue; }
      enterLoader();
      sleepMs(t < 2 ? 100 : 500);
      for (int i = 0; i < 6; i++) if (command(Sync, hello, 150)) {
        std::vector<uint8_t> p;
        while (receive(p, std::chrono::steady_clock::now() + std::chrono::milliseconds(120))) {}  // it answers eight times
        return true;
      }
    }
    return false;
  }
  bool md5(uint32_t off, uint32_t n, std::string& h) { return command(Md5, words({off, n, 0, 0}), 5000 + (int)(n >> 7), 0, &h); }
};
std::string install(const std::string& port, const Firmware& fw, world::Progress* p) {
  struct Part { uint32_t at; std::vector<uint8_t> raw, zip; };
  std::vector<Part> parts;
  auto& b = fw.image;
  // App first and boot code last: if the cable is pulled the board can still be reached the same way.
  const uint32_t range[][2] = {{(uint32_t)kAppAt, (uint32_t)b.size()}, {0xE000, 0x10000}, {0x8000, 0x9000}, {0, 0x8000}};  // 0x9000 to 0xE000 holds settings
  uint64_t total = 0;
  for (auto& r : range) {
    Part q{r[0], {b.begin() + r[0], b.begin() + r[1]}, {}};
    if (!r[0]) while (q.raw.size() > 4096 && q.raw.back() == 0xFF) q.raw.pop_back();
    while (q.raw.size() % 4) q.raw.push_back(0xFF);
    uLongf n = compressBound(q.raw.size());
    q.zip.resize(n);
    if (compress2(q.zip.data(), &n, q.raw.data(), q.raw.size(), 9) != Z_OK) return "Could not prepare the firmware";
    q.zip.resize(n);
    total += n;
    parts.push_back(std::move(q));
  }
  if (p) { p->done = 0; p->total = total; }
  auto rom = std::make_unique<Rom>();
  if (!rom->connect(port)) return "Could not reach the board. Hold BOOT, tap RESET or replug the cable, then try again.";
  uint32_t chip = 0;
  if (!rom->peek(0x40001000, chip) || chip != 9) { rom->restart(); return "That board is not an ESP32-S3"; }
  // Watchdogs keep running from the old firmware and would reset the board half way.
  uint32_t swd = 0;
  bool ok = rom->poke(0x600080B0, 0x50D83AA1) && rom->poke(0x60008098, 0) && rom->poke(0x600080B0, 0) && rom->poke(0x600080B8, 0x8F1D312A) && rom->peek(0x600080B4, swd) &&
            rom->poke(0x600080B4, swd | 1u << 31) && rom->poke(0x600080B8, 0);
  ok = ok && rom->command(Rom::SpiAttach, words({0, 0}), 3000) && rom->command(Rom::SpiParams, words({0, 16 << 20, 65536, 4096, 256, 0xFFFF}), 3000);
  if (!ok) { rom->restart(); return "The board stopped answering. Nothing was changed."; }
  constexpr uint32_t kBlock = 1024;
  for (auto& q : parts) {
    const uint32_t n = (uint32_t)q.raw.size(), blocks = ((uint32_t)q.zip.size() + kBlock - 1) / kBlock;
    std::string want = md5Hex(q.raw.data(), n), got;
    if (rom->md5(q.at, n, got) && got == want) { if (p) p->done += q.zip.size(); continue; }  // already there
    static const char* lost = "The board stopped answering. Leave it plugged in and install again.";
    if (!rom->command(Rom::DeflBegin, words({(n + kBlock - 1) / kBlock * kBlock, blocks, kBlock, q.at, 0}), 10000 + (int)(n / 1024 * 30))) return lost;
    for (uint32_t i = 0; i < blocks; i++) {
      size_t o = i * kBlock, k = std::min<size_t>(kBlock, q.zip.size() - o);
      std::vector<uint8_t> d = words({(uint32_t)k, i, 0, 0});
      d.insert(d.end(), q.zip.begin() + (long)o, q.zip.begin() + (long)(o + k));
      uint32_t sum = 0xEF;
      for (size_t j = 0; j < k; j++) sum ^= q.zip[o + j];
      if (!rom->command(Rom::DeflData, d, 10000, sum)) return lost;
      if (p) p->done += k;
    }
    if (!rom->md5(q.at, n, got) || got != want) return "The board did not store the firmware correctly. Install again.";
  }
  rom->poke(0x6000812C, 0, 1);  // leave download mode
  rom->restart();
  return "";
}
}  // namespace flash
