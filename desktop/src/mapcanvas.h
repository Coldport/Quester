// World map widget: renders the same tiles as the device, on a thread pool.
#pragma once
#include <SDL3/SDL.h>
#include <imgui.h>
#include <string>
#include <vector>
#include "world.h"
struct GeoPt { double lat, lon; bool gap; };
namespace canvas {
void start(SDL_Renderer* r);
void stop();
void draw(ImVec2 pos, ImVec2 size, float density, ImFont* font, ImFont* icons, bool interactive);
void go(double lat, double lon, float zoom);
void fit(const world::Area& a);
world::Area view(float inset = 0);  // visible bounds, shrunk by a fraction
void setOptions(const RenderOptions& o);
bool loading();
struct Overlay { bool showArea = false; world::Area area; bool areaChanged = false; std::vector<GeoPt> trail; bool haveDevice = false; double devLat = 0, devLon = 0; std::vector<world::Area> installed; };
extern Overlay overlay;
}
