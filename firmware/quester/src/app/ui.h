#pragma once
#include <string>
namespace ui {
bool begin();
void loop();
void go(const std::string& page);  // USB test console
void wake();
void setTheme(int id);  // any task; applied on the UI task
void setRim(bool on, int width = 0);    // UI task
void setLayers(int hide, bool contours, bool relief);  // any task
void setSaver(bool on);  // UI task
void testSwipe(int x0, int y0, int x1, int y1, int holdMs = 0);  // USB console only
void testBoot(int ms);  // USB console only: as if BOOT was held this long
void savePlace();       // UI task; the current position
bool awake();
void refresh(uint32_t& ms, uint32_t& sendMs);  // the last one
}
