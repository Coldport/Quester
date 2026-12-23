// The few file and clock calls that differ between systems.
#pragma once
#include <sys/stat.h>
#include <unistd.h>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#ifdef _WIN32
#include <direct.h>
#endif
namespace platform {
inline void makeDir(const std::string& p) {
#ifdef _WIN32
  _mkdir(p.c_str());
#else
  mkdir(p.c_str(), 0755);
#endif
}
inline bool replace(const std::string& from, const std::string& to) {
#ifdef _WIN32
  unlink(to.c_str());  // rename() does not overwrite here
#endif
  return rename(from.c_str(), to.c_str()) == 0;
}
inline int utcOffsetMinutes(time_t t) {
  tm l = *localtime(&t), g = *gmtime(&t);
  int days = l.tm_year != g.tm_year ? (l.tm_year > g.tm_year ? 1 : -1) : l.tm_yday - g.tm_yday;
  return days * 1440 + (l.tm_hour - g.tm_hour) * 60 + l.tm_min - g.tm_min;
}
bool writeAt(FILE* f, const void* d, size_t n, uint64_t off);  // several threads may write one file at different places
inline std::string fileName(const std::string& p) { return p.substr(p.find_last_of("/\\") + 1); }
}
