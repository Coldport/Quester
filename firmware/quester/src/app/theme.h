// Looks for the device UI. Chosen in Settings or from the laptop app.
#pragma once
#include <cstdint>
#include <lvgl.h>
namespace theme {
enum Id : uint8_t { TrailSign = 0, Compass = 1, Racer = 2, Vice = 3, Fantasy = 4, Blueprint = 5, Terminal = 6, Arctic = 7, Mars = 8, Nordic = 9, Count };  // saved and shared with the laptop app: only append
struct Palette { const char* name; uint32_t text, muted, panel, lit, edge, accent, alert, go, ink; };
const Palette& palette(int id);
const lv_font_t* face(const lv_font_t* f);                // the current theme's lettering for font_s, font_m or font_l
uint32_t good();                                          // green that can be read on the current theme
uint8_t mapStyle(int id);                                 // MapStyle in core/render.h
void paint(int id, uint16_t* px, int n);                 // page background, n x n RGB565
lv_obj_t* battery(lv_obj_t* parent);                     // 74 x 28, drawn in the current theme's style
void setPower(int percent, bool charging, bool usb);
void testBattery(int percent);                            // USB console only; -1 returns to the real reading
lv_obj_t* compassRing(lv_obj_t* parent, bool onMap = false);                      // full-screen overlay, for every theme
void compassPointer(lv_obj_t* parent);                   // the arrow on the ring, or at the screen's edge without it; goes on top of the buttons
// Where the device points: degrees clockwise from true north. The ring turns against it, so its arrow points to true north; faint while the sensor is unsure.
bool setHeading(bool sure, bool known, float degrees);  // true when it moved enough to be drawn again
// Direction of the place being navigated to: a bar on the ring, degrees clockwise from true north.
void setTarget(bool known, float degrees);
constexpr int kRimMin = 20, kRimMax = 56;                // ring width in pixels, see Settings::rimWidth
}
