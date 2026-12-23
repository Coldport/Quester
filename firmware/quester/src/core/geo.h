// Web-mercator helpers. World coordinates are normalised to [0,1).
#pragma once
#include <cmath>
#include <cstdint>

namespace geo {
constexpr double kPi = 3.14159265358979323846;
constexpr double kEarthR = 6371008.8;
constexpr double kEquator = 40075016.686;

struct World { double x, y; };
struct LatLon { double lat, lon; };

inline World toWorld(double lat, double lon) {
  if (lat > 85.05) lat = 85.05;
  if (lat < -85.05) lat = -85.05;
  double s = std::sin(lat * kPi / 180.0);
  return {(lon + 180.0) / 360.0, 0.5 - std::log((1 + s) / (1 - s)) / (4 * kPi)};
}
inline LatLon toLatLon(double x, double y) {
  double n = kPi * (1 - 2 * y);
  return {std::atan(std::sinh(n)) * 180.0 / kPi, x * 360.0 - 180.0};
}
inline float metersPerPixel(double lat, int z) {
  return (float)(kEquator * std::cos(lat * kPi / 180.0) / (256.0 * (double)(1u << z)));
}
inline float distance(double lat1, double lon1, double lat2, double lon2) {
  double p1 = lat1 * kPi / 180, p2 = lat2 * kPi / 180;
  double a = std::sin((p2 - p1) / 2), b = std::sin((lon2 - lon1) * kPi / 360);
  double h = a * a + std::cos(p1) * std::cos(p2) * b * b;
  return (float)(2 * kEarthR * std::asin(std::sqrt(h < 1 ? h : 1)));
}
inline float bearing(double lat1, double lon1, double lat2, double lon2) {
  double p1 = lat1 * kPi / 180, p2 = lat2 * kPi / 180, d = (lon2 - lon1) * kPi / 180;
  double y = std::sin(d) * std::cos(p2);
  double x = std::cos(p1) * std::sin(p2) - std::sin(p1) * std::cos(p2) * std::cos(d);
  double b = std::atan2(y, x) * 180 / kPi;
  return (float)(b < 0 ? b + 360 : b);
}
}  // namespace geo
