#include "places.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include "../core/geo.h"
#include "../hal/storage.h"
namespace places {
static std::vector<Place> list;
static bool loaded = false;
static std::string file() { return storage::root(storage::Where::Internal) + "/places.txt"; }
static void load() {
  if (loaded) return;
  loaded = true;
  FILE* f = fopen(file().c_str(), "r");
  if (!f) f = fopen((file() + ".new").c_str(), "r");  // the power went out between the two steps of write()
  if (!f) return;
  char l[200];
  while (fgets(l, sizeof l, f) && list.size() < kMax) {
    double la, lo; unsigned long t; int n = 0;
    l[strcspn(l, "\r\n")] = 0;
    if (sscanf(l, "%lf\t%lf\t%lu\t%n", &la, &lo, &t, &n) == 3 && n && l[n] && la >= -90 && la <= 90 && lo >= -180 && lo <= 180) list.push_back({l + n, la, lo, (uint32_t)t});
  }
  fclose(f);
}
static bool write() {  // to a new file first, so the old list survives a flat battery
  const std::string to = file(), tmp = to + ".new";
  FILE* f = fopen(tmp.c_str(), "w");
  if (!f) return false;
  bool ok = true;
  for (auto& p : list) ok &= fprintf(f, "%.7f\t%.7f\t%lu\t%s\n", p.lat, p.lon, (unsigned long)p.at, p.name.c_str()) > 0;
  ok &= !fflush(f) && !fsync(fileno(f));
  ok &= !fclose(f);
  if (ok && !::rename(tmp.c_str(), to.c_str())) return true;
  unlink(tmp.c_str());
  return false;
}
static bool commit(std::vector<Place>&& next) {
  list.swap(next);
  if (write()) return true;
  list.swap(next);
  return false;
}
const std::vector<Place>& all() { load(); return list; }
const Place* close(double lat, double lon) {
  load();
  for (auto& p : list) if (geo::distance(lat, lon, p.lat, p.lon) < 15) return &p;
  return nullptr;
}
const Place* save(double lat, double lon, uint32_t at) {
  load();
  if (list.size() >= kMax) return nullptr;
  int n = 1;
  std::string name;
  for (bool taken = true; taken; n++) { name = "Place " + std::to_string(n); taken = false; for (auto& p : list) taken |= p.name == name; }
  auto next = list;
  next.push_back({name, lat, lon, at});
  return commit(std::move(next)) ? &list.back() : nullptr;
}
bool rename(size_t i, const std::string& name) {
  load();
  std::string s;
  for (char c : name) if ((unsigned char)c >= 32 && s.size() < 60) s += c;
  while (!s.empty() && s.back() == ' ') s.pop_back();
  if (i >= list.size() || s.empty()) return false;
  auto next = list;
  next[i].name = s;
  return commit(std::move(next));
}
bool remove(size_t i) {
  load();
  if (i >= list.size()) return false;
  auto next = list;
  next.erase(next.begin() + i);
  return commit(std::move(next));
}
}  // namespace places
