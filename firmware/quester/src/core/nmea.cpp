#include "nmea.h"
#include <cstdlib>
#include <cstring>

uint32_t unixTime(int y, int m, int d, int h, int mi, int s) {
  y -= m <= 2;
  int era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return (uint32_t)((int64_t)(era * 146097 + doe - 719468) * 86400 + h * 3600 + mi * 60 + s);
}

bool Nmea::feed(char c) {
  if (c == '$') { n_ = 0; buf_[n_++] = c; return false; }
  if (!n_) return false;
  if (c == '\r' || c == '\n') { buf_[n_] = 0; bool r = parse(); n_ = 0; return r; }
  if (n_ < sizeof buf_ - 1) buf_[n_++] = c; else n_ = 0;
  return false;
}

static double coord(const char* v, const char* hemi) {
  double r = atof(v);
  int d = (int)(r / 100);
  double o = d + (r - d * 100) / 60;
  return (*hemi == 'S' || *hemi == 'W') ? -o : o;
}
static int two(const char* p) { return (p[0] - '0') * 10 + p[1] - '0'; }

bool Nmea::parse() {
  char* star = strchr(buf_, '*');
  if (!star || strlen(star) < 3) return false;
  uint8_t sum = 0;
  for (char* p = buf_ + 1; p < star; p++) sum ^= (uint8_t)*p;
  if (sum != (uint8_t)strtoul(star + 1, nullptr, 16)) { badChecksums++; return false; }
  *star = 0;
  sentences++;
  const char* f[24];
  int n = 0;
  for (char* p = buf_; n < 24;) {
    f[n++] = p;
    p = strchr(p, ',');
    if (!p) break;
    *p++ = 0;
  }
  if (strlen(f[0]) < 6) return false;
  const char* t = f[0] + 3;
  if (!strcmp(t, "GGA") && n > 9) {
    if (f[8][0]) fix.hdop = (float)atof(f[8]);
    fix.used = (uint8_t)atoi(f[7]);
    if (f[9][0]) fix.alt = (float)atof(f[9]);
  } else if (!strcmp(t, "GSA") && n > 2) {
    fix.mode = (uint8_t)atoi(f[2]);
  } else if (!strcmp(t, "GSV") && n > 3) {
    if (atoi(f[2]) == 1) {
      uint8_t slot = f[0][2] == 'P' ? 0 : f[0][2] == 'L' ? 1 : f[0][2] == 'A' ? 2 : f[0][2] == 'B' ? 3 : 4;
      view_[slot] = (uint8_t)atoi(f[3]);
      int s = 0;
      for (uint8_t v : view_) s += v;
      fix.inView = (uint8_t)(s > 99 ? 99 : s);
    }
  } else if (!strcmp(t, "RMC") && n > 9) {
    fix.valid = f[2][0] == 'A' && f[3][0] && f[5][0];
    if (fix.valid) {
      fix.lat = coord(f[3], f[4]);
      fix.lon = coord(f[5], f[6]);
      fix.speed = (float)atof(f[7]) * 0.514444f;
      if (f[8][0]) fix.course = (float)atof(f[8]);
    }
    if (strlen(f[1]) >= 6 && strlen(f[9]) == 6 && two(f[9] + 4) >= 24 && two(f[9] + 4) < 80)
      fix.utc = unixTime(2000 + two(f[9] + 4), two(f[9] + 2), two(f[9]), two(f[1]), two(f[1] + 2), two(f[1] + 4));
    return true;
  }
  return false;
}
