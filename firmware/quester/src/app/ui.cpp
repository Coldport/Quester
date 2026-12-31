// The whole touch interface. Look: routed-wood trail signs over a dusk ridgeline.
#include "ui.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <ctime>
#include <functional>
#include <vector>
#include "../assets/assets.h"
#include "../core/magnetic.h"
#include "../core/geo.h"
#include "../core/wav.h"
#include "../hal/audio.h"
#include "../hal/board.h"
#include "../hal/compass.h"
#include "../hal/gps.h"
#include "../hal/storage.h"
#include "../notter/face.h"
#include "../notter/air.h"
#include "../notter/link.h"
#include "../notter/mic.h"
#include "../notter/notes.h"
#include "../notter/player.h"
#include "../notter/recorder.h"
#include "../notter/talk.h"
#include "../notter/voices.h"
#include "../notter/tasks.h"
#include "console.h"
#include "download.h"
#include "guide.h"
#include "maps.h"
#include "mapview.h"
#include "net.h"
#include "ota.h"
#include "places.h"
#include "recorder.h"
#include "settings.h"
#include "theme.h"

namespace ui {
namespace {
uint32_t kCream, kMuted, kWood, kWoodLit, kEdge, kBlaze, kRed, kMoss, kInk;  // from the current theme
std::atomic<int> themeWanted{-1}, layersWanted{-1};
using Fn = std::function<void()>;
lv_color_t C(uint32_t c) { return lv_color_hex(c); }

lv_obj_t *mapScr, *hudTime, *hudGps, *hudBat, *hudPill, *hudRec, *hudFollow, *hudScale, *hudScaleBar, *hudHint, *hudGuide, *hudGuideText, *hudGuideSub, *hudGuideIcon, *body;
Fn pageTick;
Fn pageLeave;  // once, when the page is replaced in any way
lv_image_dsc_t scene{};
board::Power power;

int pickFor = 0;  // whose place is being looked for: 0 none yet, 1 the start, 2 the target

void showMap(); void showMenu(); void showHike(); void showTrails(); void showTrail(const storage::FileInfo& f); void showGetMaps();
void showSearch(); void showPlaces(bool parks); void showBuild(); void showStorage(); void showWifi(); void showLink(); void showSettings(); void showNotter(notter::face::Page p); void showSos(); void showFind(); void showNear(nearby::Kind k); void showGuide(); void showPlan(); void showEnd(bool first); void showSaved();
void showKeyboard(const char* title, const std::string& text, bool secret, std::function<void(std::string)> ok, Fn back);
Fn savedBack = showMap;  // the map or the Find page, whichever opened the list

// ---------- helpers ----------
const char* modeIcon(int m) { static const char* const i[] = {IC_WALK, IC_TREKKING, IC_BIKE, IC_CAR, IC_BUS}; return i[m < route::Modes ? m : 0]; }
const char* turnIcon(route::Turn t) {
  switch (t) {
    case route::SlightLeft: return IC_ARROW_UP_LEFT; case route::Left: return IC_ARROW_LEFT; case route::SharpLeft: return IC_ARROW_SHARP_TURN_LEFT;
    case route::SlightRight: return IC_ARROW_UP_RIGHT; case route::Right: return IC_ARROW_RIGHT; case route::SharpRight: return IC_ARROW_SHARP_TURN_RIGHT;
    case route::Back: return IC_ARROW_BACK_UP; case route::Board: return IC_BUS; case route::Leave: return IC_MAP_PIN; case route::Arrive: return IC_FLAG; default: return IC_ARROW_UP;
  }
}
// "Turn left onto Main Street" as "Main Street" and "Turn left": the name matters most on a small screen.
std::pair<std::string, std::string> halves(const std::string& s) {
  for (const char* w : {" to stay on ", " onto ", " on "}) { size_t i = s.find(w); if (i != std::string::npos) return {s.substr(i + strlen(w)), s.substr(0, i)}; }
  for (const char* w : {"Take ", "Get off at ", "Go to "}) if (!s.compare(0, strlen(w), w)) return {s.substr(strlen(w)), std::string(w, strlen(w) - 1)};
  return {s, ""};
}
std::string spell(float s) { int m = std::max(1, (int)(s / 60 + .5f)); char b[24]; if (m < 60) snprintf(b, sizeof b, "%d min", m); else snprintf(b, sizeof b, "%d h %02d min", m / 60, m % 60); return b; }
void click(lv_obj_t* o, Fn f) {
  auto* h = new Fn(std::move(f));
  lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(o, [](lv_event_t* e) {
    auto* p = (Fn*)lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_DELETE) delete p;
    else if (lv_event_get_code(e) == LV_EVENT_CLICKED) { Fn run = *p; run(); }  // copy: the page may delete itself
  }, LV_EVENT_ALL, h);
}
lv_obj_t* text(lv_obj_t* p, const lv_font_t* f, uint32_t c, const char* s) {
  lv_obj_t* l = lv_label_create(p);
  lv_obj_set_style_text_font(l, theme::face(f), 0);
  lv_obj_set_style_text_color(l, C(c), 0);
  lv_label_set_text(l, s);
  return l;
}
lv_obj_t* box(lv_obj_t* p) {
  lv_obj_t* o = lv_obj_create(p);
  lv_obj_remove_style_all(o);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}
lv_obj_t* roundBtn(lv_obj_t* p, int d, const char* icon, uint32_t bg, uint32_t fg, Fn f) {
  lv_obj_t* b = box(p);
  lv_obj_set_size(b, d, d);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(b, C(bg), 0);
  lv_obj_set_style_bg_opa(b, 235, 0);
  lv_obj_set_style_border_color(b, C(kEdge), 0);
  lv_obj_set_style_border_width(b, 2, 0);
  lv_obj_set_style_bg_color(b, C(kWoodLit), LV_STATE_PRESSED);
  lv_obj_set_ext_click_area(b, 8);
  lv_obj_center(text(b, &icon_m, fg, icon));
  click(b, std::move(f));
  return b;
}
lv_obj_t* plank(lv_obj_t* p, int h) {
  lv_obj_t* r = box(p);
  lv_obj_set_size(r, lv_pct(100), h);
  lv_obj_set_style_radius(r, 14, 0);
  lv_obj_set_style_bg_color(r, C(kWood), 0);
  lv_obj_set_style_bg_opa(r, 240, 0);
  lv_obj_set_style_border_color(r, C(kEdge), 0);
  lv_obj_set_style_border_width(r, 2, 0);
  lv_obj_set_style_bg_color(r, C(kWoodLit), LV_STATE_PRESSED);
  return r;
}
// A trail sign: icon, name and one line of detail. Returns the detail label.
lv_obj_t* sign(const char* icon, const std::string& title, const std::string& sub, Fn f, uint32_t iconColor = kBlaze) {
  lv_obj_t* r = plank(body, sub.empty() ? 66 : 80);
  lv_obj_align(text(r, &icon_m, iconColor, icon), LV_ALIGN_LEFT_MID, 14, 0);
  lv_obj_t* t = text(r, &font_m, kCream, title.c_str());
  lv_obj_set_width(t, 292);
  lv_obj_set_height(t, 30);
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  lv_obj_align(t, LV_ALIGN_LEFT_MID, 64, sub.empty() ? 0 : -14);
  lv_obj_t* s = nullptr;
  if (!sub.empty()) {
    s = text(r, &font_s, kMuted, sub.c_str());
    lv_obj_set_width(s, 292);
    lv_obj_set_height(s, 24);
    lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
    lv_obj_align(s, LV_ALIGN_LEFT_MID, 64, 17);
  }
  if (f) click(r, std::move(f));
  return s;
}
lv_obj_t* note(const std::string& s, uint32_t c = kMuted) {
  lv_obj_t* l = text(body, &font_s, c, s.c_str());
  lv_obj_set_width(l, lv_pct(96));
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  return l;
}
lv_obj_t* wideBtn(lv_obj_t* p, const char* label, uint32_t bg, Fn f) {
  lv_obj_t* b = plank(p, 64);
  lv_obj_set_style_radius(b, 32, 0);
  lv_obj_set_style_bg_color(b, C(bg), 0);
  lv_obj_set_style_border_width(b, 0, 0);
  lv_obj_center(text(b, &font_m, bg == kBlaze ? kInk : kCream, label));
  click(b, std::move(f));
  return b;
}
uint8_t bright() { return settings.saver ? std::min<uint8_t>(settings.brightness, 70) : settings.brightness; }
lv_timer_t* sosTimer = nullptr;
void load(lv_obj_t* s) {
  if (pageLeave) { Fn f = std::move(pageLeave); pageLeave = nullptr; f(); }
  if (sosTimer) { lv_timer_delete(sosTimer); sosTimer = nullptr; board::setBrightness(bright()); }
  if (audio::state() == audio::State::Signal) audio::stop();
  if (notter::player::playing()) notter::player::stop();
  lv_obj_t* old = lv_screen_active();
  lv_screen_load(s);
  if (old && old != mapScr && old != s) lv_obj_delete_async(old);
}
lv_obj_t* blank() {
  lv_obj_t* s = lv_obj_create(nullptr);
  lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(s, C(kInk), 0);
  if (scene.data) lv_obj_set_style_bg_image_src(s, &scene, 0);
  pageTick = nullptr;
  return s;
}
lv_obj_t* page(const char* title, Fn back) {
  lv_obj_t* s = blank();
  lv_obj_align(text(s, &font_l, kCream, title), LV_ALIGN_TOP_MID, 0, 34);
  body = lv_obj_create(s);
  lv_obj_remove_style_all(body);
  lv_obj_set_size(body, 372, 300);
  lv_obj_align(body, LV_ALIGN_TOP_MID, 0, 86);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(body, 9, 0);
  lv_obj_set_scroll_dir(body, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_OFF);
  lv_obj_align(roundBtn(s, 60, IC_CHEVRON_LEFT, kWood, kCream, std::move(back)), LV_ALIGN_BOTTOM_MID, 0, -12);
  load(s);
  return s;
}
void confirm(const char* title, const std::string& msg, const char* yes, Fn ok, Fn back) {
  page(title, back);
  note(msg, kCream);
  wideBtn(body, yes, kRed, std::move(ok));
  wideBtn(body, "Keep it", kMoss, back);
}

std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string fmt(const char* f, ...) { char b[200]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); return b; }
std::string dist(float m) {
  if (settings.imperial) return m < 160 ? fmt("%d ft", (int)(m * 3.281f)) : fmt("%.2f mi", m / 1609.34f);
  return m < 1000 ? fmt("%d m", (int)m) : fmt("%.2f km", m / 1000);
}
std::string height(float m) { return settings.imperial ? fmt("%d ft", (int)lroundf(m * 3.281f)) : fmt("%d m", (int)lroundf(m)); }
std::string speed(float v) { return settings.imperial ? fmt("%.1f mph", v * 2.237f) : fmt("%.1f km/h", v * 3.6f); }
std::string hms(uint32_t s) { return fmt("%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60)); }
std::string bytes(uint64_t b) { return b >= 1000000000 ? fmt("%.1f GB", b / 1e9) : b >= 10000000 ? fmt("%.0f MB", b / 1e6) : b >= 100000 ? fmt("%.1f MB", b / 1e6) : fmt("%u KB", (unsigned)((b + 999) / 1000)); }
std::string clockText() {
  time_t t = time(nullptr);
  if (t < 1750000000) return "--:--";
  t += settings.tzMin * 60;
  struct tm m;
  gmtime_r(&t, &m);
  return fmt("%d:%02d", m.tm_hour, m.tm_min);
}
const char* where(storage::Where w) { return w == storage::Where::Sd ? "SD card" : "Internal"; }

void loadTheme() {
  const auto& p = theme::palette(settings.theme);
  kCream = p.text; kMuted = p.muted; kWood = p.panel; kWoodLit = p.lit; kEdge = p.edge; kBlaze = p.accent; kRed = p.alert; kMoss = p.go; kInk = p.ink;
  constexpr int N = 466;
  if (!scene.data) scene.data = (const uint8_t*)heap_caps_malloc(N * N * 2, MALLOC_CAP_SPIRAM);
  if (!scene.data) return;
  scene.header.magic = LV_IMAGE_HEADER_MAGIC;
  scene.header.cf = LV_COLOR_FORMAT_RGB565;
  scene.header.w = scene.header.h = N;
  scene.header.stride = N * 2;
  scene.data_size = N * N * 2;
  theme::paint(settings.theme, (uint16_t*)scene.data, N);
}

// ---------- map ----------
uint32_t tipUntil = 0;
std::string tip;        // short message on top of everything
void say(const std::string& s, int ms = 1800) { tip = s; tipUntil = millis() + ms; }
void keepHere() {
  Fix f = gps::last();
  if (!f.valid) return say("No GPS position yet");
  if (auto* p = places::close(f.lat, f.lon)) return say("Already saved: " + p->name);
  const time_t t = time(nullptr);
  auto* p = places::save(f.lat, f.lon, t > 1750000000 ? (uint32_t)t : 0);
  say(p ? "Saved as " + p->name : places::all().size() >= places::kMax ? "The list is full" : "Could not save it");
}
void buildMap() {
  const bool ring = settings.rim;
  const int in = ring ? settings.rimWidth - 4 : 0;  // controls sit inside the compass ring
  const int wide = settings.rimWidth - 38, bend = std::max(0, wide / 2);  // a wide ring leaves shorter rows near the top and bottom
  mapScr = lv_obj_create(nullptr);
  lv_obj_remove_flag(mapScr, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(mapScr, lv_color_black(), 0);
  mapview::create(mapScr);
  if (ring) theme::compassRing(mapScr, true);
  hudPill = box(mapScr);
  lv_obj_set_size(hudPill, ring ? 200 : 232, 40);
  lv_obj_align(hudPill, LV_ALIGN_TOP_MID, 0, ring ? 56 + wide + bend : 14);
  lv_obj_set_style_radius(hudPill, 20, 0);
  lv_obj_set_style_bg_color(hudPill, C(kInk), 0);
  lv_obj_set_style_bg_opa(hudPill, 225, 0);
  hudGps = text(hudPill, &icon_s, kMuted, IC_SATELLITE);
  lv_obj_align(hudGps, LV_ALIGN_LEFT_MID, ring ? 14 : 24, 0);
  hudTime = text(hudPill, &font_m, kCream, "--:--");
  lv_obj_align(hudTime, LV_ALIGN_CENTER, ring ? -20 : -16, 1);
  hudBat = theme::battery(hudPill);
  lv_obj_align(hudBat, LV_ALIGN_RIGHT_MID, ring ? -2 : -10, 0);

  lv_obj_align(roundBtn(mapScr, 60, IC_PLUS, kWood, kCream, [] { mapview::setZoom(mapview::zoom() + 1); }), LV_ALIGN_RIGHT_MID, -14 - in, -42);
  lv_obj_align(roundBtn(mapScr, 60, IC_MINUS, kWood, kCream, [] { mapview::setZoom(mapview::zoom() - 1); }), LV_ALIGN_RIGHT_MID, -14 - in, 42);
  hudFollow = roundBtn(mapScr, 60, IC_CURRENT_LOCATION, kWood, kCream, [] { mapview::setFollow(true); });
  lv_obj_align(hudFollow, LV_ALIGN_LEFT_MID, 14 + in, -42);
  lv_obj_align(roundBtn(mapScr, 60, IC_TREKKING, kWood, kBlaze, showMenu), LV_ALIGN_LEFT_MID, 14 + in, 42);

  // Save and Recall: next to the lower pair, on the same circle around the middle.
  {
    const float x = 189 - in, far = hypotf(x, 42), a = atan2f(42, x) + 2 * asinf(34 / far);
    const int sx = (int)lroundf(far * cosf(a)), sy = (int)lroundf(far * sinf(a));
    auto named = [](const char* icon, const char* name, Fn f) {
      lv_obj_t* b = roundBtn(mapScr, 64, "", kWood, kCream, std::move(f));
      lv_obj_set_ext_click_area(b, 2);
      lv_obj_align(text(b, &icon_s, kBlaze, icon), LV_ALIGN_CENTER, 0, -13);
      lv_obj_align(text(b, &font_s, kCream, name), LV_ALIGN_CENTER, 0, 9);
      return b;
    };
    lv_obj_align(named(IC_MAP_PIN, "Save", keepHere), LV_ALIGN_CENTER, -sx, sy);
    lv_obj_align(named(IC_FLAG, "Recall", [] { pickFor = 0; savedBack = showMap; showSaved(); }), LV_ALIGN_CENTER, sx, sy);
  }

  hudRec = box(mapScr);
  lv_obj_set_size(hudRec, ring ? 196 - std::max(0, wide) * 3 : 196, 52);
  lv_obj_align(hudRec, LV_ALIGN_BOTTOM_MID, 0, -20 - in - (ring ? bend : 0));
  lv_obj_set_style_radius(hudRec, 26, 0);
  lv_obj_set_style_bg_color(hudRec, C(kWood), 0);
  lv_obj_set_style_bg_opa(hudRec, 240, 0);
  lv_obj_set_style_border_color(hudRec, C(kEdge), 0);
  lv_obj_set_style_border_width(hudRec, 2, 0);
  lv_obj_center(text(hudRec, &font_m, kCream, "Start hike"));
  click(hudRec, showHike);

  hudScaleBar = box(mapScr);
  lv_obj_set_style_border_color(hudScaleBar, C(0x2E2A22), 0);
  lv_obj_set_style_border_width(hudScaleBar, 3, 0);
  lv_obj_set_style_border_side(hudScaleBar, (lv_border_side_t)(LV_BORDER_SIDE_BOTTOM | LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT), 0);
  hudScale = text(mapScr, &font_s, 0x2E2A22, "");

  hudHint = box(mapScr);
  lv_obj_set_size(hudHint, 216, 94);
  lv_obj_align(hudHint, LV_ALIGN_CENTER, 0, 74);
  lv_obj_set_style_radius(hudHint, 18, 0);
  lv_obj_set_style_bg_color(hudHint, C(kWood), 0);
  lv_obj_set_style_bg_opa(hudHint, 250, 0);
  lv_obj_set_style_border_color(hudHint, C(kEdge), 0);
  lv_obj_set_style_border_width(hudHint, 2, 0);
  lv_obj_align(text(hudHint, &font_m, kCream, "No map here yet"), LV_ALIGN_TOP_MID, 0, 10);
  lv_obj_align(text(hudHint, &font_m, kBlaze, "Get maps"), LV_ALIGN_BOTTOM_MID, 0, -12);
  lv_obj_add_flag(hudHint, LV_OBJ_FLAG_HIDDEN);
  click(hudHint, showGetMaps);

  hudGuide = box(mapScr);
  const int gw = ring ? 226 - std::min(wide, 0) : 290;
  lv_obj_set_size(hudGuide, gw, 64);
  lv_obj_align(hudGuide, LV_ALIGN_TOP_MID, 0, ring ? 102 + wide + bend : 60);
  lv_obj_set_style_radius(hudGuide, 23, 0);
  lv_obj_set_style_bg_color(hudGuide, C(0x1273E6), 0);
  lv_obj_set_style_bg_opa(hudGuide, 245, 0);
  hudGuideIcon = text(hudGuide, &icon_m, 0xFFFFFF, IC_FLAG);
  lv_obj_align(hudGuideIcon, LV_ALIGN_LEFT_MID, 14, 0);
  hudGuideText = text(hudGuide, &font_s, 0xFFFFFF, "");
  lv_obj_set_size(hudGuideText, gw - 76, 24);
  lv_label_set_long_mode(hudGuideText, LV_LABEL_LONG_DOT);
  lv_obj_align(hudGuideText, LV_ALIGN_TOP_LEFT, 58, 8);
  hudGuideSub = text(hudGuide, &font_s, 0xD6E6FF, "");
  lv_obj_set_size(hudGuideSub, gw - 76, 24);
  lv_label_set_long_mode(hudGuideSub, LV_LABEL_LONG_DOT);
  lv_obj_align(hudGuideSub, LV_ALIGN_TOP_LEFT, 58, 32);
  lv_obj_add_flag(hudGuide, LV_OBJ_FLAG_HIDDEN);
  click(hudGuide, showGuide);
  theme::compassPointer(mapScr);
}
// The time, or while a voice note is recorded how long it is, in red.
void clockOrNote(lv_obj_t* l) {
  const bool rec = notter::mic::recording();
  const unsigned s = notter::mic::seconds();
  lv_label_set_text(l, rec ? fmt("%u:%02u", s / 60, s % 60).c_str() : clockText().c_str());
  lv_obj_set_style_text_color(l, C(rec ? kRed : kCream), 0);
}
void updateMap() {
  Fix f = gps::last();
  clockOrNote(hudTime);
  lv_obj_set_style_text_color(hudGps, C(f.valid ? (f.hdop < 3 ? theme::good() : kBlaze) : kRed), 0);
  lv_obj_invalidate(hudBat);
  const int in = settings.rim ? settings.rimWidth - 4 + std::max(0, (settings.rimWidth - 38) / 2) : 0;
  lv_obj_set_style_bg_color(hudFollow, C(mapview::follow() ? kMoss : kWood), 0);
  lv_obj_t* l = lv_obj_get_child(hudRec, 0);
  auto st = recorder::state();
  if (st == recorder::State::Idle) lv_label_set_text(l, "Start hike");
  else lv_label_set_text(l, (st == recorder::State::Paused ? std::string("Paused") : dist(recorder::stats().dist)).c_str());
  lv_obj_set_style_bg_color(hudRec, C(st == recorder::State::Recording ? kRed : st == recorder::State::Paused ? 0x7A5A1E : kWood), 0);
  float unit = settings.imperial ? 0.3048f : 1.f, mpp = mapview::metersPerPx() / unit, target = 90 * mpp, mile = 5280;
  float nice = 1;
  bool big = settings.imperial ? target > mile / 2 : target >= 1000;
  float t = settings.imperial && big ? target / mile : target;
  nice = powf(10, floorf(log10f(t)));
  if (t / nice >= 5) nice *= 5; else if (t / nice >= 2) nice *= 2;
  float px = nice * (settings.imperial && big ? mile : 1) / mpp;
  lv_label_set_text(hudScale, settings.imperial ? (big ? fmt("%g mi", nice) : fmt("%g ft", nice)).c_str() : (big ? fmt("%g km", nice / 1000) : fmt("%g m", nice)).c_str());
  uint32_t ink = mapview::ink();
  lv_obj_set_style_text_color(hudScale, C(ink), 0);
  lv_obj_set_style_border_color(hudScaleBar, C(ink), 0);
  lv_obj_set_size(hudScaleBar, (int)px, 8);
  lv_obj_align(hudScaleBar, LV_ALIGN_BOTTOM_MID, 0, -82 - in);
  lv_obj_align(hudScale, LV_ALIGN_BOTTOM_MID, 0, -92 - in);
  (mapview::coveredHere() ? lv_obj_add_flag : lv_obj_remove_flag)(hudHint, LV_OBJ_FLAG_HIDDEN);
  auto gd = guide::info();
  (gd.active ? lv_obj_remove_flag : lv_obj_add_flag)(hudGuide, LV_OBJ_FLAG_HIDDEN);
  if (gd.active) {
    const bool turn = !gd.arrived && gd.mapped && !gd.step.empty();
    lv_label_set_text(hudGuideIcon, gd.arrived ? IC_FLAG : turn ? turnIcon(gd.turn) : modeIcon(gd.mode));
    lv_label_set_text(hudGuideText, (gd.arrived ? "Arrived" : turn ? (gd.stepIn > 15 ? dist(gd.stepIn) + "  " : "") + halves(gd.step).first : gd.name).c_str());
    lv_label_set_text(hudGuideSub, (gd.arrived ? gd.name : gd.mapped ? dist(gd.left) + ", " + spell(gd.seconds) : dist(gd.left) + " in a straight line").c_str());
  }
}
void showMap() { pageTick = updateMap; load(mapScr); mapview::setZoom(mapview::zoom()); updateMap(); }

void rebuildMap() {  // after a change of its layout
  lv_obj_t* old = mapScr;
  const bool open = old == lv_screen_active();
  buildMap();
  if (open) showMap();
  if (old != lv_screen_active()) lv_obj_delete(old);
}

// ---------- menu: seven stops around a compass ring ----------
void showMenu() {
  lv_obj_t* s = blank();
  struct Item { const char *icon, *name; Fn f; };
  static const Item items[] = {{IC_MAP_2, "Map", showMap}, {IC_TREKKING, "Hike", showHike}, {IC_ROUTE, "Trails", showTrails}, {IC_DOWNLOAD, "Get maps", showGetMaps},
                               {IC_PLAYER_RECORD, "Notter", [] { showNotter(notter::face::Recorder); }}, {IC_ALERT_TRIANGLE, "SOS", showSos},
                               {IC_STACK_2, "Storage", showStorage}, {IC_WIFI, "Wi-Fi", showWifi}, {IC_SETTINGS, "Settings", showSettings}};
  for (int i = 0; i < 9; i++) {
    float a = (i * 360.f / 9 - 90) * (float)M_PI / 180;
    lv_obj_t* b = box(s);
    lv_obj_set_size(b, 108, 108);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, C(kWood), 0);
    lv_obj_set_style_bg_opa(b, 240, 0);
    lv_obj_set_style_border_color(b, C(kEdge), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_bg_color(b, C(kWoodLit), LV_STATE_PRESSED);
    lv_obj_align(b, LV_ALIGN_CENTER, (int)(172 * cosf(a)), (int)(172 * sinf(a)));
    lv_obj_align(text(b, &icon_m, kBlaze, items[i].icon), LV_ALIGN_CENTER, 0, -14);
    lv_obj_align(text(b, &font_s, kCream, items[i].name), LV_ALIGN_CENTER, 0, 24);
    click(b, items[i].f);
  }
  lv_obj_t* fb = box(s);
  lv_obj_set_size(fb, 132, 132);
  lv_obj_set_style_radius(fb, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(fb, C(kBlaze), 0);
  lv_obj_set_style_bg_opa(fb, 255, 0);
  lv_obj_set_style_bg_color(fb, C(kWoodLit), LV_STATE_PRESSED);
  lv_obj_center(fb);
  lv_obj_align(text(fb, &icon_m, kInk, IC_SEARCH), LV_ALIGN_CENTER, 0, -18);
  lv_obj_align(text(fb, &font_m, kInk, "Find"), LV_ALIGN_CENTER, 0, 24);
  click(fb, showFind);
  lv_obj_t* t = text(s, &font_m, kCream, "");
  lv_obj_t* bt = theme::battery(s);
  lv_obj_align(bt, LV_ALIGN_CENTER, 0, 88);
  pageTick = [t, bt] {
    clockOrNote(t);
    lv_obj_invalidate(bt);
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -88);
  };
  load(s);
  pageTick();
}

// ---------- find a place nearby ----------
struct KindLook { nearby::Kind k; const char *icon, *name, *sub; };
const KindLook kKinds[] = {{nearby::Water, IC_DROPLET, "Water", "Taps, springs, streams, lakes"}, {nearby::Trails, IC_TREKKING, "Trails", "Paths and tracks"},
                           {nearby::Roads, IC_ROUTE, "Roads", ""}, {nearby::Towns, IC_HOME, "Towns", "Villages and neighbourhoods too"},
                           {nearby::Shelter, IC_TENT, "Shelter", "Huts, campsites, places to stay"}, {nearby::Food, IC_CAMPFIRE, "Food", "Shops, cafes, restaurants"},
                           {nearby::Medical, IC_PLUS, "Help", "Medical, rangers, police, fire"}, {nearby::Toilets, IC_TOILET_PAPER, "Toilets", ""},
                           {nearby::Parking, IC_PARKING, "Parking", "And trailheads"}, {nearby::Transit, IC_TRAIN, "Transit", "Trains, buses, ferries"},
                           {nearby::Parks, IC_TREES, "Parks", ""}, {nearby::Peaks, IC_MOUNTAIN, "Peaks", ""}, {nearby::Views, IC_EYE, "Views", "Viewpoints and waterfalls"}};
void showFind() {
  page(pickFor == 1 ? "Find a start" : pickFor == 2 ? "Find a target" : "Find", [] { guide::cancel(); if (pickFor) showEnd(pickFor == 1); else showMenu(); });
  auto g = guide::info();
  if (g.active && !pickFor) sign(IC_FLAG, g.name, "On the map now", showGuide);
  sign(IC_MAP_PIN, "Saved places", places::all().empty() ? "None yet. Use Save on the map" : fmt("%u saved", (unsigned)places::all().size()), [] { savedBack = showFind; showSaved(); });
  if (!pickFor) sign(IC_NAVIGATION, "Start to target", "Walk, hike, bike, drive, transit", showPlan);
  for (auto& k : kKinds) { auto kind = k.k; sign(k.icon, k.name, k.sub, [kind] { guide::search(kind); showNear(kind); }); }
}
// ---------- saved places ----------
void showRouting(Fn back);
std::string placeInfo(const places::Place& p) {
  double la = 0, lo = 0;
  Fix f = gps::last();
  if (f.valid) { la = f.lat; lo = f.lon; } else mapview::center(la, lo);
  const float far = geo::distance(la, lo, p.lat, p.lon);
  std::string s = f.valid && far < 10 ? "Here" : dist(far) + " " + nearby::direction(geo::bearing(la, lo, p.lat, p.lon));
  if (p.at) { time_t t = p.at + settings.tzMin * 60; struct tm m; gmtime_r(&t, &m); char d[24]; strftime(d, sizeof d, "  %e %b %H:%M", &m); s += d; }
  return s;
}
void showPlace(size_t i) {
  if (i >= places::all().size()) return showSaved();
  const auto p = places::all()[i];
  page("Saved place", showSaved);
  note(p.name, kCream);
  lv_obj_t* where = note(placeInfo(p));
  auto aim = [p] { guide::start = {}; guide::target = {true, p.name, {p.lat, p.lon}}; };
  wideBtn(body, (std::string("Go there: ") + route::name((route::Mode)settings.travel)).c_str(), kMoss, [aim, i] { aim(); guide::go((route::Mode)settings.travel); showRouting([i] { showPlace(i); }); });
  wideBtn(body, "Other ways to go", kWood, [aim] { aim(); showPlan(); });
  wideBtn(body, "Show on map", kWood, [p] { mapview::setFollow(false); mapview::setCenter(p.lat, p.lon); showMap(); });
  wideBtn(body, "Rename", kWood, [i, p] { showKeyboard("Name", p.name, false, [i](std::string n) { if (!n.empty() && !places::rename(i, n)) say("Could not save it"); showPlace(i); }, [i] { showPlace(i); }); });
  wideBtn(body, "Delete", kRed, [i, p] { confirm("Delete place?", p.name + " will be gone for good.", "Delete", [i] { places::remove(i); showSaved(); }, [i] { showPlace(i); }); });
  pageTick = [where, p] { lv_label_set_text(where, placeInfo(p).c_str()); };
}
void showSaved() {
  page("Saved places", [] { if (pickFor) showFind(); else savedBack(); });
  auto& v = places::all();
  if (v.empty()) { note("Nothing saved yet.\nTap Save on the map to keep the place where you are.", kCream); return; }
  Fix f = gps::last();
  double la = f.lat, lo = f.lon;
  if (!f.valid) { mapview::center(la, lo); note("No GPS position yet. Distances are from the middle of the map."); }
  std::vector<std::pair<float, size_t>> order;  // closest first
  for (size_t i = 0; i < v.size(); i++) order.push_back({geo::distance(la, lo, v[i].lat, v[i].lon), i});
  std::sort(order.begin(), order.end());
  for (auto& o : order) {
    const size_t i = o.second;
    sign(IC_MAP_PIN, v[i].name, placeInfo(v[i]), [i] {
      if (!pickFor) return showPlace(i);
      auto& p = places::all()[i];
      (pickFor == 1 ? guide::start : guide::target) = {true, p.name, {p.lat, p.lon}};
      pickFor = 0;
      showPlan();
    });
  }
}
void showRouting(Fn back) {
  lv_obj_t* s = blank();
  lv_obj_align(text(s, &font_m, kCream, "Finding the way"), LV_ALIGN_CENTER, 0, -84);
  lv_obj_t* n = text(s, &font_l, kBlaze, "0%");
  lv_obj_align(roundBtn(s, 76, IC_X, kWood, kCream, [back] { guide::cancel(); back(); }), LV_ALIGN_CENTER, 0, 110);
  pageTick = [n] {
    int p = guide::routing();
    if (p < 0) return showMap();
    lv_label_set_text(n, fmt("%d%%", p).c_str());
    lv_obj_align(n, LV_ALIGN_CENTER, 0, -14);
    lv_display_trigger_activity(nullptr);
  };
  load(s);
  pageTick();
}
void showNear(nearby::Kind k) {
  const KindLook* look = kKinds;
  for (auto& q : kKinds) if (q.k == k) look = &q;
  page(look->name, [] { guide::cancel(); showFind(); });
  static uint32_t shown;
  static bool was;
  shown = guide::version() - 1;
  was = true;
  pageTick = [k, look] {
    const bool busy = guide::searching();
    if (busy) lv_display_trigger_activity(nullptr);
    if (shown == guide::version() && busy == was) return;
    if (shown != guide::version() && busy && lv_obj_get_scroll_y(body) > 10) return;  // do not move the list under a finger
    shown = guide::version(); was = busy;
    lv_obj_clean(body);
    auto v = guide::results();
    if (busy) note(v.empty() ? "Looking on your maps..." : "Still looking further out...", kBlaze);
    if (!guide::fromGps()) note("No GPS position yet. Distances are from the middle of the map.");
    if (v.empty() && !busy) note("None found on the maps around you. A larger map may show some.", kCream);
    for (auto& p : v) sign(look->icon, p.name, dist(p.dist) + " " + nearby::direction(p.bearing) + (p.name == p.what ? "" : "  " + p.what), [p] { (pickFor == 1 ? guide::start : guide::target) = {true, p.name, {p.lat, p.lon}}; pickFor = 0; showPlan(); });
    if (k == nearby::Water && !v.empty()) note("Streams and springs may be dry. Treat their water before you drink it.");
  };
  pageTick();
}
// ---------- start to target ----------
void showEnd(bool first) {
  page(first ? "Start" : "Target", [] { pickFor = 0; showPlan(); });
  auto set = [first](const char* name) { double a, b; mapview::center(a, b); (first ? guide::start : guide::target) = {true, name, {a, b}}; };
  if (first) sign(IC_CURRENT_LOCATION, "My position", gps::last().valid ? "" : "Waiting for GPS", [] { guide::start = {}; showPlan(); });
  sign(IC_SEARCH, "Find a place", "From your maps", [first] { pickFor = first ? 1 : 2; showFind(); });
  sign(IC_MAP_PIN, "Middle of the map", "Move the map first, then pick this", [set] { set("Point on the map"); showPlan(); });
  if (!first && guide::start.set) sign(IC_ARROWS_EXCHANGE, "Swap start and target", "", [] { std::swap(guide::start, guide::target); showPlan(); });
}
void showPlan() {
  pickFor = 0;
  page("Route", [] { guide::cancel(); showFind(); });
  const bool gps = gps::last().valid;
  sign(IC_CURRENT_LOCATION, guide::start.set ? guide::start.name : gps ? "My position" : "Middle of the map", guide::start.set || gps ? "Start" : "Start, until GPS has a position", [] { showEnd(true); });
  sign(IC_FLAG, guide::target.set ? guide::target.name : "Choose a target", "Target", [] { showEnd(false); });
  if (!guide::target.set) return;
  static const char* const how[] = {"Shortest way on foot", "Prefers trails, minds the climb", "Prefers cycle paths and quiet roads", "Follows one-way streets", "Needs lines saved with the map"};
  for (int i = 0; i < route::Modes; i++) {
    const int m = i == 0 ? settings.travel : i <= settings.travel ? i - 1 : i;  // last used first
    sign(modeIcon(m), route::name((route::Mode)m), how[m], [m] { if (settings.travel != m) { settings.travel = (uint8_t)m; settings.save(); } guide::go((route::Mode)m); showRouting(showPlan); });
  }
}
void showGuide() {
  auto g = guide::info();
  page(g.arrived ? "Arrived" : route::name(g.mode), showMap);
  note(g.name, kCream);
  if (!g.arrived) {
    note(dist(g.left) + (g.mapped ? ", " + spell(g.seconds) : " in a straight line") + (g.up > 0 ? "\n" + height(g.up) + " to climb in all" : ""), kBlaze);
    if (!g.note.empty()) note(g.note, kRed);
    if (!g.mapped) note("Your maps show no way there. The broken line is only the direction.");
    else {
      if (g.offPath > 150) note(dist(g.offPath) + " of it is away from any mapped way.", kRed);
      const bool rides = std::any_of(guide::steps().begin(), guide::steps().end(), [](const route::Step& s) { return s.turn == route::Board; });
      note(g.mode == route::Transit ? (rides ? "Usual waiting times, not a timetable. Check departures." : "No line is faster than walking.") : g.mode == route::Drive ? "Set it before you drive. Without traffic. Signs come first." : "From map data. Check signs, closures and conditions.");
      auto& v = guide::steps();
      size_t shown = 0;
      for (size_t i = guide::nextStep(); i < v.size() && shown < 25; i++, shown++) {
        auto h = halves(v[i].text);
        if (i + 1 < v.size() && v[i + 1].at - v[i].at > 5) h.second += (h.second.empty() ? "Then " : ", then ") + dist(v[i + 1].at - v[i].at);
        sign(turnIcon(v[i].turn), h.first, h.second, [] {});
      }
      if (guide::nextStep() + shown < v.size()) note(fmt("and %u more", (unsigned)(v.size() - guide::nextStep() - shown)));
    }
    wideBtn(body, "New route from here", kMoss, [] { const auto m = guide::info().mode; guide::again(m); showRouting(showGuide); });
  }
  wideBtn(body, g.arrived ? "Done" : "Stop", kRed, [] { guide::stop(); showMap(); });
}

// ---------- hike ----------
void showHike() {
  lv_obj_t* s = blank();
  auto stat = [&](int x, int y, const char* name) {
    lv_obj_align(text(s, &font_s, kMuted, name), LV_ALIGN_CENTER, x, y - 22);
    lv_obj_t* v = text(s, &font_m, kCream, "-");
    lv_obj_align(v, LV_ALIGN_CENTER, x, y + 5);
    return v;
  };
  lv_obj_t* status = text(s, &font_s, kBlaze, "");
  lv_obj_t* big = text(s, &font_xl, kCream, "0.00");
  lv_obj_t* unit = text(s, &font_s, kMuted, settings.imperial ? "miles" : "kilometres");
  lv_obj_align(unit, LV_ALIGN_CENTER, 0, -74);
  lv_obj_t *tm = stat(-122, -22, "Time"), *sp = stat(0, -22, "Speed"), *al = stat(122, -22, "Altitude"), *up = stat(-122, 48, "Climbed"), *dn = stat(0, 48, "Descended"),
           *mv = stat(122, 48, "Moving");
  using recorder::State;
  auto st = recorder::state();
  auto place = [&](lv_obj_t* b, int x) { lv_obj_align(b, LV_ALIGN_CENTER, x, 134); };
  if (st == State::Idle) {
    lv_obj_t* b = wideBtn(s, "Start hike", kBlaze, [] {
      if (!recorder::start()) confirm("Can't record", "There is no free space for a new track. Delete a map or insert an SD card.", "Open storage", showStorage, showHike);
      else { mapview::setFollow(true); showHike(); }
    });
    lv_obj_set_width(b, 230);
    place(b, 0);
  } else {
    place(roundBtn(s, 76, st == State::Recording ? IC_PLAYER_PAUSE : IC_PLAYER_PLAY, kMoss, kCream, [st] { st == State::Recording ? recorder::pause() : recorder::resume(); showHike(); }), -52);
    place(roundBtn(s, 76, IC_FLAG, kRed, kCream, [] {
      page("Finish hike?", showHike);
      note("Your track is saved as a GPX file.", kCream);
      wideBtn(body, "Finish and save", kBlaze, [] {
        std::string p = recorder::finish();
        for (auto& f : storage::list("tracks", ".gpx")) if (f.path == p) return showTrail(f);
        showTrails();
      });
      wideBtn(body, "Keep hiking", kMoss, showHike);
    }), 52);
  }
  lv_obj_align(roundBtn(s, 56, IC_MAP_2, kWood, kCream, showMap), LV_ALIGN_BOTTOM_MID, 0, -8);
  pageTick = [=] {
    TrackStats t = recorder::stats();
    Fix f = gps::last();
    auto state = recorder::state();
    lv_label_set_text(status, recorder::lowSpace() ? "Storage full: track stopped" : !f.valid ? fmt("Finding satellites (%d in view)", f.inView).c_str()
                      : state == State::Recording ? "Recording" : state == State::Paused ? "Paused" : "Ready to go");
    lv_obj_align(status, LV_ALIGN_TOP_MID, 0, 44);
    lv_label_set_text(big, fmt("%.2f", t.dist / (settings.imperial ? 1609.34f : 1000.f)).c_str());
    lv_obj_align(big, LV_ALIGN_CENTER, 0, -118);
    lv_label_set_text(tm, hms(recorder::elapsed()).c_str());
    lv_label_set_text(sp, f.valid ? speed(f.speed).c_str() : "-");
    lv_label_set_text(al, f.valid ? height(f.alt).c_str() : "-");
    lv_label_set_text(up, height(t.up).c_str());
    lv_label_set_text(dn, height(t.down).c_str());
    lv_label_set_text(mv, hms(t.moving).c_str());
  };
  load(s);
  pageTick();
}

// ---------- saved trails ----------
// ---------- Notter: tasks, recorder, recordings ----------
namespace nt = notter;
std::string span(uint32_t s) { return s >= 3600 ? hms(s) : fmt("%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60)); }
bool notterOpen = false;
void showOlder();
uint32_t loudAt = 0;
void drawTalk() {
  const bool here = nt::face::page() == nt::face::Assistant;
  if (here != nt::talk::on()) { if (here) nt::talk::open(); else nt::talk::close(); }
  if (!here) return;
  using S = nt::talk::State;
  const S s = nt::talk::state();
  const std::string told = nt::talk::status(), radio = nt::air::state();
  nt::face::Talk t;
  t.voice = nt::voiceIndex(settings.voice.c_str()); t.level = nt::talk::level(); t.words = nt::talk::words();
  t.listening = s == S::Listening; t.speaking = s == S::Speaking; t.busy = s == S::Heard || s == S::Thinking;
  if (nt::mic::saving()) t.status = "Saving the note";
  else if (!nt::talk::laptop() && s != S::Speaking) { t.problem = true; t.status = nt::air::paired() && radio == "joining" ? "Joining Wi-Fi" : power.usb || radio == "online" ? "Open Notter on Mac" : nt::air::paired() ? "Wi-Fi not found" : "Connect to your Mac"; }
  else if (s == S::Idle) { t.status = told.empty() ? "Tap to talk" : told; t.problem = !told.empty(); }
  else if (s == S::Listening) t.status = "Listening";
  else if (s == S::Speaking) t.status = "Tap to interrupt";
  else t.status = told.empty() ? "Thinking" : told;
  if (loudAt && millis() - loudAt < 1500) { t.status = fmt("Volume %d%%", settings.noteVolume); t.problem = false; }
  nt::face::talk(t);
  if (s > S::Idle) lv_display_trigger_activity(nullptr);  // the screen stays on while they talk
}
void drawNotter() {
  static const char* trouble = "";
  static uint32_t tasksSeen, notesSeen;
  static int volume, older;
  static std::vector<nt::notes::Kept> kept;
  if (!notterOpen) {
    nt::face::Events e;
    e.record = [] { if (nt::mic::recording()) nt::recorder::stop(); else { nt::talk::close(); nt::recorder::start(); } };
    e.state = [](const std::string& id, char c) { trouble = nt::tasks::set(id, c) ? "" : "Task not saved"; };
    e.play = [](const std::string& n) { const std::string p = nt::notes::path(n); if (nt::recorder::playing() == p) nt::player::stop(); else nt::recorder::play(p); };
    e.remove = [](const std::string& n) { return nt::recorder::remove(n, true); };
    e.volume = [](int step) { settings.noteVolume = (uint8_t)std::clamp(settings.noteVolume + step, 0, 100); settings.save(); nt::player::setVolume(settings.noteVolume); loudAt = millis() | 1; };
    e.talk = nt::talk::press; e.voice = nt::talk::setVoice;
    e.older = showOlder;
    e.sync = nt::air::wake;
    const auto& p = theme::palette(settings.theme);
    nt::face::Style look;
    look.theme = settings.theme; look.back = p.ink; look.text = p.text; look.muted = p.muted; look.panel = p.panel; look.accent = p.accent; look.alert = (p.ink >> 8 & 255) > 128 ? 0xB0402A : p.alert;  // the light themes' own is too pale for text
    look.s = theme::face(&font_s); look.m = theme::face(&font_m);
    lv_obj_t* s = nt::face::build(e, look);
    pageTick = nullptr;
    load(s);
    trouble = "";
    tasksSeen = nt::tasks::rev() - 1; notesSeen = nt::notes::version() - 1; volume = -1;
    static lv_timer_t *timer, *quick;
    timer = lv_timer_create([](lv_timer_t*) { drawNotter(); }, 80, nullptr);
    quick = lv_timer_create([](lv_timer_t*) { if (nt::face::page() == nt::face::Assistant) { nt::talk::tick(); nt::face::animate(millis()); } }, 40, nullptr);
    notterOpen = true;
    pageLeave = [] { lv_timer_delete(timer); lv_timer_delete(quick); nt::talk::close(); notterOpen = false; nt::face::gone(); kept.clear(); };
  }
  nt::face::State f;
  f.battery = power.percent; f.charging = power.charging; f.usb = power.usb;
  f.recording = nt::mic::recording(); f.seconds = nt::mic::seconds(); f.level = nt::mic::level();
  f.waiting = nt::notes::waiting(); f.sending = nt::link::sending(); f.wifi = nt::air::status(); f.problem = trouble[0] ? trouble : nt::recorder::problem();
  if (const time_t t = time(nullptr); t > nt::notes::kClockValid) f.minuteOfDay = (int)((t + settings.tzMin * 60) % 86400 / 60);
  nt::face::show(f);
  drawTalk();
  if (const uint32_t r = nt::tasks::rev(); r != tasksSeen) { tasksSeen = r; int more = 0; const auto v = nt::tasks::list(more); nt::face::tasks(v, more); }
  if (nt::face::page() != nt::face::Recordings) return;  // reading the card takes a moment
  const uint32_t v = nt::notes::version();
  if (v != notesSeen || volume != settings.noteVolume) {
    if (v != notesSeen) { kept = nt::notes::kept(50); older = (int)storage::list("voice", ".wav").size(); }
    notesSeen = v; volume = settings.noteVolume;
    std::vector<nt::face::Note> l;
    for (auto& n : kept) {
      char b[40] = "Recording";
      if (const time_t at = nt::notes::madeAt(n.name)) { const time_t t = at + settings.tzMin * 60; struct tm m; gmtime_r(&t, &m); strftime(b, sizeof b, "%b %e, %H:%M", &m); }
      l.push_back({n.name, b, span(wav::seconds(n.size)) + (n.synced ? ", on laptop" : ", not synced"), n.synced});
    }
    nt::face::notes(l, volume, older);
  }
  const std::string p = nt::recorder::playing(), name = p.substr(p.rfind('/') + 1);
  std::string t;
  for (auto& n : kept) if (n.name == name) t = "Playing " + span(nt::player::seconds()) + " of " + span(wav::seconds(n.size));
  nt::face::playing(t.empty() ? "" : name, t.c_str());
}
void showNotter(nt::face::Page p) { drawNotter(); nt::face::page(p, false); drawNotter(); }
// Voice notes from before Notter. They are not synced unless they are moved to Notter.
void showOlderNote(const storage::FileInfo& f) {
  page("Voice note", showOlder);
  note(f.name, kCream);
  lv_obj_t* now = note("");
  wideBtn(body, "Play", kBlaze, [f] { if (nt::player::playing()) nt::player::stop(); else nt::recorder::play(f.path); });
  wideBtn(body, "Import to Notter", kMoss, [f] {
    struct tm m = {};
    time_t at = 0;  // "Note 2026-12-31 153101", in local time
    if (sscanf(f.name.c_str(), "Note %d-%d-%d %2d%2d%2d", &m.tm_year, &m.tm_mon, &m.tm_mday, &m.tm_hour, &m.tm_min, &m.tm_sec) == 6) { m.tm_year -= 1900; m.tm_mon--; at = mktime(&m) - settings.tzMin * 60; }  // the device itself runs on UTC
    nt::player::stop();
    if (nt::notes::import(f.path, at)) showNotter(nt::face::Recordings); else say("Could not move it");
  });
  wideBtn(body, "Delete", kRed, [f] { confirm("Delete note?", f.name + " will be gone for good.", "Delete", [f] { if (!storage::remove(f.path)) say("Could not delete it"); showOlder(); }, showOlder); });
  pageTick = [now] { lv_label_set_text(now, nt::player::playing() ? ("Playing " + span(nt::player::seconds()) + ". Tap Play to stop.").c_str() : nt::recorder::problem()); };
}
void showOlder() {
  page("Older notes", [] { showNotter(nt::face::Recordings); });
  auto v = storage::list("voice", ".wav");
  if (v.size() > 60) v.resize(60);
  for (auto& f : v) sign(IC_PLAYER_PLAY, f.name, span(wav::seconds(f.size)) + ", " + where(f.where), [f] { showOlderNote(f); });
  if (v.empty()) note("No older notes left.");
}

// ---------- SOS ----------
std::string sosPosition() {
  Fix f = gps::last();
  if (f.lat == 0 && f.lon == 0) return fmt("No position yet\n%d satellites in view", f.inView);
  std::string s = fmt("%.5f %c\n%.5f %c", fabs(f.lat), f.lat < 0 ? 'S' : 'N', fabs(f.lon), f.lon < 0 ? 'W' : 'E');
  return s + (f.valid ? "\n" + height(f.alt) : "\nLast known");
}
void showSosSignal(bool sound) {
  lv_obj_t* s = blank();
  lv_obj_set_style_bg_image_src(s, nullptr, 0);
  lv_obj_t* h = text(s, &font_xl, 0xFFFFFF, "SOS");
  lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 50);
  lv_obj_t* p = text(s, &font_l, 0xFFFFFF, "");
  lv_obj_set_style_text_align(p, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_t* q = text(s, &font_s, 0xFFFFFF, "Hold anywhere to stop");
  lv_obj_align(q, LV_ALIGN_BOTTOM_MID, 0, -50);
  lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s, [](lv_event_t*) { showSos(); }, LV_EVENT_LONG_PRESSED, nullptr);
  load(s);
  board::setBrightness(255);
  static lv_obj_t *S, *H, *P, *Q;
  S = s; H = h; P = p; Q = q;
  auto tick = [](lv_timer_t*) {
    static int last = -1;
    static uint32_t moved = 0;
    int on = audio::morseOn();
    if (!moved || millis() - moved > 1000) { moved = millis(); lv_label_set_text(P, sosPosition().c_str()); lv_obj_center(P); lv_display_trigger_activity(nullptr); }
    if (on == last && lv_color_eq(lv_obj_get_style_bg_color(S, LV_PART_MAIN), lv_color_hex(on ? 0xFFFFFF : 0x000000))) return;
    last = on;
    lv_obj_set_style_bg_color(S, lv_color_hex(on ? 0xFFFFFF : 0x000000), 0);
    for (auto* o : {H, P, Q}) lv_obj_set_style_text_color(o, lv_color_hex(on ? 0x000000 : 0xFFFFFF), 0);
  };
  sosTimer = lv_timer_create(tick, 25, nullptr);
  if (sound) audio::signal();
}
void showSos() {
  page("SOS", showMenu);
  lv_obj_t* p = text(body, &font_l, kCream, sosPosition().c_str());
  lv_obj_set_style_text_align(p, LV_TEXT_ALIGN_CENTER, 0);
  wideBtn(body, "Flash and sound SOS", kRed, [] { showSosSignal(true); });
  wideBtn(body, "Flash only", kWood, [] { showSosSignal(false); });
  note("This cannot call for help. Phone the emergency number and read out the position above.");
  pageTick = [p] { lv_label_set_text(p, sosPosition().c_str()); };
}


void showTrails() {
  page("Trails", showMenu);
  if (!mapview::route().empty()) sign(IC_MAP_OFF, "Hide shown trail", "", [] { mapview::clearRoute(); showTrails(); });
  auto t = storage::list("tracks", ".gpx"), r = storage::list("routes", ".gpx");
  for (auto& f : r) sign(IC_ROUTE, f.name, std::string("Route, ") + where(f.where), [f] { showTrail(f); });
  size_t n = 0;
  for (auto& f : t) { if (n++ >= 60) break; sign(IC_TREKKING, f.name, bytes(f.size) + ", " + where(f.where), [f] { showTrail(f); }); }
  if (t.empty() && r.empty()) note("Hikes you record appear here. You can also send GPX routes from the Quester app on your laptop.");
}
void showTrail(const storage::FileInfo& f) {
  TrackStats st;
  std::vector<float> ele;
  if (FILE* h = fopen(f.path.c_str(), "rb")) {
    int step = 1, i = 0;
    readGpx(h, [&](const TrackPoint& p) {
      st.add(p);
      if (i++ % step == 0) ele.push_back(p.ele);
      if (ele.size() >= 400) { for (size_t k = 0; k < 200; k++) ele[k] = ele[k * 2]; ele.resize(200); step *= 2; }
    });
    fclose(h);
  }
  page("Trail", showTrails);
  note(f.name, kCream);
  if (ele.size() > 3 && st.maxEle > st.minEle) {
    lv_obj_t* c = lv_chart_create(body);
    lv_obj_set_size(c, 360, 104);
    lv_obj_set_style_bg_color(c, C(kInk), 0);
    lv_obj_set_style_bg_opa(c, 190, 0);
    lv_obj_set_style_border_color(c, C(kEdge), 0);
    lv_obj_set_style_border_width(c, 2, 0);
    lv_obj_set_style_radius(c, 14, 0);
    lv_obj_set_style_size(c, 0, 0, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(c, 4, LV_PART_ITEMS);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_chart_set_div_line_count(c, 0, 0);
    lv_chart_set_type(c, LV_CHART_TYPE_LINE);
    float pad = std::max(5.f, (st.maxEle - st.minEle) * .1f);
    lv_chart_set_axis_range(c, LV_CHART_AXIS_PRIMARY_Y, (int)(st.minEle - pad), (int)(st.maxEle + pad));
    lv_chart_set_point_count(c, ele.size());
    auto* s = lv_chart_add_series(c, C(kBlaze), LV_CHART_AXIS_PRIMARY_Y);
    for (float e : ele) lv_chart_set_next_value(c, s, (int)e);
    note(height(st.minEle) + " to " + height(st.maxEle));
  }
  uint32_t dur = st.end > st.start ? st.end - st.start : 0;
  note(dist(st.dist) + (dur ? "   " + hms(dur) : "") + "\n+" + height(st.up) + "   -" + height(st.down), kCream);
  if (f.path.find("/routes/") != std::string::npos) wideBtn(body, "Follow", kMoss, [f] { if (guide::follow(f.path)) showMap(); });
  wideBtn(body, "Show on map", kBlaze, [f] { if (mapview::showRoute(f.path)) showMap(); });
  wideBtn(body, "Delete", kRed, [f] { confirm("Delete trail?", f.name + " will be gone for good.", "Delete", [f] { if (mapview::route() == f.path) mapview::clearRoute(); storage::remove(f.path); showTrails(); }, [f] { showTrail(f); }); });
}

// ---------- get maps ----------
struct Choice { std::string name; double lat = 0, lon = 0; bool fixed = false; download::Area box{}; int radius = 1, source = 0; bool high = false, relief = true; storage::Where where = storage::Where::Sd; } pick;
constexpr int kRadius[] = {5, 10, 20, 35, 50};

struct Async { volatile int state = 0; bool ok = false; std::vector<net::Place> places; std::string q; bool parks = false; double lat, lon; } job;
void startSearch(bool parks, const std::string& q) {
  if (job.state == 1) return;
  job.state = 1; job.parks = parks; job.q = q;
  Fix f = gps::last();
  if (f.valid) { job.lat = f.lat; job.lon = f.lon; } else mapview::center(job.lat, job.lon);
  if (xTaskCreatePinnedToCore([](void*) {
    for (int i = 0; i < 60 && net::state() != net::State::Online; i++) delay(250);
    job.ok = job.parks ? net::parksNear(job.lat, job.lon, job.places) : net::searchPlaces(job.q, job.places);
    job.state = 2;
    vTaskDelete(nullptr);
  }, "search", 10240, nullptr, 2, nullptr, 0) != pdPASS) { job.ok = false; job.state = 2; }
}
bool needWifi() {
  if (net::state() == net::State::Online || net::state() == net::State::Connecting) return false;
  if (!settings.networks.empty() && net::state() == net::State::Off) { net::setEnabled(true); return false; }
  page("Wi-Fi needed", showMenu);
  note("Connect to Wi-Fi once to download. After that the map works with no signal at all.", kCream);
  wideBtn(body, "Choose a network", kBlaze, showWifi);
  return true;
}
void showGetMaps() {
  if (download::busy() || download::progress().phase == download::Phase::Done) return showBuild();
  if (needWifi()) return;
  if (!storage::sdReady()) pick.where = storage::Where::Internal;
  page("Get maps", showMenu);
  auto choose = [](int src, const char* name) { pick.source = src; pick.fixed = false; pick.name = name; mapview::center(pick.lat, pick.lon); };
  Fix f = gps::last();
  sign(IC_CURRENT_LOCATION, "Around me", f.valid ? "Uses your GPS position" : "Waiting for a GPS fix", [choose] {
    Fix g = gps::last();
    if (!g.valid) return;
    choose(0, "Around me");
    pick.lat = g.lat; pick.lon = g.lon;
    showBuild();
  }, f.valid ? kBlaze : kMuted);
  sign(IC_MAP_2, "Where the map is", "Any spot you have panned to", [choose] { choose(1, "Map area"); showBuild(); });
  sign(IC_SEARCH, "Search any place", "Town, trail, mountain, park", showSearch);
  sign(IC_TREES, "Parks nearby", "Download a whole park", [] { startSearch(true, ""); showPlaces(true); });
}
void showSearch() {
  showKeyboard("Search", "", false, [](std::string q) { if (q.empty()) return; startSearch(false, q); showPlaces(false); }, showGetMaps);
}
void showPlaces(bool parks) {
  page(parks ? "Parks nearby" : "Results", showGetMaps);
  note("Searching...");
  pageTick = [parks] {
    if (job.state != 2) return;
    job.state = 0;
    lv_obj_clean(body);
    if (!job.ok) { note("The search service did not answer. Check Wi-Fi and try again."); return; }
    if (job.places.empty()) { note(parks ? "No named parks found around here. Search any place instead." : "Nothing found. Try a shorter name."); return; }
    for (auto& p : job.places)
      sign(p.park ? IC_TREES : IC_MAP_PIN, p.name, p.detail.empty() ? " " : p.detail, [p] {
        pick.name = p.name; pick.lat = p.lat; pick.lon = p.lon; pick.source = 2;
        // Parks and other large features come with their own outline; pad it by a kilometre.
        double km = geo::distance(p.minLat, p.minLon, p.maxLat, p.maxLon) / 1000;
        pick.fixed = p.park || (km > 4 && km < 160);
        auto a = download::around(p.minLat, p.minLon, 1), b = download::around(p.maxLat, p.maxLon, 1);
        pick.box = {a.minLat, a.minLon, b.maxLat, b.maxLon};
        showBuild();
      });
  };
}
void showBuild() {
  using download::Phase;
  auto pr = download::progress();
  if (pr.phase == Phase::Idle) {
    page("New map", showGetMaps);
    note(pick.name, kBlaze);
    if (pick.source == 2) sign(IC_LAYERS_INTERSECT, pick.fixed ? "Whole area" : "Radius", pick.fixed ? "Tap to use a radius instead" : "Tap to use the full outline", [] { pick.fixed = !pick.fixed; showBuild(); });
    if (!pick.fixed) {
      int km = kRadius[pick.radius];
      sign(IC_RULER_2, settings.imperial ? fmt("%d mile radius", (int)lroundf(km * .621f)) : fmt("%d km radius", km), "Tap to change", [] { pick.radius = (pick.radius + 1) % 5; showBuild(); });
    }
    sign(IC_ROUTE, pick.high ? "High detail" : "Standard detail", pick.high ? "Every building and path, about 3x size" : "Trails, water, peaks, roads", [] { pick.high = !pick.high; showBuild(); });
    sign(IC_MOUNTAIN, pick.relief ? "Contours included" : "No contours", "Elevation lines and hill shading", [] { pick.relief = !pick.relief; showBuild(); });
    sign(pick.where == storage::Where::Sd ? IC_DEVICE_SD_CARD : IC_CPU, fmt("Save to %s", pick.where == storage::Where::Sd ? "SD card" : "internal"),
         bytes(storage::freeBytes(pick.where)) + " free" + (storage::sdReady() ? "" : ", no SD card"), [] {
           pick.where = pick.where == storage::Where::Internal && storage::sdReady() ? storage::Where::Sd : storage::Where::Internal;
           showBuild();
         });
    wideBtn(body, "Check size", kBlaze, [] {
      download::Request r;
      r.name = pick.name;
      r.area = pick.fixed ? pick.box : download::around(pick.lat, pick.lon, kRadius[pick.radius]);
      r.maxZoom = pick.high ? 15 : 14;
      r.relief = pick.relief;
      r.where = pick.where;
      download::plan(r);
      showBuild();
    });
    return;
  }
  // Progress runs around the rim of the screen.
  lv_obj_t* s = blank();
  lv_obj_t* arc = lv_arc_create(s);
  lv_obj_set_size(arc, 446, 446);
  lv_obj_center(arc);
  lv_arc_set_rotation(arc, 270);
  lv_arc_set_bg_angles(arc, 0, 360);
  lv_arc_set_range(arc, 0, 1000);
  lv_obj_remove_style(arc, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(arc, 14, 0);
  lv_obj_set_style_arc_color(arc, C(kWood), 0);
  lv_obj_set_style_arc_width(arc, 14, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(arc, C(kBlaze), LV_PART_INDICATOR);
  lv_obj_t* title = text(s, &font_l, kCream, "");
  lv_obj_t* name = text(s, &font_m, kBlaze, pr.name.c_str());
  lv_obj_t* info = text(s, &font_m, kMuted, "");
  lv_obj_set_width(info, 330);
  lv_label_set_long_mode(info, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(info, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(title, LV_ALIGN_CENTER, 0, -112);
  lv_obj_align(name, LV_ALIGN_CENTER, 0, -70);
  lv_obj_align(info, LV_ALIGN_CENTER, 0, -8);
  lv_obj_t* act = wideBtn(s, "Cancel", kWood, [] {
    switch (download::progress().phase) {
      case Phase::Ready: if (download::progress().total + 65536 < storage::freeBytes(download::request().where)) download::start(); return;
      case Phase::Done: {
        auto a = download::request().area;
        download::reset();
        mapview::setFollow(false);
        mapview::setCenter((a.minLat + a.maxLat) / 2, (a.minLon + a.maxLon) / 2);
        mapview::reloadStyle();
        return showMap();
      }
      case Phase::Failed: case Phase::Cancelled: download::reset(); return showGetMaps();
      default: download::cancel();
    }
  });
  lv_obj_set_width(act, 220);
  lv_obj_align(act, LV_ALIGN_CENTER, 0, 88);
  lv_obj_align(roundBtn(s, 56, IC_CHEVRON_LEFT, kWood, kCream, [] {
    auto p = download::progress().phase;
    if (p == Phase::Ready || p == Phase::Failed || p == Phase::Cancelled) { download::reset(); while (download::busy()) delay(10); download::reset(); showBuild(); }
    else showMenu();
  }), LV_ALIGN_BOTTOM_MID, 0, -26);
  pageTick = [=] {
    auto p = download::progress();
    auto freeB = storage::freeBytes(download::request().where);
    bool fits = p.total + 65536 < freeB;
    const char *t = "", *a = "Cancel";
    std::string i;
    switch (p.phase) {
      case Phase::Planning: t = "Surveying"; i = "Working out the exact size"; break;
      case Phase::Ready: t = "Ready"; i = bytes(p.total) + (fits ? " to download\n" : " needed\n") + bytes(freeB) + " free on " + where(download::request().where); a = fits ? "Download" : "Too big"; break;
      case Phase::Map: t = "Trails"; break;
      case Phase::Relief: t = "Terrain"; break;
      case Phase::Finishing: t = "Finishing"; break;
      case Phase::Done: t = "Map ready"; i = "Works with no signal from now on"; a = "Open map"; break;
      case Phase::Failed: t = "Stopped"; i = p.error; a = "Start over"; break;
      case Phase::Cancelled: t = "Cancelled"; i = "Nothing was kept"; a = "Start over"; break;
      default: break;
    }
    if (i.empty()) i = bytes(p.done) + " of " + bytes(p.total) + fmt("\n%.0f KB/s", p.kbps);
    lv_arc_set_value(arc, p.total ? (int)(p.done * 1000 / p.total) : 0);
    lv_label_set_text(title, t);
    lv_label_set_text(info, i.c_str());
    lv_label_set_text(lv_obj_get_child(act, 0), a);
  };
  load(s);
  pageTick();
}

// ---------- storage ----------
void showStorage() {
  page("Storage", showMenu);
  auto bar = [](storage::Where w, const char* icon, const char* name) {
    uint64_t t = storage::total(w), fr = storage::freeBytes(w);
    lv_obj_t* r = plank(body, 88);
    lv_obj_align(text(r, &icon_m, kBlaze, icon), LV_ALIGN_LEFT_MID, 14, 0);
    lv_obj_align(text(r, &font_m, kCream, name), LV_ALIGN_TOP_LEFT, 64, 8);
    lv_obj_align(text(r, &font_s, kMuted, (bytes(fr) + " free of " + bytes(t)).c_str()), LV_ALIGN_TOP_LEFT, 64, 37);
    lv_obj_t* b = lv_bar_create(r);
    lv_obj_set_size(b, 276, 8);
    lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, 64, -11);
    lv_obj_set_style_bg_color(b, C(kInk), 0);
    lv_obj_set_style_bg_opa(b, 255, 0);
    lv_obj_set_style_bg_color(b, C(kMoss), LV_PART_INDICATOR);
    lv_bar_set_value(b, t ? (int)((t - fr) * 100 / t) : 0, LV_ANIM_OFF);
  };
  bar(storage::Where::Internal, IC_CPU, "Internal");
  if (storage::sdReady()) bar(storage::Where::Sd, IC_DEVICE_SD_CARD, "SD card");
  else if (storage::sdPresentUnreadable())
    sign(IC_ALERT_TRIANGLE, "SD card not readable", "Needs FAT32. Tap for options", [] {
      confirm("Format card?", "This card is not FAT32 (cards over 32 GB usually ship as exFAT). Formatting erases everything on it.", "Erase and format", [] {
        page("Formatting", showStorage);
        note("This can take a minute...", kCream);
        lv_refr_now(nullptr);
        if (storage::formatSd()) showStorage();
        else { lv_obj_clean(body); note("Formatting failed. Try the card in a computer.", kCream); }
      }, showStorage);
    });
  else sign(IC_DEVICE_SD_CARD, "No SD card", "Insert one and tap to check", [] { storage::mountSd(); maps.rescan(); mapview::reloadStyle(); showStorage(); }, kMuted);
  note("Installed maps");
  auto l = maps.list();
  for (auto& m : l)
    sign(IC_MAP_2, m.name, bytes(m.size) + ", " + where(m.where) + (m.relief ? ", contours" : ""), [m] {
      page("Map", showStorage);
      note(m.name, kBlaze);
      note(fmt("%s on %s\nZoom detail %d", bytes(m.size).c_str(), where(m.where), m.maxZoom), kCream);
      wideBtn(body, "Open", kBlaze, [m] { mapview::setFollow(false); mapview::setCenter((m.minLat + m.maxLat) / 2, (m.minLon + m.maxLon) / 2); showMap(); });
      wideBtn(body, "Delete", kRed, [m] { confirm("Delete map?", m.name + " can be downloaded again later.", "Delete", [m] { maps.remove(m.path); mapview::reloadStyle(); showStorage(); }, showStorage); });
    });
  if (l.empty()) sign(IC_DOWNLOAD, "Get your first map", "", showGetMaps);
}

// ---------- wi-fi ----------
void showWifi() {
  page("Wi-Fi", showMenu);
  static int lastState; static bool lastScan; static size_t lastN;
  using net::State;
  State st = net::state();
  lastState = (int)st; lastScan = net::scanning(); lastN = net::results().size();
  const char* t = st == State::Online ? "Connected" : st == State::Connecting ? "Connecting" : st == State::Hotspot ? "Hotspot on" : st == State::Off ? "Off" : "Not connected";
  sign(st == State::Off ? IC_WIFI_OFF : IC_WIFI, t, st == State::Off ? "Tap to turn on" : (st == State::Failed ? std::string("Pick a network below") : net::ssid()) + ". Tap to turn off",
       [] { if (net::state() == State::Off) { net::setEnabled(true); if (settings.networks.empty()) net::scan(); } else net::setEnabled(false); showWifi(); }, st == State::Online || st == State::Hotspot ? theme::good() : kBlaze);
  if (st == State::Online || st == State::Hotspot) sign(IC_CPU, "Laptop link", "Address and access code", showLink);
  if (st != State::Hotspot) sign(IC_ANTENNA, "Use without Wi-Fi", "Quester makes its own hotspot", [] { net::startHotspot(); showLink(); });
  if (st != State::Off && st != State::Hotspot) {
    sign(IC_REFRESH, net::scanning() ? "Scanning..." : "Scan for networks", "", [] { net::scan(); showWifi(); });
    for (auto& a : net::results()) {
      bool known = std::any_of(settings.networks.begin(), settings.networks.end(), [&](auto& n) { return n.first == a.ssid; });
      sign(IC_WIFI, a.ssid, known ? "Saved" : a.open ? "Open network" : fmt("Secured, %s signal", a.rssi > -60 ? "strong" : a.rssi > -75 ? "fair" : "weak"), [a, known] {
        if (known) for (auto& n : settings.networks) if (n.first == a.ssid) { auto c = n; net::connect(c.first, c.second); return showWifi(); }
        if (a.open) { net::connect(a.ssid, ""); return showWifi(); }
        showKeyboard(a.ssid.c_str(), "", true, [a](std::string p) { net::connect(a.ssid, p); showWifi(); }, showWifi);
      });
    }
  }
  pageTick = [] { if ((int)net::state() != lastState || net::scanning() != lastScan || net::results().size() != lastN) showWifi(); };
}
void showLink() {
  if (net::state() != net::State::Online && net::state() != net::State::Hotspot) return showWifi();
  page("Laptop link", showWifi);
  if (net::state() == net::State::Hotspot) note("Join this Wi-Fi on your laptop:\n" + net::hotspotName() + "\nPassword: " + net::hotspotPass(), kCream);
  note("Open the Quester app on your laptop and enter", kCream);
  note("Address  " + net::ip(), kBlaze);
  note("Access code  " + std::to_string(settings.pin), kBlaze);
  note("With a USB cable you need neither.");
}

// ---------- compass ----------
void showSettings();
float northError() {  // from magnetic to true north, here
  static float d = 0;
  static uint32_t at = 0;
  if (!at || millis() - at > 60000) {
    Fix f = gps::last();
    double la = f.lat, lo = f.lon;
    if (la == 0 && lo == 0) mapview::center(la, lo);
    d = magnetic::declination(la, lo, 0, magnetic::yearOf((uint32_t)time(nullptr)));
    at = millis() | 1;
  }
  return d;
}
float wrap(float d) { d = fmodf(d, 360); return d < 0 ? d + 360 : d; }
float trueHeading(const compass::State& s) { return wrap(s.magnetic + northError() + settings.compassOffset); }
std::string headingText(const compass::State& s) {
  if (!s.present) return "No sensor found";
  if (!s.valid) return "Starting";
  if (!s.mag) return settings.compassSaved ? "Turn the device a little" : "Needs calibrating";
  float h = trueHeading(s);
  static const char* q[4] = {"", "poor", "good", "very good"};
  return fmt("%d\u00B0 %s, %s", (int)lroundf(h) % 360, nearby::direction(h), q[s.mag & 3]);
}
void showCompass();
int calStage = 0;  // 0 off, 1 running, 2 saved, 3 saved with tilt
void showCompassCal() {
  page("Calibrate", showCompass);
  calStage = 1;
  compass::restart(nullptr);
  pageLeave = [] {
    if (calStage == 1) compass::restart(settings.compassSaved ? settings.compassCal : nullptr);  // not finished: keep the old one
    calStage = 0;
  };
  note("1. Lay it still for 3 seconds.\n2. Move it slowly in a figure eight, turning it over, away from metal and magnets.", kCream);
  lv_obj_t* a = sign(IC_CLOCK, "Still", " ", nullptr);
  lv_obj_t* b = sign(IC_COMPASS, "Figure eight", " ", nullptr);
  lv_obj_t* c = sign(IC_MOUNTAIN, "Tilt (optional)", " ", nullptr);
  lv_obj_t* r = note(" ", kBlaze);
  pageTick = [=] {
    auto s = compass::state();
    auto step = [](int n) { return n == 3 ? std::string("Done") : fmt("%d of 3", n); };
    lv_label_set_text(a, step(s.gyro).c_str());
    lv_label_set_text(b, step(s.mag).c_str());
    lv_label_set_text(c, s.acc == 3 ? "Done" : (fmt("%d of 3", s.acc) + ". Rest it on each side").c_str());
    if (s.valid && s.mag == 3 && s.gyro == 3 && (calStage == 1 || (calStage == 2 && s.acc == 3))) { calStage = s.acc == 3 ? 3 : 2; compass::capture(); }
    lv_label_set_text(r, !s.present ? "Restarting the sensor" : calStage >= 2 ? "Saved. You can go back." : "");
    lv_display_trigger_activity(nullptr);  // stay on while the device is being turned
  };
  pageTick();
}
std::string offsetText() { return fmt(settings.compassOffset ? "%+d\u00B0" : "%d\u00B0", settings.compassOffset); }
void showCompassOffset() {
  page("Offset", [] { settings.save(); showCompass(); });
  lv_obj_t* h = sign(IC_COMPASS, "Heading", " ", nullptr);
  lv_obj_t* o = text(body, &font_l, kBlaze, offsetText().c_str());
  auto turn = [o](int by) {
    int v = settings.compassOffset + by;
    settings.compassOffset = (int16_t)(v > 180 ? v - 360 : v <= -180 ? v + 360 : v);
    lv_label_set_text(o, offsetText().c_str());
    if (pageTick) { Fn f = pageTick; f(); }
  };
  lv_obj_t* row = box(body);
  lv_obj_set_size(row, lv_pct(100), 64);
  static const int by[4] = {-10, -1, 1, 10};
  for (int i = 0; i < 4; i++) {
    lv_obj_t* k = plank(row, 64);
    lv_obj_set_width(k, 86);
    lv_obj_align(k, LV_ALIGN_LEFT_MID, i * 95, 0);
    lv_obj_center(text(k, &font_m, kCream, fmt("%+d", by[i]).c_str()));
    int n = by[i];
    click(k, [turn, n] { turn(n); });
  }
  wideBtn(body, "Top points north now", kMoss, [turn] {
    auto s = compass::state();
    if (s.valid && s.mag) turn((int)lroundf(-remainderf(trueHeading(s), 360)));
  });
  wideBtn(body, "Reset to 0", kWood, [turn] { turn(-settings.compassOffset); });
  note("Use it when the sensor is not lined up with the screen.");
  pageTick = [h] { lv_label_set_text(h, headingText(compass::state()).c_str()); };
  pageTick();
}
void showCompass() {
  page("Compass", [] { showSettings(); });
  lv_obj_t* h = sign(IC_COMPASS, "Heading", " ", nullptr);
  sign(IC_REFRESH, "Calibrate", settings.compassSaved ? "Saved. Repeat it if north drifts" : "Not done yet", showCompassCal);
  sign(IC_CURRENT_LOCATION, "Offset " + offsetText(), "If it is not lined up", showCompassOffset);
  sign(IC_STACK_2, settings.compassDown ? "Sensor faces down" : "Sensor faces up", "Tap if the heading turns the wrong way", [] { settings.compassDown = !settings.compassDown; settings.save(); compass::setFaceDown(settings.compassDown); showCompass(); });
  note(fmt("Magnetic north is %.1f\u00B0 %s of true north here. This is corrected for you.", fabsf(northError()), northError() < 0 ? "west" : "east"));
  pageTick = [h] { lv_label_set_text(h, headingText(compass::state()).c_str()); };
  pageTick();
}

// ---------- settings ----------
lv_obj_t* slider(const char* icon, const char* name, int lo, int hi, int v) {
  lv_obj_t* r = plank(body, 84);
  lv_obj_align(text(r, &icon_m, kBlaze, icon), LV_ALIGN_LEFT_MID, 14, 0);
  lv_obj_align(text(r, &font_m, kCream, name), LV_ALIGN_TOP_LEFT, 64, 8);
  lv_obj_t* sl = lv_slider_create(r);
  lv_obj_set_size(sl, 262, 14);
  lv_obj_align(sl, LV_ALIGN_BOTTOM_LEFT, 70, -17);
  lv_slider_set_range(sl, lo, hi);
  lv_slider_set_value(sl, v, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(sl, C(kBlaze), LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(sl, C(kCream), LV_PART_KNOB);
  lv_obj_set_style_bg_color(sl, C(kInk), 0);
  lv_obj_set_ext_click_area(sl, 14);
  return sl;
}
void showAudio() {
  page("Audio", [] { settings.save(); showSettings(); });
  static const auto title = [](uint8_t v, bool peep) { return std::string(peep ? "Charging sound " : "Playback ") + (v ? fmt("%d%%", v) : "off"); };
  for (bool peep : {true, false}) {
    const uint8_t v = peep ? settings.peepVolume : settings.noteVolume;
    lv_obj_t* sl = slider(peep ? IC_BATTERY_CHARGING : IC_VOLUME, title(v, peep).c_str(), 0, 100, v);
    lv_obj_add_event_cb(sl, [](lv_event_t* e) {
      const bool peep = lv_event_get_user_data(e);
      uint8_t& v = peep ? settings.peepVolume : settings.noteVolume;
      lv_obj_t* o = (lv_obj_t*)lv_event_get_target(e);
      const lv_event_code_t c = lv_event_get_code(e);
      if (c == LV_EVENT_VALUE_CHANGED) { v = (uint8_t)lv_slider_get_value(o); lv_label_set_text(lv_obj_get_child(lv_obj_get_parent(o), 1), title(v, peep).c_str()); }
      else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {  // let it be heard, but never cut off a recording
        settings.save();
        if (audio::state() == audio::State::Peep) audio::stop();
        audio::peep(settings.theme, v);
      }
    }, LV_EVENT_ALL, (void*)(intptr_t)peep);
  }
  note("Let go of a slider to hear that volume. Playback is for voice notes, which can sound quieter than this sample.");
  note("The SOS signal always plays at its own full volume.");
}
void showSettings() {
  int y = body && lv_obj_is_valid(body) ? lv_obj_get_scroll_y(body) : 0;
  static bool inside = false;
  page("Settings", [] { inside = false; settings.save(); showMenu(); });
  auto redo = [] { inside = true; settings.save(); showSettings(); };
  lv_obj_add_event_cb(slider(IC_SUN, "Brightness", 20, 255, settings.brightness), [](lv_event_t* e) { settings.brightness = (uint8_t)lv_slider_get_value((lv_obj_t*)lv_event_get_target(e)); board::setBrightness(bright()); }, LV_EVENT_VALUE_CHANGED, nullptr);
  auto flip = [redo](bool Settings::*m, bool map) { return [=] { settings.*m = !(settings.*m); if (map) mapview::reloadStyle(); redo(); }; };
  lv_obj_t* tr = plank(body, 84);
  lv_obj_align(text(tr, &icon_m, kBlaze, IC_MAP_2), LV_ALIGN_LEFT_MID, 14, 0);
  lv_obj_align(text(tr, &font_s, kMuted, "Theme"), LV_ALIGN_TOP_LEFT, 66, 6);
  lv_obj_t* dd = lv_dropdown_create(tr);
  std::string names;
  for (int i = 0; i < theme::Count; i++) names += std::string(i ? "\n" : "") + theme::palette(i).name;
  lv_dropdown_set_options(dd, names.c_str());
  lv_dropdown_set_selected(dd, settings.theme);
  lv_dropdown_set_symbol(dd, nullptr);
  lv_obj_set_size(dd, 292, 46);
  lv_obj_align(dd, LV_ALIGN_BOTTOM_LEFT, 62, -6);
  lv_obj_t* dl = lv_dropdown_get_list(dd);
  for (lv_obj_t* o : {dd, dl}) {
    lv_obj_set_style_text_font(o, theme::face(&font_m), 0);
    lv_obj_set_style_text_color(o, C(kCream), 0);
    lv_obj_set_style_bg_color(o, C(o == dd ? kInk : kWood), 0);
    lv_obj_set_style_bg_opa(o, 255, 0);
    lv_obj_set_style_border_color(o, C(kEdge), 0);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_radius(o, 12, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
  }
  lv_obj_set_style_pad_ver(dd, 7, 0);
  lv_obj_t* down = text(dd, &icon_s, kBlaze, IC_CHEVRON_RIGHT);
  lv_obj_align(down, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_set_style_transform_pivot_x(down, lv_pct(50), 0);
  lv_obj_set_style_transform_pivot_y(down, lv_pct(50), 0);
  lv_obj_set_style_transform_rotation(down, 900, 0);
  lv_obj_set_style_text_line_space(dl, 18, 0);
  lv_obj_set_style_max_height(dl, 194, 0);
  for (auto st : {LV_STATE_CHECKED, LV_STATE_PRESSED, (lv_state_t)(LV_STATE_CHECKED | LV_STATE_PRESSED)}) {
    lv_obj_set_style_bg_color(dl, C(kBlaze), (lv_style_selector_t)LV_PART_SELECTED | (lv_style_selector_t)st);
    lv_obj_set_style_text_color(dl, C(kInk), (lv_style_selector_t)LV_PART_SELECTED | (lv_style_selector_t)st);
  }
  lv_obj_add_event_cb(dd, [](lv_event_t* e) { settings.save(); setTheme((int)lv_dropdown_get_selected((lv_obj_t*)lv_event_get_target(e))); }, LV_EVENT_VALUE_CHANGED, nullptr);
  sign(IC_COMPASS, settings.rim ? "Compass rim on" : "Compass rim off", "Around the map in all themes", [redo] { settings.rim = !settings.rim; rebuildMap(); redo(); });
  if (settings.rim) lv_obj_add_event_cb(slider(IC_COMPASS, "Rim thickness", theme::kRimMin, theme::kRimMax, settings.rimWidth), [](lv_event_t* e) {
    static lv_obj_t* sample = nullptr;  // the ring itself, around this page, while the finger is on the slider
    lv_event_code_t c = lv_event_get_code(e);
    lv_obj_t* o = (lv_obj_t*)lv_event_get_target(e);
    if (c == LV_EVENT_PRESSED) sample = theme::compassRing(lv_obj_get_screen(o));
    else if (c == LV_EVENT_VALUE_CHANGED) { settings.rimWidth = (uint8_t)lv_slider_get_value(o); if (sample) lv_obj_invalidate(sample); }
    else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) { if (sample) { lv_obj_delete(sample); sample = nullptr; } settings.save(); rebuildMap(); }
    else if (c == LV_EVENT_DELETE) sample = nullptr;
  }, LV_EVENT_ALL, nullptr);
  sign(IC_NAVIGATION, settings.turnMap ? "Map turns with you" : "North stays up", "Turning needs the compass", flip(&Settings::turnMap, false));
  if (theme::mapStyle(settings.theme) == 0) sign(settings.night ? IC_MOON : IC_SUN, settings.night ? "Night map" : "Day map", "Night saves battery", flip(&Settings::night, true));
  sign(IC_RULER_2, settings.imperial ? "Miles and feet" : "Kilometres and metres", "", flip(&Settings::imperial, true));
  sign(IC_STACK_2, settings.contours ? "Contour lines on" : "Contour lines off", "", flip(&Settings::contours, true));
  sign(IC_MOUNTAIN, settings.relief ? "Hill shading on" : "Hill shading off", "", flip(&Settings::relief, true));
  sign(IC_MOON, settings.saver ? "Power saving on" : "Power saving off", "Or swipe down and hold in the middle", [redo] { setSaver(!settings.saver); redo(); });
  sign(IC_CURRENT_LOCATION, "Compass", compass::state().present ? "Calibration and offset" : "No sensor found", [] { inside = false; settings.save(); showCompass(); });
  sign(IC_VOLUME, "Audio", "Charging sound and playback volume", [] { inside = false; settings.save(); showAudio(); });
  sign(IC_CLOCK, settings.sleepSec ? fmt("Screen off after %d s", settings.sleepSec) : std::string("Screen always on"), "Recording continues while it is off", [redo] {
    static const uint16_t o[] = {15, 30, 60, 180, 0};
    int i = 0;
    while (i < 4 && o[i] != settings.sleepSec) i++;
    settings.sleepSec = o[(i + 1) % 5];
    redo();
  });
  sign(IC_BULB, settings.tapWake ? "Tap wakes screen" : "Only buttons wake", "", flip(&Settings::tapWake, false));
  static const char* const speed[3] = {"Charging: normal", "Charging: fast", "Charging: fastest"};
  static const char* const fits[3] = {"200 mA, for any battery from 400 mAh", "400 mA, needs 800 mAh or more", "800 mA, needs 1600 mAh or more"};
  sign(IC_BATTERY_CHARGING, speed[settings.charge], fits[settings.charge], [redo] { uint8_t n = (settings.charge + 1) % 3; if (board::setCharge(n)) settings.charge = n; redo(); });
  sign(IC_WORLD, fmt("Time zone UTC%+d:%02d", settings.tzMin / 60, abs(settings.tzMin) % 60), "Tap for +30 min. The laptop app sets it too", [redo] { settings.tzMin += 30; if (settings.tzMin > 840) settings.tzMin = -720; redo(); });
  sign(IC_CPU, std::string("Quester ") + ota::version(), "Update it from the laptop app", [] {});
  sign(IC_POWER, "Power off", "", [] {
    if (recorder::state() != recorder::State::Idle) return confirm("Hike running", "Finish your hike before switching off.", "Go to hike", showHike, showSettings);
    settings.save();
    board::powerOff();
  }, kRed);
  note("Map data from OpenStreetMap contributors via Protomaps. Elevation from Terrain Tiles (AWS Open Data).");
  if (inside) { lv_obj_update_layout(body); lv_obj_scroll_to_y(body, y, LV_ANIM_OFF); }
  inside = false;
}

// ---------- keyboard ----------
void showKeyboard(const char* title, const std::string& init, bool secret, std::function<void(std::string)> ok, Fn back) {
  static const char* lower[] = {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n", "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n", "ABC", "z", "x", "c", "v", "b", "n", "m", "Del", "\n", " ", "123", "Space", "Done", " ", ""};
  static const char* upper[] = {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n", "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n", "abc", "Z", "X", "C", "V", "B", "N", "M", "Del", "\n", " ", "123", "Space", "Done", " ", ""};
  static const char* digit[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n", "@", "#", "$", "_", "&", "-", "+", "(", ")", "\n", "#+=", "*", "\"", "'", ":", ";", "!", "?", "Del", "\n", " ", "abc", "Space", "Done", " ", ""};
  static const char* extra[] = {"[", "]", "{", "}", "<", ">", "^", "%", "=", "~", "\n", "/", "\\", "|", "`", ",", ".", "-", "_", "+", "\n", "123", "*", "\"", "'", ":", ";", "!", "?", "Del", "\n", " ", "abc", "Space", "Done", " ", ""};
  static lv_buttonmatrix_ctrl_t ctrl[33];
  for (int i = 0; i < 33; i++) ctrl[i] = LV_BUTTONMATRIX_CTRL_WIDTH_1;
  ctrl[28] = (lv_buttonmatrix_ctrl_t)(LV_BUTTONMATRIX_CTRL_HIDDEN | 2); ctrl[29] = (lv_buttonmatrix_ctrl_t)3; ctrl[30] = (lv_buttonmatrix_ctrl_t)6; ctrl[31] = (lv_buttonmatrix_ctrl_t)4;
  ctrl[32] = (lv_buttonmatrix_ctrl_t)(LV_BUTTONMATRIX_CTRL_HIDDEN | 2);
  struct K { std::string s; std::function<void(std::string)> ok; lv_obj_t* out; bool secret; };
  lv_obj_t* s = blank();
  lv_obj_t* tl = text(s, &font_m, kMuted, title);
  lv_obj_set_width(tl, 220);
  lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
  lv_obj_set_height(tl, 30);
  lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(tl, LV_ALIGN_TOP_MID, 0, 34);
  lv_obj_t* f = plank(s, 58);
  lv_obj_set_width(f, 340);
  lv_obj_align(f, LV_ALIGN_TOP_MID, 0, 74);
  auto* k = new K{init, std::move(ok), text(f, &font_m, kCream, ""), secret};
  lv_obj_set_width(k->out, 310);
  lv_obj_set_height(k->out, 30);
  lv_label_set_long_mode(k->out, LV_LABEL_LONG_CLIP);
  lv_obj_center(k->out);
  lv_label_set_text(k->out, (init + "|").c_str());
  lv_obj_t* m = lv_buttonmatrix_create(s);
  lv_obj_set_size(m, 432, 248);
  lv_obj_align(m, LV_ALIGN_TOP_MID, 0, 144);
  lv_buttonmatrix_set_map(m, lower);
  lv_buttonmatrix_set_ctrl_map(m, ctrl);
  lv_obj_set_style_bg_opa(m, 0, 0);
  lv_obj_set_style_border_width(m, 0, 0);
  lv_obj_set_style_pad_all(m, 2, 0);
  lv_obj_set_style_pad_gap(m, 5, 0);
  lv_obj_set_style_text_font(m, theme::face(&font_m), LV_PART_ITEMS);
  lv_obj_set_style_text_color(m, C(kCream), LV_PART_ITEMS);
  lv_obj_set_style_bg_color(m, C(kWood), LV_PART_ITEMS);
  lv_obj_set_style_bg_color(m, C(kBlaze), (lv_style_selector_t)((uint32_t)LV_PART_ITEMS | (uint32_t)LV_STATE_PRESSED));
  lv_obj_set_style_shadow_width(m, 0, LV_PART_ITEMS);
  lv_obj_set_style_radius(m, 9, LV_PART_ITEMS);
  lv_obj_add_event_cb(m, [](lv_event_t* e) {
    auto* k = (K*)lv_event_get_user_data(e);
    auto* m = (lv_obj_t*)lv_event_get_target(e);
    if (lv_event_get_code(e) == LV_EVENT_DELETE) { delete k; return; }
    if (lv_event_get_code(e) != LV_EVENT_VALUE_CHANGED) return;
    const char* t = lv_buttonmatrix_get_button_text(m, lv_buttonmatrix_get_selected_button(m));
    if (!t) return;
    std::string b = t;
    if (b == "Done") { auto f = k->ok; std::string v = k->s; f(v); return; }
    if (b == "ABC") lv_buttonmatrix_set_map(m, upper);
    else if (b == "abc") lv_buttonmatrix_set_map(m, lower);
    else if (b == "123") lv_buttonmatrix_set_map(m, digit);
    else if (b == "#+=") lv_buttonmatrix_set_map(m, extra);
    else if (b == "Del") { if (!k->s.empty()) k->s.pop_back(); }
    else if (k->s.size() < 63) k->s += b == "Space" ? " " : b;
    std::string v = k->s.size() > 22 ? k->s.substr(k->s.size() - 22) : k->s;
    lv_label_set_text(k->out, (v + "|").c_str());
  }, LV_EVENT_ALL, k);
  lv_obj_align(roundBtn(s, 56, IC_CHEVRON_LEFT, kWood, kCream, std::move(back)), LV_ALIGN_BOTTOM_MID, 0, -10);
  load(s);
}

// ---------- LVGL glue and power ----------
board::Touch touch;
bool screenOn = true, swallow = false, dim = false;  // dim: a voice note is being recorded and nobody touches the screen
uint32_t lastPower = 0;

uint32_t refrAt = 0, refrMs = 0, sendUs = 0, sentUs = 0;  // how long the last refresh took, and how much of it was sending
void flushCb(lv_display_t* d, const lv_area_t* a, uint8_t* px) {
  const uint32_t t = micros();
  if (screenOn) board::flush(a->x1, a->y1, lv_area_get_width(a), lv_area_get_height(a), (uint16_t*)px);
  sendUs += micros() - t;
  lv_display_flush_ready(d);
}
// Edge swipes: up from the bottom opens the menu, down from the top turns the display off when
// let go, or switches power saving when held still in the middle. The pointer is
// held at its first position until the direction is clear, so the map does not pan and taps still work.
enum class Edge { None, Bottom, Top };
enum class Swipe { None, Menu, Off, Saver } swipe = Swipe::None;
uint32_t bootUntil = 0;  // USB console test
bool waitLift = false;  // after switching off, ignore the finger that did it
struct { int16_t x0, y0, x1, y1; uint32_t at; int hold; bool on; } demo;  // USB console test

bool pollTouch() {
  if (demo.on) {
    uint32_t t = millis() - demo.at;
    touch.count = t < 250u + demo.hold;
    touch.x[0] = demo.x0 + (demo.x1 - demo.x0) * (int)std::min<uint32_t>(t, 200) / 200;
    touch.y[0] = demo.y0 + (demo.y1 - demo.y0) * (int)std::min<uint32_t>(t, 200) / 200;
    if (t > 400u + demo.hold) demo.on = false;
    return true;
  }
  return board::readTouch(touch);
}
bool pullHint = false;  // a finger rests in the middle after pulling down from the top
void readCb(lv_indev_t* dev, lv_indev_data_t* d) {
  static int16_t x = 233, y = 233, x0, y0;
  static bool was = false;
  static Edge edge = Edge::None;
  static uint32_t bad = 0;
  static bool pulled = false;
  static int16_t px = 0, py = 0;
  static uint32_t still = 0;
  bool down = was;
  if (pollTouch()) { bad = 0; down = touch.count > 0; }
  else if (++bad >= 3) down = false;
  if (touch.count) { x = touch.x[0]; y = touch.y[0]; }
  static int ups = 0;  // while a pull is held, one missed reading is not a lift
  if (down) ups = 0;
  else if (pulled && ++ups < 3) down = true;
  constexpr int kZone = 80, kTravel = 90;
  if (down && dim) { swallow = true; lv_display_trigger_activity(nullptr); }  // this touch only lights the screen up
  if (down && !was) { x0 = x; y0 = y; edge = swallow ? Edge::None : y >= board::kH - kZone ? Edge::Bottom : y < kZone ? Edge::Top : Edge::None; }
  was = down;
  if (edge != Edge::None) {
    int along = edge == Edge::Bottom ? y0 - y : y - y0, across = abs(x - x0);
    if (touch.count > 1 || (across > 30 && across > along) || along < -20) edge = Edge::None;
    else if (along >= (down ? kTravel : kTravel / 2)) {
      if (edge == Edge::Bottom) swipe = Swipe::Menu;
      else if (!down) swipe = Swipe::Off;
      else { pulled = true; px = x; py = y; still = millis(); }
      edge = Edge::None;
      swallow = true;
      lv_indev_wait_release(dev);  // no click on whatever was under the finger
    }
  }
  pullHint = false;
  if (pulled) {
    if (touch.count > 1) pulled = false;
    else if (!down) {
      pulled = false;
      if (y - y0 > 45) swipe = Swipe::Off;  // pushing back up cancels
    } else {
      if (abs(x - px) > 22 || abs(y - py) > 22) { px = x; py = y; still = millis(); }
      if (abs(x - board::kW / 2) < 115 && y > 130 && y < 336) {
        uint32_t t = millis() - still;
        pullHint = t > 150;
        if (t > 850) { swipe = Swipe::Saver; pulled = pullHint = false; }
      }
    }
  }
  bool hold = edge != Edge::None;
  d->point.x = hold ? x0 : x; d->point.y = hold ? y0 : y;
  d->state = down && !swallow && screenOn ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  if (!down) { swallow = false; edge = Edge::None; }
}
void sleepNow() {
  double la, lo;
  mapview::center(la, lo);
  settings.lat = la; settings.lon = lo; settings.zoom = (uint8_t)mapview::zoom();
  settings.save();
  screenOn = dim = false;
  waitLift = true;
  board::setPanelOn(false);
  notter::talk::close();  // opened again by its page after waking up
  compass::setActive(false);
  if (net::state() == net::State::Off && !notter::mic::saving()) setCpuFrequencyMhz(80);
}
}  // namespace

void wake() {
  if (!screenOn) {
    setCpuFrequencyMhz(settings.saver ? 160 : 240);
    board::setPanelOn(true);
    board::setBrightness(bright());
    screenOn = true;
    compass::setActive(true);
    swallow = true;
    lv_obj_invalidate(lv_screen_active());
  }
  lv_display_trigger_activity(nullptr);
}

void setSaver(bool on) {
  if (on == settings.saver) return;
  if (on && (download::busy() || ota::percent() >= 0 || console::receiving() >= 0)) { say("Wait for the transfer"); return; }
  settings.saver = on;
  if (on) {
    settings.saverWifi = settings.wifiOn;
    if (settings.wifiOn) net::setEnabled(false);
  } else if (settings.saverWifi) {
    settings.saverWifi = false;
    if (!settings.wifiOn) net::setEnabled(true);
  }
  settings.save();
  if (screenOn) { setCpuFrequencyMhz(on ? 160 : 240); board::setBrightness(bright()); }
  mapview::reloadStyle();
  lv_obj_invalidate(lv_screen_active());
  say(on ? "Power saving on" : "Power saving off");
}

bool begin() {
  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return millis(); });
  lv_display_t* d = lv_display_create(board::kW, board::kH);
  constexpr size_t kBuf = board::kW * 32 * 2;
  void* b = heap_caps_aligned_alloc(32, kBuf, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!b) return false;
  lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(d, b, nullptr, kBuf, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(d, flushCb);
  lv_display_add_event_cb(d, [](lv_event_t*) { refrAt = millis(); sendUs = 0; }, LV_EVENT_REFR_START, nullptr);
  lv_display_add_event_cb(d, [](lv_event_t*) { if (sendUs) { refrMs = millis() - refrAt; sentUs = sendUs; } }, LV_EVENT_REFR_READY, nullptr);
  lv_display_add_event_cb(d, [](lv_event_t* e) {
    auto* a = (lv_area_t*)lv_event_get_param(e);  // the panel only accepts even-aligned windows
    a->x1 &= ~1; a->y1 &= ~1; a->x2 |= 1; a->y2 |= 1;
  }, LV_EVENT_INVALIDATE_AREA, nullptr);
  lv_indev_t* i = lv_indev_create();
  lv_indev_set_type(i, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(i, readCb);
  lv_indev_set_user_data(i, &touch);
  loadTheme();
  power = board::readPower();
  theme::setPower(power.percent, power.charging, power.usb);
  if (!mapview::begin()) return false;
  pick.where = storage::sdReady() ? storage::Where::Sd : storage::Where::Internal;
  buildMap();
  showMap();
  lv_refr_now(d);
  board::setBrightness(bright());
  if (settings.saver) setCpuFrequencyMhz(160);
  return true;
}

void loop() {
  static uint32_t lastTick = 0, lastKeys = 0;
  static bool pw = false, bt = false, held = false;
  static uint32_t since = 0;
  uint32_t now = millis();
  if (now - lastKeys > 60) {
    lastKeys = now;
    bool p = board::powerKey(), b = board::bootKey() || (int32_t)(bootUntil - now) > 0;
    if (p && !pw) { if (screenOn) sleepNow(); else wake(); }
    // BOOT: pressed shortly it opens the map, or only wakes the screen. Held it starts or stops a voice note, but never ends an SOS or an update.
    if (b && !bt) { since = now; held = !screenOn; if (held) { wake(); since = now; } }
    if (b && bt && since && now - since > 550) {
      since = 0; held = true;
      if (!sosTimer && ota::percent() < 0) {
        const bool rec = notter::mic::recording();
        showNotter(notter::face::Recorder);
        if (rec) notter::recorder::stop(); else { notter::talk::close(); notter::recorder::start(); }
        lv_display_trigger_activity(nullptr);
      }
    }
    if (!b && bt && !held) { if (notterOpen && notter::face::page() == notter::face::Assistant) notter::talk::press(); else showMap(); }  // on the assistant's page: talk
    pw = p; bt = b;
    if (!screenOn && settings.tapWake && pollTouch()) { if (!touch.count) waitLift = false; else if (!waitLift) wake(); }
  }
  if (now - lastPower > 2000) {
    lastPower = now; power = board::readPower(); theme::setPower(power.percent, power.charging, power.usb);
    if (notter::mic::recording() && !power.usb && power.percent >= 0 && power.percent <= 2) notter::recorder::stop();  // while there is power to finish the file
    static bool told = false;  // one sound, the theme's own, each time the charger is connected and the battery starts to fill
    if (!power.usb) told = false;
    else if (power.charging && !told) told = audio::peep(settings.theme, settings.peepVolume);
  }
  int lay = layersWanted.exchange(-1);
  if (lay >= 0) {
    settings.hide = (uint16_t)lay;
    settings.contours = lay >> 16 & 1;
    settings.relief = lay >> 17 & 1;
    settings.save();
    mapview::reloadStyle();
  }
  int want = themeWanted.exchange(-1);
  if (want >= 0 && want < theme::Count && want != settings.theme) {
    settings.theme = (uint8_t)want;
    settings.save();
    loadTheme();
    mapview::reloadStyle();
    lv_obj_t* old = mapScr;
    lv_obj_t* active = lv_screen_active();
    buildMap();
    showMap();  // also drops the page that was open
    if (old != active) lv_obj_delete(old);
  }
  if (uint8_t c[compass::kCal]; compass::captured(c)) { memcpy(settings.compassCal, c, sizeof c); settings.compassSaved = true; settings.save(); }
  static bool wasSaving = false;
  const bool saving = notter::mic::saving();
  if (wasSaving && !saving && !screenOn && net::state() == net::State::Off) setCpuFrequencyMhz(80);  // sleepNow() left it fast for the recording
  wasSaving = saving;
  if (!screenOn) { delay(30); return; }
  static uint32_t lastTurn = 0;
  if (now - lastTurn > 100) {
    lastTurn = now;
    auto s = compass::state();
    float d = s.valid ? trueHeading(s) : 0;
    // The rim and the map always turn together. A short gap in the readings, as after waking, does not swing them back to north.
    static int gap = 0;
    static bool turns = settings.turnMap, known = false;
    const bool ok = s.valid && s.mag >= 1;
    gap = ok ? 0 : gap + 1;
    if (ok || !s.present || gap > 30) {
      if (theme::setHeading(s.mag >= 2, ok, d) || turns != settings.turnMap || known != ok) mapview::setTurn(ok && settings.turnMap ? d : 0);
      turns = settings.turnMap; known = ok;
    }
    Fix f = gps::last();
    const bool aim = (f.lat != 0 || f.lon != 0) && guide::info().active;
    theme::setTarget(aim, aim ? geo::bearing(f.lat, f.lon, guide::goalAt().lat, guide::goalAt().lon) : 0);
  }
  static lv_obj_t *busy = nullptr, *busyText = nullptr;
  int rx = ota::percent() >= 0 ? ota::percent() : console::receiving();
  if (rx >= 0) {
    if (!busy) {
      busy = box(lv_layer_top());
      lv_obj_set_size(busy, 270, 84);
      lv_obj_center(busy);
      lv_obj_set_style_radius(busy, 18, 0);
      lv_obj_set_style_bg_color(busy, C(kWood), 0);
      lv_obj_set_style_bg_opa(busy, 255, 0);
      lv_obj_set_style_border_color(busy, C(kEdge), 0);
      lv_obj_set_style_border_width(busy, 2, 0);
      busyText = text(busy, &font_m, kCream, "");
      lv_obj_center(busyText);
    }
    static int shown = -1;
    if (rx != shown) { shown = rx; lv_label_set_text(busyText, (ota::percent() >= 0 ? fmt("Updating %d%%", rx) : fmt("Receiving %d%%", rx)).c_str()); }
    lv_display_trigger_activity(nullptr);
  } else if (busy) { lv_obj_delete(busy); busy = busyText = nullptr; }
  static lv_obj_t *pop = nullptr, *popText = nullptr;
  std::string msg = (int32_t)(tipUntil - millis()) > 0 ? tip : pullHint ? (settings.saver ? "Hold to end saving" : "Hold for power saving") : "";
  if (msg.empty()) { if (pop) { lv_obj_delete(pop); pop = popText = nullptr; } }
  else {
    if (!pop) {
      pop = box(lv_layer_top());
      lv_obj_set_size(pop, 330, 72);
      lv_obj_align(pop, LV_ALIGN_CENTER, 0, -90);  // above the finger
      lv_obj_set_style_radius(pop, 36, 0);
      lv_obj_set_style_bg_color(pop, C(kWood), 0);
      lv_obj_set_style_bg_opa(pop, 255, 0);
      lv_obj_set_style_border_color(pop, C(kEdge), 0);
      lv_obj_set_style_border_width(pop, 2, 0);
      popText = text(pop, &font_m, kCream, "");
      lv_obj_center(popText);
    }
    if (msg != lv_label_get_text(popText)) lv_label_set_text(popText, msg.c_str());
  }
  if (now - lastTick > 300) { lastTick = now; if (pageTick) { Fn f = pageTick; f(); } }
  guide::loop();
  mapview::tick();
  uint32_t wait = lv_timer_handler();
  if (swipe != Swipe::None) {
    Swipe s = swipe;
    swipe = Swipe::None;
    if (s == Swipe::Off) { sleepNow(); return; }
    if (s == Swipe::Saver) setSaver(!settings.saver);
    else { settings.save(); showMenu(); }
  }
  const uint32_t limit = settings.saver ? (settings.sleepSec ? std::min<uint32_t>(settings.sleepSec, 15) : 15) : settings.sleepSec;
  const uint32_t idle = lv_display_get_inactive_time(nullptr);
  const bool noting = notter::mic::recording();  // the screen stays on, dimmed, so that a recording is not forgotten
  if (dim != (noting && idle > 10000)) { dim = !dim; board::setBrightness(dim ? 12 : bright()); }
  if (limit && idle > limit * 1000u && !noting && !download::busy()) sleepNow();
  if (rx < 0)   delay(std::min<uint32_t>(std::max<uint32_t>(wait, 1), 8));
}

void setTheme(int id) { themeWanted = id; }
void setRim(bool on, int width) { if (width) settings.rimWidth = (uint8_t)std::min(std::max(width, theme::kRimMin), theme::kRimMax); if (settings.rim != on || width) { settings.rim = on; settings.save(); rebuildMap(); } }
void setLayers(int hide, bool contours, bool relief) { layersWanted = (hide & 0xFFFF) | contours << 16 | relief << 17; }
void testSwipe(int x0, int y0, int x1, int y1, int holdMs) { demo = {(int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1, millis(), holdMs, true}; }
void testBoot(int ms) { bootUntil = millis() + ms; }
bool awake() { return screenOn; }
void savePlace() { keepHere(); }
void refresh(uint32_t& ms, uint32_t& sendMs) { ms = refrMs; sendMs = sentUs / 1000; }

void go(const std::string& p) {
  wake();
  if (p == "map") showMap(); else if (p == "menu") showMenu(); else if (p == "find") showFind(); else if (p == "guide") showGuide(); else if (p == "plan") showPlan(); else if (p == "audio") showAudio(); else if (p == "saved") { savedBack = showMap; showSaved(); } else if (p.compare(0, 5, "place") == 0) showPlace(atoi(p.c_str() + 5)); else if (p == "end") showEnd(false); else if (p == "follow") { auto r = storage::list("routes", ".gpx"); if (!r.empty() && guide::follow(r[0].path)) showMap(); } else if (p.compare(0, 4, "near") == 0) { auto k = (nearby::Kind)(atoi(p.c_str() + 4) % nearby::Count); guide::search(k); showNear(k); } else if (p == "hike") showHike(); else if (p == "trails") showTrails(); else if (p == "notter") showNotter(notter::face::Recorder); else if (p == "tasks") showNotter(notter::face::Tasks); else if (p == "assistant") showNotter(notter::face::Assistant); else if (p == "notes") showNotter(notter::face::Recordings); else if (p == "older") showOlder(); else if (p == "sos") showSos(); else if (p == "signal") showSosSignal(false);
  else if (p == "get") showGetMaps(); else if (p == "storage") showStorage(); else if (p == "wifi") showWifi(); else if (p == "link") showLink();
  else if (p == "compass") showCompass(); else if (p == "compasscal") showCompassCal(); else if (p == "compassoffset") showCompassOffset();
  else if (p == "settings") showSettings(); else if (p == "search") showSearch(); else if (p == "build") showBuild();
  else if (p == "parks") { startSearch(true, ""); showPlaces(true); }
}
}  // namespace ui
