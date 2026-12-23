// Pannable, zoomable map widget. Tiles are rendered on the other core and cached in PSRAM.
#pragma once
#include <lvgl.h>
#include <string>
#include <vector>
#include "../core/geo.h"
namespace mapview {
bool begin();
lv_obj_t* create(lv_obj_t* parent);
void tick();                       // UI task, every loop
void setCenter(double lat, double lon);
void center(double& lat, double& lon);
void setZoom(int z);
int zoom();
void setFollow(bool on);
bool follow();
uint32_t ink();  // readable colour on the current map
void reloadStyle();                // theme, units or installed maps changed
bool coveredHere();                // is there map data at the centre?
bool showRoute(const std::string& gpxPath);
void clearRoute();
void showPath(const std::vector<geo::LatLon>& p, bool straight, bool fit);  // the way to a chosen place; straight draws it broken
void clearPath();
std::string route();
void setTurn(float degrees);        // the bearing that is up; 0 keeps north up
float turn();
bool swinging();                    // in the middle of a turn: leave out what is slow to draw
float metersPerPx();
struct Perf { uint32_t tiles, lastMs, avgMs, turnMs, turns; };
Perf perf();
}
