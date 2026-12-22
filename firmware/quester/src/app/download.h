// Offline map builder: extracts any area of the world from the planet archive straight to storage.
#pragma once
#include <cstdint>
#include <string>
#include "../hal/storage.h"
namespace download {
struct Area { double minLat, minLon, maxLat, maxLon; };
struct Request { std::string name; Area area; int maxZoom = 14; bool relief = true; storage::Where where = storage::Where::Sd; };
enum class Phase : uint8_t { Idle, Planning, Ready, Map, Relief, Finishing, Done, Failed, Cancelled };
struct Progress { Phase phase = Phase::Idle; uint64_t done = 0, total = 0; uint32_t tiles = 0; std::string error, name; float kbps = 0; };
Area around(double lat, double lon, float radiusKm);
bool plan(const Request& r);  // starts sizing; Ready when the exact size is known
bool start();                 // continue from Ready
void cancel();
void reset();                 // Done/Failed/Cancelled/Ready -> Idle
bool busy();
Progress progress();
Request request();
}
