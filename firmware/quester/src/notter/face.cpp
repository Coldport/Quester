#include "face.h"
#include "../assets/assets.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cmath>
#include "orb.h"
#include "voices.h"
namespace notter::face {
static void confirm(const std::vector<std::string>& names);  // asks before deleting recordings
static void fill();                                          // draws the recordings again
static void choose(const std::string& id);     // opens the states of a task
namespace {
constexpr uint32_t kInk = 0xF4EFE6, kSoft = 0xA39C90, kRed = 0xE5484D, kPanel = 0x26231F, kGreen = 0x6FBF73, kBlue = 0x6CA8E8, kAmber = 0xE9A23B;
lv_obj_t *ring, *top, *big, *btn, *icon, *line, *tiles, *items, *sheet, *dot[4], *kept, *scr;
lv_obj_t* tile_[4];  // by Page
lv_obj_t *orb_ = nullptr, *tline, *twords, *tvoice;  // the assistant
Style style;
Talk now_;
lv_image_dsc_t image_;
constexpr int kDots = 72;
lv_obj_t* rim[kDots];                                // short strokes round the edge of the glass
uint8_t rimLit[kDots];
uint32_t drawn = 0;
std::vector<Note> have;
std::string sounding;
Events ev;
constexpr int W = 466, H = 466;
std::vector<Task> shown;
std::string picked;
std::vector<std::string> doomed, marked;  // about to be deleted, selected
bool selecting = false;
int loudness = 0, before = 0;
lv_obj_t *kill, *killText;  // "Delete 3", over the list
lv_color_t C(uint32_t c) { return lv_color_hex(c); }
void put(lv_obj_t* l, const char* s) { if (strcmp(lv_label_get_text(l), s)) lv_label_set_text(l, s); }
lv_obj_t* text(lv_obj_t* p, const lv_font_t* f, uint32_t c, int width) {
  auto* l = lv_label_create(p);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, C(c), 0);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_width(l, width);
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_height(l, lv_font_get_line_height(f));
  lv_label_set_text(l, "");
  return l;
}
struct Look { char state; const char* name; uint32_t color; };
constexpr Look kLooks[] = {{'t', "To do", kInk}, {'p', "In progress", kBlue}, {'b', "Blocked", kAmber}, {'d', "Done", kGreen}};
const Look& look(char c) { for (auto& l : kLooks) if (l.state == c) return l; return kLooks[0]; }
lv_obj_t* box(lv_obj_t* p) { auto* o = lv_obj_create(p); lv_obj_remove_style_all(o); lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE); return o; }
void dots() { constexpr Page order[] = {Tasks, Assistant, Recorder, Recordings}; for (int i = 0; i < 4; i++) lv_obj_set_style_bg_color(dot[i], C(order[i] == page() ? kInk : 0x4A453E), 0); }
void close() { if (sheet) lv_obj_delete_async(sheet); sheet = nullptr; picked.clear(); doomed.clear(); }
void openSheet() {
  sheet = box(scr);
  lv_obj_set_size(sheet, W, H);
  lv_obj_set_style_bg_color(sheet, C(0), 0);
  lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
  lv_obj_add_flag(sheet, LV_OBJ_FLAG_CLICKABLE);  // a tap beside the buttons closes it
  lv_obj_add_event_cb(sheet, [](lv_event_t*) { close(); }, LV_EVENT_CLICKED, nullptr);
  lv_obj_set_flex_flow(sheet, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(sheet, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(sheet, H / 50, 0);
}
lv_obj_t* sheetButton(const char* s, uint32_t back, uint32_t ink) {
  auto* b = lv_button_create(sheet);
  lv_obj_set_size(b, W * 64 / 100, H * 13 / 100);
  lv_obj_set_style_radius(b, 16, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_bg_color(b, C(back), 0);
  auto* n = lv_label_create(b);
  lv_obj_set_style_text_font(n, &font_m, 0);
  lv_obj_set_style_text_color(n, C(ink), 0);
  lv_label_set_text(n, s);
  lv_obj_center(n);
  return b;
}
void trash(lv_obj_t* row, size_t i) {  // a bin drawn from boxes: the fonts have no icons
  auto* b = box(row);
  lv_obj_add_flag(b, LV_OBJ_FLAG_FLOATING);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(b, 90, 84);  // the whole end of the row, larger than the picture
  lv_obj_align(b, LV_ALIGN_RIGHT_MID, 16, 0);
  auto part = [&](int w, int h, int y, int radius, bool filled) {
    auto* o = box(b);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);  // the tap is for the button behind it
    lv_obj_set_size(o, w, h); lv_obj_align(o, LV_ALIGN_TOP_MID, 13, y + 6); lv_obj_set_style_radius(o, radius, 0);
    if (filled) { lv_obj_set_style_bg_color(o, C(kSoft), 0); lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0); }
    else { lv_obj_set_style_border_color(o, C(kSoft), 0); lv_obj_set_style_border_width(o, 3, 0); }
  };
  part(10, 3, 22, 1, true); part(26, 3, 27, 1, true); part(20, 20, 32, 4, false);
  lv_obj_add_event_cb(b, [](lv_event_t* e) { const size_t i = (size_t)(uintptr_t)lv_event_get_user_data(e); if (i < have.size()) confirm({have[i].name}); }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
}
}  // namespace

static void confirm(const std::vector<std::string>& names) {
  close();
  const Note* n = nullptr;
  int found = 0, fresh = 0;
  for (auto& k : have) if (std::find(names.begin(), names.end(), k.name) != names.end()) { n = &k; found++; fresh += !k.synced; }
  if (!n) return;
  const int wide = W * 70 / 100;
  openSheet();
  doomed = names;
  auto line = [&](const lv_font_t* f, uint32_t c, const char* s) { auto* l = text(sheet, f, c, wide); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP); lv_obj_set_height(l, LV_SIZE_CONTENT); lv_label_set_text(l, s); return l; };
  char b[80];
  if (found > 1) snprintf(b, sizeof b, "Delete %d recordings?", found); else snprintf(b, sizeof b, "Delete recording?");
  line(&font_m, kInk, b);
  line(&font_s, kSoft, found > 1 ? "" : n->title.c_str());
  if (found > 1 && fresh) snprintf(b, sizeof b, "%d not on the laptop yet. Gone for good.", fresh);
  else snprintf(b, sizeof b, "%s", fresh ? "Not on the laptop yet. It will be gone for good." : "The laptop keeps its copy.");
  line(&font_s, fresh ? kAmber : kSoft, b);
  lv_obj_add_event_cb(sheetButton("Delete", kRed, kInk), [](lv_event_t*) {
    std::vector<std::string> left; std::string why;
    for (auto& n : doomed) if (const std::string e = ev.remove(n); !e.empty()) { left.push_back(n); why = e; }
    marked = left;
    if (left.empty()) { selecting = false; close(); return fill(); }
    doomed = left;  // what is left can be tried again
    auto* l = lv_obj_get_child(sheet, 2);
    lv_label_set_text(l, why.c_str());
    lv_obj_set_style_text_color(l, C(kAmber), 0);
  }, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(sheetButton("Keep", kPanel, kInk), [](lv_event_t*) { close(); }, LV_EVENT_CLICKED, nullptr);
}

static void choose(const std::string& id) {
  close();
  const Task* t = nullptr;
  for (auto& k : shown) if (k.id == id) t = &k;
  if (!t) return;
  openSheet();
  picked = id;
  auto* l = text(sheet, &font_s, kSoft, W * 56 / 100);
  lv_obj_set_height(l, lv_font_get_line_height(&font_s) * 2);
  lv_label_set_text(l, t->text.c_str());
  for (auto& k : kLooks) {
    const bool on = k.state == t->state;
    auto* b = sheetButton(k.name, on ? k.color : kPanel, on ? 0x14120F : k.color);
    lv_obj_add_event_cb(b, [](lv_event_t* e) { const std::string id = picked; const char c = (char)(intptr_t)lv_event_get_user_data(e); close(); if (ev.state) ev.state(id, c); }, LV_EVENT_CLICKED, (void*)(intptr_t)k.state);
  }
}
void tasks(const std::vector<Task>& v, int more) {
  const int at = lv_obj_get_scroll_y(items), wide = W * 74 / 100;
  shown = v;
  lv_obj_clean(items);
  auto head = [&](const char* s, uint32_t c) { auto* l = text(items, &font_s, c, wide); lv_label_set_text(l, s); };
  if (v.empty()) { auto* l = text(items, &font_m, kSoft, wide); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP); lv_obj_set_height(l, LV_SIZE_CONTENT); lv_label_set_text(l, "No open tasks"); }
  for (int kind = 0; kind < 2; kind++) {
    bool any = false;
    for (size_t i = 0; i < v.size(); i++) {
      if (v[i].ongoing != (kind == 1)) continue;
      if (!any) { head(kind ? "Ongoing" : "Today", kSoft); any = true; }
      const Look& k = look(v[i].state);
      auto* r = box(items);
      lv_obj_set_width(r, wide);
      lv_obj_set_height(r, LV_SIZE_CONTENT);
      lv_obj_set_style_bg_color(r, C(kPanel), 0);
      lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
      lv_obj_set_style_radius(r, 14, 0);
      lv_obj_set_style_pad_hor(r, 16, 0);
      lv_obj_set_style_pad_ver(r, 12, 0);
      lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
      lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_add_event_cb(r, [](lv_event_t* e) { const size_t i = (size_t)(uintptr_t)lv_event_get_user_data(e); if (i < shown.size()) choose(shown[i].id); }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
      auto* l = text(r, &font_m, v[i].state == 'd' ? kSoft : kInk, wide - 32);
      lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
      lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
      lv_obj_set_height(l, LV_SIZE_CONTENT);
      lv_label_set_text(l, v[i].text.c_str());
      auto* n = text(r, &font_s, k.color, wide - 32);
      lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_LEFT, 0);
      lv_label_set_text(n, k.name);
    }
  }
  if (more > 0) { char b[48]; snprintf(b, sizeof b, "%d more in the Mac app", more); head(b, kSoft); }
  lv_obj_update_layout(items);
  lv_obj_scroll_to_y(items, at, LV_ANIM_OFF);
  if (!picked.empty()) { const std::string id = picked; choose(id); }  // drawn again, or closed when the task is gone
}
void page(Page p, bool slide) { if (p != Tasks) close(); lv_tileview_set_tile(tiles, tile_[p], slide ? LV_ANIM_ON : LV_ANIM_OFF); dots(); }
Page page() { auto* t = lv_tileview_get_tile_active(tiles); return t == tile_[Tasks] ? Tasks : t == tile_[Recordings] ? Recordings : t == tile_[Assistant] ? Assistant : Recorder; }
void gone() { sheet = nullptr; picked.clear(); doomed.clear(); marked.clear(); selecting = false;
  if (orb_) { lv_image_set_src(orb_, nullptr); orb_ = nullptr; orb::end(); }
}
static void rowText(lv_obj_t* r, size_t i, const char* playingText) {  // children: title, detail
  auto* d = lv_obj_get_child(r, 1);
  put(d, playingText ? playingText : have[i].detail.c_str());
  lv_obj_set_style_text_color(d, C(playingText ? kGreen : kSoft), 0);
}
void playing(const std::string& name, const char* t) {
  if (name.empty() && sounding.empty()) return;
  sounding = name;
  for (size_t i = 0; i < have.size() && i + 1 < lv_obj_get_child_count(kept); i++) rowText(lv_obj_get_child(kept, (int)i + 1), i, have[i].name == name ? t : nullptr);
}
static lv_obj_t* small(lv_obj_t* p, const char* s, int w, uint32_t back, void (*f)()) {
  auto* b = lv_button_create(p);
  lv_obj_set_size(b, w, 52);
  lv_obj_set_style_radius(b, 14, 0); lv_obj_set_style_shadow_width(b, 0, 0); lv_obj_set_style_bg_color(b, C(back), 0);
  auto* l = text(b, &font_s, kInk, w - 8); lv_label_set_text(l, s); lv_obj_center(l);
  lv_obj_add_event_cb(b, [](lv_event_t* e) { ((void (*)())lv_event_get_user_data(e))(); }, LV_EVENT_CLICKED, (void*)f);
  return b;
}
static bool isMarked(const std::string& n) { return std::find(marked.begin(), marked.end(), n) != marked.end(); }
static void mark(size_t i) {  // only this row and the button are drawn again
  auto* r = lv_obj_get_child(kept, (int)i + 1);
  const bool on = isMarked(have[i].name);
  auto* c = lv_obj_get_child(r, 2);
  lv_obj_set_style_bg_opa(c, on ? LV_OPA_COVER : 0, 0);
  lv_obj_set_style_border_color(c, C(on ? kRed : kSoft), 0);
  lv_obj_set_style_bg_color(r, C(on ? 0x43292A : kPanel), 0);
}
static void count() {
  (selecting && !marked.empty() ? lv_obj_remove_flag : lv_obj_add_flag)(kill, LV_OBJ_FLAG_HIDDEN);
  char b[24]; snprintf(b, sizeof b, "Delete %d", (int)marked.size());
  lv_label_set_text(killText, b);
}
static void fill() {
  const int wide = W * 74 / 100, at = lv_obj_get_scroll_y(kept);
  lv_obj_clean(kept);
  auto* top = box(kept);
  lv_obj_set_size(top, W * 70 / 100, 56);
  if (selecting) {
    lv_obj_align(small(top, "All", 90, kPanel, [] {
      const bool all = marked.size() == have.size();
      marked.clear();
      if (!all) for (auto& n : have) marked.push_back(n.name);
      for (size_t i = 0; i < have.size(); i++) mark(i);
      count();
    }), LV_ALIGN_LEFT_MID, 0, 0);
    auto* l = text(top, &font_s, kSoft, 110); lv_label_set_text(l, "Select"); lv_obj_center(l);
    lv_obj_align(small(top, "Cancel", 90, kPanel, [] { selecting = false; marked.clear(); fill(); }), LV_ALIGN_RIGHT_MID, 0, 0);
  } else {
    char b[24]; snprintf(b, sizeof b, "Volume %d", loudness);
    lv_obj_align(small(top, "-", 52, kPanel, [] { if (ev.volume) ev.volume(-10); }), LV_ALIGN_LEFT_MID, 0, 0);
    auto* l = text(top, &font_s, kSoft, 104); lv_label_set_text(l, b); lv_obj_align(l, LV_ALIGN_LEFT_MID, 56, 0);
    lv_obj_align(small(top, "+", 52, kPanel, [] { if (ev.volume) ev.volume(10); }), LV_ALIGN_LEFT_MID, 164, 0);
    if (!have.empty()) lv_obj_align(small(top, "Select", 92, kPanel, [] { selecting = true; marked.clear(); fill(); }), LV_ALIGN_RIGHT_MID, 0, 0);
  }
  for (size_t i = 0; i < have.size(); i++) {
    auto* r = box(kept);
    lv_obj_set_width(r, wide); lv_obj_set_height(r, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(r, C(kPanel), 0); lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0); lv_obj_set_style_radius(r, 14, 0);
    lv_obj_set_style_pad_hor(r, 16, 0); lv_obj_set_style_pad_ver(r, 12, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, [](lv_event_t* e) {
      const size_t i = (size_t)(uintptr_t)lv_event_get_user_data(e);
      if (i >= have.size()) return;
      if (!selecting) { if (ev.play) ev.play(have[i].name); return; }
      const auto m = std::find(marked.begin(), marked.end(), have[i].name);
      if (m == marked.end()) marked.push_back(have[i].name); else marked.erase(m);
      mark(i); count();
    }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
    for (int k = 0; k < 2; k++) { auto* l = text(r, k ? &font_s : &font_m, k ? kSoft : kInk, wide - 84); lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0); lv_label_set_text(l, k ? have[i].detail.c_str() : have[i].title.c_str()); }
    if (!selecting) { trash(r, i); continue; }
    auto* c = box(r);
    lv_obj_add_flag(c, LV_OBJ_FLAG_FLOATING); lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(c, 30, 30); lv_obj_align(c, LV_ALIGN_RIGHT_MID, -4, 0);
    lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0); lv_obj_set_style_border_width(c, 3, 0); lv_obj_set_style_bg_color(c, C(kRed), 0);
    mark(i);
  }
  if (have.empty()) { auto* l = text(kept, &font_m, kSoft, wide); lv_label_set_text(l, "No recordings"); }
  if (before && !selecting) {
    char o[40]; snprintf(o, sizeof o, before == 1 ? "1 older Quester note" : "%d older Quester notes", before);
    small(kept, o, wide, kPanel, [] { if (ev.older) ev.older(); });
  }
  count();
  lv_obj_update_layout(kept);
  lv_obj_scroll_to_y(kept, at, LV_ANIM_OFF);
}
void notes(const std::vector<Note>& v, int volume, int older) {
  have = v; loudness = volume; before = older;
  std::erase_if(marked, [](const std::string& n) { return std::none_of(have.begin(), have.end(), [&](const Note& k) { return k.name == n; }); });
  if (have.empty()) selecting = false;
  fill();
}
static lv_obj_t* list(lv_obj_t* tile) {
  auto* o = lv_obj_create(tile);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, W, H);
  lv_obj_set_scroll_dir(o, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(o, 10, 0);
  lv_obj_set_style_pad_top(o, H * 17 / 100, 0);  // the first and last line must reach the wide part of a circle
  lv_obj_set_style_pad_bottom(o, H * 26 / 100, 0);
  return o;
}
static void voices() {
  close();
  openSheet();
  lv_obj_set_style_bg_color(sheet, C(style.back), 0);
  auto* l = list(sheet);
  for (int i = 0; i < kVoiceCount; i++) {
    auto* b = lv_button_create(l);
    lv_obj_set_size(b, W * 70 / 100, H * 13 / 100);
    lv_obj_set_style_radius(b, 14, 0); lv_obj_set_style_shadow_width(b, 0, 0); lv_obj_set_style_bg_color(b, C(style.panel), 0);
    if (i == now_.voice) { lv_obj_set_style_border_width(b, 2, 0); lv_obj_set_style_border_color(b, C(style.accent), 0); }
    auto* n = text(b, style.m, style.text, LV_SIZE_CONTENT); lv_label_set_text(n, kVoices[i].name); lv_obj_align(n, LV_ALIGN_LEFT_MID, 0, 0);
    auto* k = text(b, style.s, style.muted, LV_SIZE_CONTENT); lv_label_set_text(k, kVoices[i].kind); lv_obj_align(k, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(b, [](lv_event_t* e) { const int i = (int)(intptr_t)lv_event_get_user_data(e); close(); if (ev.voice) ev.voice(i); }, LV_EVENT_CLICKED, (void*)(intptr_t)i);
  }
}
static void buildTalk(lv_obj_t* tile) {
  constexpr int kSide = W * 44 / 100 & ~1, kTop = H * 9 / 100, kTall = W * 11 / 100;
  lv_obj_set_style_bg_color(tile, C(style.back), 0); lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
  const bool square = style.theme == 2 || style.theme == 5 || style.theme == 6;  // street racer, blueprint and terminal
  for (int i = 0; i < kDots; i++) {
    const float x = i * 6.2831853f / kDots;
    rim[i] = box(tile); rimLit[i] = 0;
    lv_obj_remove_flag(rim[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(rim[i], 6, 6); lv_obj_set_style_radius(rim[i], square ? 0 : LV_RADIUS_CIRCLE, 0);
    lv_obj_align(rim[i], LV_ALIGN_CENTER, (int)lroundf(cosf(x) * (W / 2 - 8)), (int)lroundf(sinf(x) * (W / 2 - 8)));
  }
  orb_ = lv_image_create(tile);  // first, so that text lies over its empty corners
  if (orb::begin(kSide, style.theme, style.back)) {
    image_ = {};
    image_.header.magic = LV_IMAGE_HEADER_MAGIC; image_.header.cf = LV_COLOR_FORMAT_RGB565;
    image_.header.w = kSide; image_.header.h = kSide; image_.header.stride = kSide * 2;
    image_.data_size = kSide * kSide * 2; image_.data = (const uint8_t*)orb::pixels();
    lv_image_set_src(orb_, &image_);
  }
  lv_obj_set_size(orb_, kSide, kSide);
  lv_obj_align(orb_, LV_ALIGN_BOTTOM_MID, 0, -H * 29 / 200);
  lv_obj_add_flag(orb_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(orb_, [](lv_event_t*) { if (ev.talk) ev.talk(); }, LV_EVENT_CLICKED, nullptr);
  auto* v = lv_button_create(tile);
  lv_obj_set_size(v, W * 38 / 100, kTall);
  lv_obj_align(v, LV_ALIGN_TOP_MID, 0, kTop);
  lv_obj_set_style_radius(v, 14, 0); lv_obj_set_style_shadow_width(v, 0, 0); lv_obj_set_style_bg_color(v, C(style.panel), 0);
  tvoice = text(v, style.s, style.text, W * 34 / 100); lv_obj_center(tvoice);
  lv_obj_add_event_cb(v, [](lv_event_t*) { voices(); }, LV_EVENT_CLICKED, nullptr);
  for (int side = -1; side <= 1; side += 2) {  // quieter and louder, beside the voice
    auto* q = lv_button_create(tile);
    lv_obj_set_size(q, kTall, kTall);
    lv_obj_align(q, LV_ALIGN_TOP_MID, side * (W * 21 / 100 + kTall / 2), kTop);
    lv_obj_set_ext_click_area(q, W * 2 / 100);
    lv_obj_set_style_radius(q, LV_RADIUS_CIRCLE, 0); lv_obj_set_style_bg_color(q, C(style.panel), 0); lv_obj_set_style_shadow_width(q, 0, 0);
    for (int k = 0; k < (side > 0 ? 2 : 1); k++) {
      auto* s = box(q);
      lv_obj_remove_flag(s, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_set_size(s, k ? 4 : kTall * 38 / 100, k ? kTall * 38 / 100 : 4); lv_obj_set_style_radius(s, 2, 0);
      lv_obj_set_style_bg_color(s, C(style.text), 0); lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0); lv_obj_center(s);
    }
    lv_obj_add_event_cb(q, [](lv_event_t* e) { if (ev.volume) ev.volume((int)(intptr_t)lv_event_get_user_data(e)); }, LV_EVENT_CLICKED, (void*)(intptr_t)(side * 10));
  }
  twords = text(tile, style.s, style.muted, W * 78 / 100);
  lv_obj_set_height(twords, lv_font_get_line_height(style.s) * 4);
  lv_obj_align(twords, LV_ALIGN_TOP_MID, 0, kTop + kTall + H * 2 / 100);
  tline = text(tile, style.m, style.muted, W * 56 / 100);
  lv_obj_align(tline, LV_ALIGN_BOTTOM_MID, 0, -H * 17 / 200);
}
void talk(const Talk& t) {
  now_ = t;
  put(tvoice, kVoices[t.voice >= 0 && t.voice < kVoiceCount ? t.voice : 0].name); put(tline, t.status.c_str()); put(twords, t.words.c_str());
  lv_obj_set_style_text_color(tline, C(t.problem ? style.alert : t.listening ? style.accent : style.muted), 0);
}
static uint32_t pictures = 0, took = 0;
void pace(uint32_t& n, uint32_t& ms) { n = pictures; ms = took; }
void animate(uint32_t ms) {
  if (!orb_ || !orb::pixels() || sheet) return;
  const auto mood = now_.listening ? orb::Listen : now_.busy ? orb::Think : now_.speaking ? orb::Speak : now_.problem ? orb::Trouble : orb::Rest;
  const uint32_t before = lv_tick_get();
  orb::step((ms - drawn) / 1000.f, mood, now_.level / 100.f);
  drawn = ms; pictures++; took = lv_tick_elaps(before);
  lv_obj_invalidate(orb_);
  static uint32_t tone = 0;
  static int first = 0;
  const uint32_t c = orb::color(), rough = c & 0xF0F0F0;
  const float tail = 9 + 9 * (now_.busy ? 1.f : now_.level / 100.f), t = orb::turn();
  int changed = 0;
  first = (first + 1) % kDots;
  for (int j = 0; j < kDots && changed < 14; j++) {  // only what changes is drawn again, and not too much at once
    const int i = (first * 5 + j) % kDots;
    float v = 0;
    for (int k = 0; k < 2; k++) { const float head = (k ? -t * 21 + 90 : t * 30 + 270) / 360 * kDots; float d = fmodf(k ? i - head : head - i, kDots); if (d < 0) d += kDots; v = std::max(v, 1 - d / tail); }
    const int l = v > 0 ? 1 + (int)(v * 3.99f) : 0;
    if (l == rimLit[i] && (rough == tone || !l)) continue;
    rimLit[i] = l; changed++;
    lv_obj_set_style_bg_color(rim[i], C(c), 0);
    lv_obj_set_style_bg_opa(rim[i], l ? 25 + l * 46 : 0, 0);
  }
  if (changed < 14) tone = rough;
}
lv_obj_t* build(const Events& e, const Style& st) {
  style = st; now_ = {}; if (!style.s) style.s = &font_s; if (!style.m) style.m = &font_m;
  ev = e; have.clear(); shown.clear(); sounding.clear(); gone();
  scr = lv_obj_create(nullptr);
  lv_obj_set_style_bg_color(scr, C(0), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  tiles = lv_tileview_create(scr);
  lv_obj_set_size(tiles, W, H);
  lv_obj_set_style_bg_opa(tiles, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollbar_mode(tiles, LV_SCROLLBAR_MODE_OFF);
  tile_[Tasks] = lv_tileview_add_tile(tiles, 0, 0, LV_DIR_RIGHT);
  tile_[Recorder] = lv_tileview_add_tile(tiles, 2, 0, LV_DIR_HOR);
  tile_[Assistant] = lv_tileview_add_tile(tiles, 1, 0, LV_DIR_HOR);
  tile_[Recordings] = lv_tileview_add_tile(tiles, 3, 0, LV_DIR_LEFT);
  for (auto* t : tile_) lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);
  items = list(tile_[Tasks]);
  kept = list(tile_[Recordings]);
  buildTalk(tile_[Assistant]);
  kill = lv_button_create(tile_[Recordings]);
  lv_obj_set_size(kill, W * 46 / 100, 60);
  lv_obj_align(kill, LV_ALIGN_BOTTOM_MID, 0, -40);
  lv_obj_set_style_radius(kill, 30, 0); lv_obj_set_style_shadow_width(kill, 0, 0); lv_obj_set_style_bg_color(kill, C(kRed), 0);
  killText = text(kill, &font_m, kInk, W * 42 / 100);
  lv_obj_center(killText);
  lv_obj_add_event_cb(kill, [](lv_event_t*) { confirm(std::vector<std::string>(marked)); }, LV_EVENT_CLICKED, nullptr);
  auto* under = box(scr);  // keeps the list from running through the dots
  lv_obj_set_size(under, 80, 28);
  lv_obj_set_style_radius(under, 10, 0);
  lv_obj_set_style_bg_color(under, C(0), 0);
  lv_obj_set_style_bg_opa(under, LV_OPA_COVER, 0);
  lv_obj_align(under, LV_ALIGN_BOTTOM_MID, 0, -6);
  for (int i = 0; i < 4; i++) {
    dot[i] = box(scr);
    lv_obj_set_size(dot[i], 8, 8);
    lv_obj_set_style_radius(dot[i], LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(dot[i], LV_OPA_COVER, 0);
    lv_obj_align(dot[i], LV_ALIGN_BOTTOM_MID, i * 18 - 27, -16);
  }
  lv_obj_add_event_cb(tiles, [](lv_event_t*) { dots(); }, LV_EVENT_VALUE_CHANGED, nullptr);
  constexpr int kButton = W * 38 / 100, kNarrow = W * 55 / 100;  // text near the top and bottom of a circle has less room
  auto* col = box(tile_[Recorder]);
  lv_obj_set_size(col, W, H);
  lv_obj_set_style_pad_ver(col, H * 11 / 100, 0);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(col, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  top = text(col, &font_s, kSoft, kNarrow);
  big = text(col, &font_xl, kInk, W * 80 / 100);
  btn = lv_button_create(col);
  lv_obj_set_size(btn, kButton, kButton);
  lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(btn, C(kRed), 0);
  lv_obj_set_style_shadow_width(btn, 0, 0);
  lv_obj_set_ext_click_area(btn, W / 20);
  lv_obj_add_event_cb(btn, [](lv_event_t*) { if (ev.record) ev.record(); }, LV_EVENT_CLICKED, nullptr);
  line = text(col, &font_m, kSoft, kNarrow);
  lv_obj_add_flag(line, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(line, W / 20);
  lv_obj_add_event_cb(line, [](lv_event_t*) { if (ev.sync) ev.sync(); }, LV_EVENT_CLICKED, nullptr);
  icon = box(btn);  // a dot to record, a square to stop
  lv_obj_remove_flag(icon, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(icon, kButton * 32 / 100, kButton * 32 / 100);
  lv_obj_set_style_bg_color(icon, C(kInk), 0);
  lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(icon, LV_RADIUS_CIRCLE, 0);
  lv_obj_center(icon);
  ring = lv_arc_create(tile_[Recorder]);  // the level follows the edge of the screen
  lv_obj_set_size(ring, W - 16, H - 16);
  lv_obj_center(ring);
  lv_arc_set_rotation(ring, 135);
  lv_arc_set_bg_angles(ring, 0, 270);
  lv_arc_set_range(ring, 0, 100);
  lv_obj_remove_style(ring, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
  for (auto part : {LV_PART_MAIN, LV_PART_INDICATOR}) lv_obj_set_style_arc_width(ring, W / 40, part);
  lv_obj_set_style_arc_color(ring, C(kPanel), LV_PART_MAIN);
  lv_obj_set_style_arc_color(ring, C(kRed), LV_PART_INDICATOR);
  tasks({}, 0);
  notes({}, 0, 0);
  lv_obj_update_layout(scr);
  page(Recorder, false);
  return scr;
}
void show(const State& s) {
  char b[64] = "";
  if (s.battery >= 0) snprintf(b, sizeof b, s.charging ? "%d%% charging" : "%d%%", s.battery);
  else if (s.usb) snprintf(b, sizeof b, "USB power");
  put(top, b);
  const unsigned t = s.seconds;
  if (s.recording && t >= 3600) snprintf(b, sizeof b, "%u:%02u:%02u", t / 3600, t / 60 % 60, t % 60);
  else if (s.recording) snprintf(b, sizeof b, "%u:%02u", t / 60, t % 60);
  else if (s.minuteOfDay >= 0) snprintf(b, sizeof b, "%d:%02d", s.minuteOfDay / 60, s.minuteOfDay % 60);
  else snprintf(b, sizeof b, "-:--");
  put(big, b);
  lv_obj_set_style_radius(icon, s.recording ? 8 : LV_RADIUS_CIRCLE, 0);
  uint32_t c = kSoft;
  if (s.recording) snprintf(b, sizeof b, "Recording");
  else if (s.sending >= 0) snprintf(b, sizeof b, "Sending %d%%", s.sending);
  else if (s.problem[0]) { snprintf(b, sizeof b, "%s", s.problem); c = kRed; }
  else if (s.wifi[0]) snprintf(b, sizeof b, "%s", s.wifi);
  else if (s.minuteOfDay < 0) snprintf(b, sizeof b, "Clock not set");
  else if (s.waiting) snprintf(b, sizeof b, s.waiting == 1 ? "1 note to sync" : "%d notes to sync", s.waiting);
  else { snprintf(b, sizeof b, "All synced"); c = kGreen; }
  put(line, b);
  lv_obj_set_style_text_color(line, C(c), 0);
  lv_arc_set_value(ring, s.recording ? s.level : s.sending >= 0 ? s.sending : 0);
}
}  // namespace notter::face
