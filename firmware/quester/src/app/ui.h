#pragma once
#include <string>
namespace ui {
bool begin();
void loop();
void go(const std::string& page);  // USB test console
void wake();
void setTheme(int id);  // any task; applied on the UI task
void setLayers(int hide, bool contours, bool relief);  // any task
void testSwipe(int x0, int y0, int x1, int y1);  // USB console only
bool awake();
}
