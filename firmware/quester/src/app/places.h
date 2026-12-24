// Places the user saved, kept in a small text file on the internal storage. UI task only.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace places {
struct Place { std::string name; double lat, lon; uint32_t at; };  // at: when it was saved, 0 if the clock was not set
constexpr size_t kMax = 100;
const std::vector<Place>& all();
const Place* close(double lat, double lon);        // one already saved within 15 m
const Place* save(double lat, double lon, uint32_t at);  // named "Place 1", "Place 2", ...; nullptr when full or not written
bool rename(size_t i, const std::string& name);
bool remove(size_t i);
}
