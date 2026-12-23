// Looks for the device UI. Chosen in Settings or from the laptop app.
#pragma once
#include <cstdint>
#include <lvgl.h>
namespace theme {
enum Id : uint8_t { TrailSign = 0, Compass = 1, Racer = 2, Vice = 3, Fantasy = 4, Count };
struct Palette { const char* name; uint32_t text, muted, panel, lit, edge, accent, alert, go, ink; };
const Palette& palette(int id);
uint8_t mapStyle(int id);                                 // MapStyle in core/render.h
void paint(int id, uint16_t* px, int n);                 // page background, n x n RGB565
lv_obj_t* battery(lv_obj_t* parent);                     // 74 x 28, drawn in the current theme's style
void setPower(int percent, bool charging, bool usb);
void testBattery(int percent);                            // USB console only; -1 returns to the real reading
lv_obj_t* compassRing(lv_obj_t* parent);                 // full-screen overlay
// Ring pointer. Hidden until something calls this: the board has no magnetometer, so feed it from a
// compass module once one is fitted to the I2C bus (known = true, degrees clockwise from north).
void setHeading(bool moving, bool known, float degrees);
constexpr int kRing = 38;                                // ring width in pixels
}
