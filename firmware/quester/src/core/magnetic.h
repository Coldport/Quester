// Angle between magnetic north and true north, from the World Magnetic Model 2025 (NOAA/BGS, public domain; good until 2030).
#pragma once
#include <cstdint>
namespace magnetic {
float declination(double lat, double lon, double altKm, double year);  // degrees, east positive
double yearOf(uint32_t unixTime);                                       // 2026.5 when the clock is not set
}
