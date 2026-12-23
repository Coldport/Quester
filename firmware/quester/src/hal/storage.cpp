#include <esp_heap_caps.h>
#include <fcntl.h>
#include <mutex>
#include <unistd.h>
#include "storage.h"
#include <Arduino.h>
#include <LittleFS.h>
#include <SD_MMC.h>
#include <driver/sdmmc_host.h>
#include <sdmmc_cmd.h>
#include <algorithm>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace storage {
static bool sdOk = false, sdBad = false, intOk = false;
static const char* kDirs[] = {"maps", "tracks", "voice", "routes"};
static void makeDirs(const std::string& r) { for (auto d : kDirs) mkdir((r + "/" + d).c_str(), 0775); }

static bool mount(bool format) {
  SD_MMC.end();
  SD_MMC.setPins(2, 1, 3);
  sdOk = SD_MMC.begin("/sd", true, format, SDMMC_FREQ_HIGHSPEED, 12) && SD_MMC.cardType() != CARD_NONE;
  if (sdOk) makeDirs("/sd");
  return sdOk;
}
bool mountSd() {
  if (mount(false)) { sdBad = false; return true; }
  // Distinguish an empty slot from an unreadable card by talking to the card directly.
  sdmmc_host_t h = SDMMC_HOST_DEFAULT();
  sdmmc_slot_config_t s = SDMMC_SLOT_CONFIG_DEFAULT();
  s.clk = GPIO_NUM_2; s.cmd = GPIO_NUM_1; s.d0 = GPIO_NUM_3; s.width = 1;
  s.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
  sdBad = false;
  if (sdmmc_host_init() == ESP_OK) {
    static sdmmc_card_t card;
    if (sdmmc_host_init_slot(SDMMC_HOST_SLOT_1, &s) == ESP_OK) sdBad = sdmmc_card_init(&h, &card) == ESP_OK;
    sdmmc_host_deinit();
  }
  return false;
}
bool formatSd() { bool ok = mount(true); if (ok) sdBad = false; return ok; }
void begin() {
  intOk = LittleFS.begin(true, "/int", 12, "storage");
  if (intOk) makeDirs("/int");
  mountSd();
}
bool sdReady() { return sdOk; }
bool sdPresentUnreadable() { return sdBad; }
uint64_t total(Where w) { return w == Where::Sd ? (sdOk ? SD_MMC.totalBytes() : 0) : intOk ? LittleFS.totalBytes() : 0; }
uint64_t freeBytes(Where w) {
  if (w == Where::Sd) return sdOk ? SD_MMC.totalBytes() - SD_MMC.usedBytes() : 0;
  return intOk ? LittleFS.totalBytes() - LittleFS.usedBytes() : 0;
}
std::string root(Where w) { return w == Where::Sd ? "/sd" : "/int"; }

std::vector<FileInfo> list(const char* dir, const char* ext) {
  std::vector<FileInfo> out;
  for (Where w : {Where::Sd, Where::Internal}) {
    if (w == Where::Sd ? !sdOk : !intOk) continue;
    std::string base = root(w) + "/" + dir;
    DIR* d = opendir(base.c_str());
    if (!d) continue;
    while (dirent* e = readdir(d)) {
      std::string n = e->d_name;
      size_t x = strlen(ext);
      if (n[0] == '.' || n.size() <= x || strcasecmp(n.c_str() + n.size() - x, ext)) continue;
      struct stat st;
      std::string p = base + "/" + n;
      if (stat(p.c_str(), &st) || S_ISDIR(st.st_mode)) continue;
      out.push_back({p, n.substr(0, n.size() - x), (uint64_t)st.st_size, w});
    }
    closedir(d);
  }
  std::sort(out.begin(), out.end(), [](const FileInfo& a, const FileInfo& b) { return a.name > b.name; });
  return out;
}
static constexpr size_t kBounce = 8192;
static uint8_t* bounce = nullptr;
static std::mutex bounceMx;
static bool ready() { if (!bounce) bounce = (uint8_t*)heap_caps_aligned_alloc(64, kBounce, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL); return bounce; }
bool writeAll(int fd, const void* data, size_t n) {
  std::lock_guard<std::mutex> g(bounceMx);
  auto* p = (const uint8_t*)data;
  while (n) {
    size_t k = std::min(n, kBounce);
    if (ready()) memcpy(bounce, p, k);
    if (write(fd, bounce ? bounce : p, k) != (ssize_t)k) return false;
    p += k; n -= k;
  }
  return true;
}
bool readAt(int fd, uint64_t off, void* data, size_t n) {
  std::lock_guard<std::mutex> g(bounceMx);
  auto* p = (uint8_t*)data;
  while (n) {
    size_t k = std::min(n, kBounce - (size_t)(off % 512));  // end on a sector edge
    if (lseek(fd, (off_t)off, SEEK_SET) < 0 || read(fd, ready() ? bounce : p, k) != (ssize_t)k) return false;
    if (bounce) memcpy(p, bounce, k);
    p += k; off += k; n -= k;
  }
  return true;
}
bool remove(const std::string& p) { return unlink(p.c_str()) == 0; }
std::string cleanName(const std::string& s) {
  std::string o;
  for (char c : s) {
    if (isalnum((unsigned char)c) || c == '-' || c == '_') o += c;
    else if (c == ' ' || c == '.' || c == ',') { if (!o.empty() && o.back() != ' ') o += ' '; }
    if (o.size() >= 28) break;
  }
  while (!o.empty() && o.back() == ' ') o.pop_back();
  return o.empty() ? "map" : o;
}
}  // namespace storage
