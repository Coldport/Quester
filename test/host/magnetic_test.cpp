// Checks declination() against NOAA's published test values: magnetic_test WMM2025_TestValues.txt
#include <cmath>
#include <cstdio>
#include "../../firmware/quester/src/core/magnetic.h"
int main(int c, char** v) {
  FILE* f = c > 1 ? fopen(v[1], "r") : nullptr;
  if (!f) { puts("need the test value file"); return 2; }
  char l[400]; int n = 0, bad = 0; double worst = 0;
  while (fgets(l, sizeof l, f)) {
    double y, h, la, lo, d;
    if (l[0] == '#' || sscanf(l, "%lf %lf %lf %lf %lf", &y, &h, &la, &lo, &d) != 5) continue;
    double e = std::fabs(std::remainder(magnetic::declination(la, lo, h, y) - d, 360));
    n++; worst = std::fmax(worst, e);
    if (e > 0.02) { bad++; printf("off by %.3f at %g %g %g\n", e, la, lo, y); }
  }
  printf("%d values, largest difference %.4f degrees: %s\n", n, worst, n && !bad ? "PASS" : "FAIL");
  return bad || !n;
}
