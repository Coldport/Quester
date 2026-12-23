// Trail recorder. Writes a GPX file as you walk; survives resets and flat batteries.
#pragma once
#include <mutex>
#include <string>
#include <vector>
#include "../core/gpx.h"
#include "../core/nmea.h"
namespace recorder {
enum class State : uint8_t { Idle, Recording, Paused };
struct MapPt { uint32_t x, y; bool gap; };  // world coordinates scaled to 32 bits
void begin();                // finishes any track that was cut off
void onFix(const Fix& f);    // GPS task
bool start();
void pause(); void resume();
std::string finish();        // returns the saved path, empty when nothing was recorded
State state();
TrackStats stats();
uint32_t elapsed();          // seconds, pauses excluded
bool lowSpace();
uint32_t version();          // bumps whenever the line changes
void copyLine(std::vector<MapPt>& out);
}
