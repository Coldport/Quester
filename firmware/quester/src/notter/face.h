// Notter's pages on the round display: tasks, the recorder (shown first) and recordings. Only draws; Events say what was tapped.
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
typedef struct _lv_obj_t lv_obj_t;  // so that the task list can be tested without LVGL
namespace notter::face {
enum Page { Recorder, Tasks, Recordings };
struct State {
  int battery = -1, minuteOfDay = -1, sending = -1, waiting = 0, level = 0;  // -1: unknown, or not sending
  bool charging = false, usb = false, recording = false;
  uint32_t seconds = 0;
  const char *problem = "", *wifi = "";
};
struct Task { std::string id, text; char state = 't'; bool ongoing = false; };  // t to do, p in progress, b blocked, d done
struct Note { std::string name, title, detail; bool synced = false; };
struct Events {
  void (*record)() = nullptr;
  void (*state)(const std::string& id, char state) = nullptr;
  void (*play)(const std::string& name) = nullptr;           // the one that plays: stop
  std::string (*remove)(const std::string& name) = nullptr;  // "" or what went wrong
  void (*volume)(int step) = nullptr;
  void (*sync)() = nullptr;                                  // look for the laptop now
  void (*older)() = nullptr;                                 // the notes from before Notter
};
lv_obj_t* build(const Events& e);  // a new screen, not loaded yet
void gone();                       // the screen is about to be deleted; only build() may follow
void notes(const std::vector<Note>& v, int volume, int older);  // older: how many notes there are from before Notter
void playing(const std::string& name, const char* text);  // name "": nothing plays
void tasks(const std::vector<Task>& v, int more);
void page(Page p, bool slide);
Page page();
void show(const State& s);
}
