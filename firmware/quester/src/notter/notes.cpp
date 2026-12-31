#include "notes.h"
#include <Arduino.h>
#include <dirent.h>
#include <esp_random.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <ctime>
#include <mutex>
#include "../core/wav.h"
#include "../hal/storage.h"
namespace notter::notes {
namespace {
using storage::Where;
struct File { std::string name; uint32_t size; };
std::atomic<int> count{-1};
std::atomic<uint32_t> changes{0};
std::vector<std::string> roots() {
  std::vector<std::string> r;
  for (Where w : {Where::Sd, Where::Internal}) if (storage::total(w)) r.push_back(storage::root(w) + "/notter");
  return r;
}
void makeDirs(const std::string& r) { for (const char* d : {"", "/new", "/old"}) mkdir((r + d).c_str(), 0775); }
bool ends(const std::string& n, const char* x) { const size_t k = strlen(x); return n.size() > k && n[0] != '.' && n.compare(n.size() - k, k, x) == 0; }
bool safe(const std::string& n) { return ends(n, ".wav") && n.size() < 60 && n.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-.") == std::string::npos && n.find("..") == std::string::npos; }
std::vector<File> scan(const std::string& dir, const char* ext) {
  std::vector<File> v;
  DIR* d = opendir(dir.c_str());
  if (!d) return v;
  while (dirent* e = readdir(d)) {
    const std::string n = e->d_name;
    struct stat st;
    if (ends(n, ext) && !stat((dir + "/" + n).c_str(), &st)) v.push_back({n, (uint32_t)st.st_size});
  }
  closedir(d);
  std::sort(v.begin(), v.end(), [](const File& a, const File& b) { return a.name < b.name; });
  return v;
}
void rescue(const std::string& root) {
  for (auto& n : scan(root + "/new", ".part")) {
    const std::string p = root + "/new/" + n.name;
    if (n.size < wav::kHeader + wav::kRate) { unlink(p.c_str()); continue; }  // under half a second
    if (FILE* f = fopen(p.c_str(), "r+b")) {
      uint8_t h[wav::kHeader];
      wav::header(h, (n.size - wav::kHeader) & ~1u);
      const bool ok = fwrite(h, 1, sizeof h, f) == sizeof h;
      if (fclose(f) == 0 && ok) rename(p.c_str(), (p.substr(0, p.size() - 5) + ".wav").c_str());
    }
  }
}
// Seconds since 1970 (UTC), or "unset" when the clock was never set, and a random part so that names never repeat.
std::string newName(time_t t) {
  char n[48];
  if (t > kClockValid) snprintf(n, sizeof n, "n%010lu_%08lx", (unsigned long)t, (unsigned long)esp_random());
  else snprintf(n, sizeof n, "unset%05lu_%08lx", (unsigned long)(millis() / 1000), (unsigned long)esp_random());
  return n;
}
void prune(Where w) {  // only notes the laptop has confirmed, oldest first
  const std::string dir = storage::root(w) + "/notter/old";
  const uint64_t want = w == Where::Sd ? 200ull << 20 : 6ull << 20;
  if (storage::freeBytes(w) >= want) return;
  for (auto& n : scan(dir, ".wav")) { unlink((dir + "/" + n.name).c_str()); if (storage::freeBytes(w) >= want) return; }
}
}  // namespace

void begin() { for (auto& r : roots()) { makeDirs(r); rescue(r); } }
bool create(std::string& part, std::string& final, uint64_t& room) {
  const Where w = storage::sdReady() ? Where::Sd : Where::Internal;
  prune(w);
  room = storage::freeBytes(w);
  if (room < (2u << 20)) return false;
  room -= 1u << 20;
  const std::string root = storage::root(w) + "/notter";
  makeDirs(root);  // the card may have been changed or formatted since the start
  const std::string n = root + "/new/" + newName(time(nullptr));
  final = n + ".wav"; part = n + ".part";
  return true;
}
std::vector<Kept> kept(size_t max) {
  std::vector<Kept> v;
  for (auto& r : roots()) for (const char* d : {"/new", "/old"}) for (auto& n : scan(r + d, ".wav")) v.push_back({n.name, n.size, d[1] == 'o'});
  std::sort(v.begin(), v.end(), [](const Kept& a, const Kept& b) { return a.name > b.name; });
  if (v.size() > max) v.resize(max);
  return v;
}
std::string path(const std::string& n) {
  if (!safe(n)) return "";
  for (auto& r : roots()) for (const char* d : {"/new/", "/old/"}) if (access((r + d + n).c_str(), F_OK) == 0) return r + d + n;
  return "";
}
static std::mutex filesMx;  // the screen and the cable
static std::string held;
Hold::Hold(const std::string& n) { std::lock_guard<std::mutex> g(filesMx); held = n; }
Hold::~Hold() { std::lock_guard<std::mutex> g(filesMx); held.clear(); }
Erase erase(const std::string& n, bool evenUnsynced) {
  if (!safe(n)) return Erase::Failed;
  std::lock_guard<std::mutex> g(filesMx);
  if (held == n) return Erase::Sending;
  bool ok = true;
  for (auto& r : roots()) for (const char* d : {"/new/", "/old/"}) {
    const std::string p = r + d + n;
    if ((d[1] == 'o' || evenUnsynced) && access(p.c_str(), F_OK) == 0 && unlink(p.c_str())) ok = false;
  }
  changed();
  return ok ? Erase::Gone : Erase::Failed;
}
std::vector<Fresh> unsynced() {
  std::vector<Fresh> v;
  for (auto& r : roots()) for (auto& n : scan(r + "/new", ".wav")) if (safe(n.name)) v.push_back({n.name, n.size});
  return v;
}
std::string find(const std::string& n) {
  if (safe(n)) for (auto& r : roots()) if (access((r + "/new/" + n).c_str(), F_OK) == 0) return r + "/new/" + n;
  return "";
}
bool confirm(const std::string& n, uint32_t size) {
  std::lock_guard<std::mutex> g(filesMx);
  const std::string p = find(n);
  struct stat st;
  if (p.empty() || stat(p.c_str(), &st) || (uint32_t)st.st_size != size) return false;
  std::string to = p;
  to.replace(to.rfind("/new/"), 5, "/old/");
  mkdir(to.substr(0, to.rfind('/')).c_str(), 0775);
  unlink(to.c_str());
  const bool ok = rename(p.c_str(), to.c_str()) == 0;
  changed();
  return ok;
}
bool import(const std::string& from, time_t made) {
  for (auto& r : roots()) {
    if (from.compare(0, r.rfind('/') + 1, r, 0, r.rfind('/') + 1)) continue;
    makeDirs(r);
    const bool ok = rename(from.c_str(), (r + "/new/" + newName(made) + ".wav").c_str()) == 0;
    changed();
    return ok;
  }
  return false;
}
std::string folder() { auto r = roots(); return r.empty() ? "" : r[0]; }
int waiting() {
  if (count < 0) { int n = 0; for (auto& r : roots()) n += (int)scan(r + "/new", ".wav").size(); count = n; }
  return count;
}
void changed() { count = -1; changes++; }
uint32_t version() { return changes; }
long madeAt(const std::string& n) { long t = 0; return sscanf(n.c_str(), "n%10ld_", &t) == 1 ? t : 0; }
}  // namespace notter::notes
