// Notter's pages on the round display: tasks, the recorder (shown first) and recordings. Only draws; Events say what was tapped.
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
typedef struct _lv_obj_t lv_obj_t;  // so that the task list can be tested without LVGL
typedef struct _lv_font_t lv_font_t;
namespace notter::face {
enum Page { Recorder, Tasks, Recordings, Assistant };
struct State {
  int battery = -1, minuteOfDay = -1, sending = -1, waiting = 0, level = 0;  // -1: unknown, or not sending
  bool charging = false, usb = false, recording = false;
  uint32_t seconds = 0;
  const char *problem = "", *wifi = "";
};
struct Task { std::string id, text; char state = 't'; bool ongoing = false; };  // t to do, p in progress, b blocked, d done
struct Note { std::string name, title, detail; bool synced = false; };
struct Talk { int voice = 0, level = 0; bool listening = false, busy = false, speaking = false, problem = false; std::string status, words; };
struct Style { int theme = 0; uint32_t back = 0, text = 0, muted = 0, panel = 0, accent = 0, alert = 0; const lv_font_t *s = nullptr, *m = nullptr; };  // of the assistant's page: Quester's theme
struct Events {
  void (*talk)() = nullptr;                                  // the picture was tapped
  void (*voice)(int index) = nullptr;
  void (*record)() = nullptr;
  void (*state)(const std::string& id, char state) = nullptr;
  void (*play)(const std::string& name) = nullptr;           // the one that plays: stop
  std::string (*remove)(const std::string& name) = nullptr;  // "" or what went wrong
  void (*volume)(int step) = nullptr;
  void (*sync)() = nullptr;                                  // look for the laptop now
  void (*older)() = nullptr;                                 // the notes from before Notter
};
lv_obj_t* build(const Events& e, const Style& s);  // a new screen, not loaded yet
void gone();                       // the screen is about to be deleted; only build() may follow
void notes(const std::vector<Note>& v, int volume, int older);  // older: how many notes there are from before Notter
void playing(const std::string& name, const char* text);  // name "": nothing plays
void tasks(const std::vector<Task>& v, int more);
void page(Page p, bool slide);
Page page();
void show(const State& s);
void talk(const Talk& t);
void pace(uint32_t& pictures, uint32_t& ms);  // for testing: how many so far, and how long it took to compute the last one
void animate(uint32_t ms);         // the assistant's picture, while its page is shown
}
