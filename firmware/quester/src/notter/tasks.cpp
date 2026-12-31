#include "tasks.h"
#include <Arduino.h>
#include <esp_random.h>
#include <unistd.h>
#include <cstring>
#include <ctime>
#include <mutex>
#include "notes.h"
namespace notter::tasks {
namespace {
struct Item { face::Task t; bool changed = false; long at = 0; };
std::vector<Item> items;
int over = 0;
uint32_t sum = 0, version = 0;
std::mutex mx;  // the screen and the cable run on different cores
std::string path() { const std::string d = notes::folder(); return d.empty() ? "" : d + "/tasks.txt"; }
// First line: crc and how many did not fit. Then id, state, kind, changed, time, text, separated by tabs.
bool store(const std::vector<Item>& v, uint32_t crc, int more) {
  const std::string p = path(), tmp = p + ".new";
  if (p.empty()) return false;
  std::string s = std::to_string((unsigned long)crc) + "\t" + std::to_string(more) + "\n";
  for (auto& i : v) s += i.t.id + "\t" + i.t.state + "\t" + (i.t.ongoing ? "o" : "d") + "\t" + (i.changed ? "1" : "0") + "\t" + std::to_string(i.at) + "\t" + i.t.text + "\n";
  FILE* f = fopen(tmp.c_str(), "wb");
  if (!f) return false;
  bool ok = fwrite(s.data(), 1, s.size(), f) == s.size() && fflush(f) == 0 && fsync(fileno(f)) == 0;
  ok = fclose(f) == 0 && ok;
  if (!ok) return false;
  if (rename(tmp.c_str(), p.c_str()) == 0) return true;
  unlink(p.c_str());  // FAT does not replace an existing file; begin() finds the .new one if power fails here
  return rename(tmp.c_str(), p.c_str()) == 0;
}
std::vector<std::string> split(const std::string& l, size_t n) {
  std::vector<std::string> v;
  size_t a = 0;
  while (v.size() + 1 < n) { const size_t b = l.find('\t', a); if (b == std::string::npos) break; v.push_back(l.substr(a, b - a)); a = b + 1; }
  v.push_back(l.substr(a));
  return v;
}
template <class F> void eachLine(const std::string& s, F f) { for (size_t a = 0; a < s.size();) { size_t b = s.find('\n', a); if (b == std::string::npos) b = s.size(); f(s.substr(a, b - a)); a = b + 1; } }
bool stateOk(char c) { return c && strchr("tpbd", c); }
}  // namespace
void begin() {
  std::lock_guard<std::mutex> g(mx);
  version = esp_random();  // so that a laptop talking across a restart notices it
  const std::string p = path();
  if (p.empty()) return;
  if (access(p.c_str(), F_OK) && !access((p + ".new").c_str(), F_OK)) rename((p + ".new").c_str(), p.c_str());
  std::string s; char b[512]; size_t n;
  FILE* f = fopen(p.c_str(), "rb");
  if (!f) return;
  while ((n = fread(b, 1, sizeof b, f)) > 0 && s.size() < 64000) s.append(b, n);
  fclose(f);
  bool head = true;
  eachLine(s, [&](const std::string& l) {
    if (head) { head = false; auto v = split(l, 2); sum = strtoul(v[0].c_str(), nullptr, 10); over = v.size() > 1 ? atoi(v[1].c_str()) : 0; return; }
    auto v = split(l, 6);
    if (v.size() != 6 || v[1].size() != 1 || !stateOk(v[1][0])) return;
    Item i; i.t.id = v[0]; i.t.state = v[1][0]; i.t.ongoing = v[2] == "o"; i.changed = v[3] == "1"; i.at = atol(v[4].c_str()); i.t.text = v[5];
    items.push_back(i);
  });
}
std::vector<face::Task> list(int& more) { std::lock_guard<std::mutex> g(mx); std::vector<face::Task> v; for (auto& i : items) v.push_back(i.t); more = over; return v; }
uint32_t rev() { std::lock_guard<std::mutex> g(mx); return version; }
uint32_t crc() { std::lock_guard<std::mutex> g(mx); return sum; }
int changed() { std::lock_guard<std::mutex> g(mx); int n = 0; for (auto& i : items) n += i.changed; return n; }
bool set(const std::string& id, char state) {
  std::lock_guard<std::mutex> g(mx);
  if (!stateOk(state)) return false;
  auto v = items;
  for (auto& i : v) if (i.t.id == id) {
    if (i.t.state == state) return true;
    const time_t now = time(nullptr);
    i.t.state = state; i.changed = true; i.at = now > notes::kClockValid ? (long)now : 0;
    if (!store(v, sum, over)) return false;
    items = v; version++;
    return true;
  }
  return false;
}
std::string changesJson() {
  std::lock_guard<std::mutex> g(mx);
  std::string o = "{\"rev\":" + std::to_string((unsigned long)version) + ",\"changes\":[";
  bool first = true;
  for (auto& i : items) if (i.changed) { o += std::string(first ? "" : ",") + "{\"id\":\"" + i.t.id + "\",\"state\":\"" + i.t.state + "\",\"at\":" + std::to_string(i.at) + "}"; first = false; }
  return o + "]}\n";
}
// Body: how many did not fit, then one line per task: id, state, kind, text.
bool replace(const std::string& body, uint32_t crc, uint32_t rev) {
  std::vector<Item> v;
  int more = 0;
  bool head = true, good = true;
  eachLine(body, [&](const std::string& l) {
    if (head) { head = false; more = atoi(l.c_str()); return; }
    auto p = split(l, 4);
    if (p.size() != 4 || p[1].size() != 1 || !stateOk(p[1][0]) || p[0].empty() || p[0].find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != std::string::npos) { good = false; return; }
    Item i; i.t.id = p[0]; i.t.state = p[1][0]; i.t.ongoing = p[2] == "o"; i.t.text = p[3];
    v.push_back(i);
  });
  std::lock_guard<std::mutex> g(mx);
  if (!good || rev != version || !store(v, crc, more)) return false;
  items = v; sum = crc; over = more; version++;
  return true;
}
}  // namespace notter::tasks
