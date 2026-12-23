// Pannable, zoomable map widget. Tiles are rendered on the other core and cached in PSRAM.
#pragma once
#include <lvgl.h>
#include <string>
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
std::string route();
float metersPerPx();
struct Perf { uint32_t tiles, lastMs, avgMs; };
Perf perf();
}
