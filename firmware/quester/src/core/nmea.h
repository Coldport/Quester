// Minimal NMEA 0183 parser for the LC76G (RMC, GGA, GSA, GSV).
#pragma once
#include <cstdint>
#include <cstddef>

struct Fix {
  bool valid = false;
  double lat = 0, lon = 0;
  float alt = 0, speed = 0 /* m/s */, course = 0, hdop = 99;
  uint8_t used = 0, inView = 0, mode = 1 /* 1 none, 2 2D, 3 3D */;
  uint32_t utc = 0;  // unix seconds, 0 when unknown
};

class Nmea {
 public:
  // Returns true when a complete position epoch (RMC) was just parsed.
  bool feed(char c);
  Fix fix;
  uint32_t sentences = 0, badChecksums = 0;

 private:
  bool parse();
  char buf_[100];
  uint8_t n_ = 0;
  uint8_t view_[8] = {};
};
uint32_t unixTime(int y, int mo, int d, int h, int mi, int s);
