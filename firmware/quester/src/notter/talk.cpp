#include "talk.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <atomic>
#include <mutex>
#include "../app/settings.h"
#include "air.h"
#include "mic.h"
#include "player.h"
#include "recorder.h"
#include "voices.h"
namespace notter::talk {
namespace {
constexpr size_t kMost = 16000 * 30;  // samples
std::mutex mx;
std::atomic<State> st{State::Off};
std::atomic<bool> pressed{false}, keep{false};  // keep: the voice has to be saved, by the main task
std::atomic<uint32_t> polled{0}, id{1}, used{0};
std::shared_ptr<int16_t> heard;                 // shared with a transfer that may still run when the page closes
size_t got = 0;
bool ended = false, newVoice = false, sample = false;
std::string doing, text, chosen;                // chosen: the voice, as the laptop may set it at any time
void listen() {
  got = 0; doing.clear();
  if (!heard || heard.use_count() > 1) heard.reset((int16_t*)heap_caps_malloc(kMost * 2, MALLOC_CAP_SPIRAM), heap_caps_free);
  st = heard && mic::listen(heard.get(), kMost) ? State::Listening : State::Idle;
  if (st == State::Idle) doing = heard ? mic::error() : "Out of memory";
}
}  // namespace
void tick() {
  if (keep.exchange(false)) { { std::lock_guard<std::mutex> g(mx); settings.voice = chosen; } settings.save(); }
  std::unique_lock<std::mutex> g(mx, std::try_to_lock);
  if (!g || st == State::Off) return;
  const bool p = pressed.exchange(false);
  if (st > State::Idle || p) used = millis() | 1;
  static uint32_t alone = 0;  // since when a question waits without the laptop there
  if (st < State::Heard || (st == State::Speaking && ended) || (polled && millis() - polled < 2000)) alone = millis();
  else if (millis() - alone > 15000) { id++; if (player::live()) player::stop(); doing = "No answer from the Mac"; st = State::Idle; alone = millis(); return; }
  switch (st) {
    case State::Off: break;
    case State::Idle: if (p) { text.clear(); listen(); } break;
    case State::Listening:
      if (!p && !mic::ended() && mic::listening()) break;
      mic::stopListening();
      if (mic::spoke()) { got = mic::heard(); id++; ended = false; doing.clear(); st = State::Heard; } else { st = State::Idle; doing = mic::error(); }
      break;
    case State::Heard: case State::Thinking: if (p) { id++; doing.clear(); st = State::Idle; } break;
    case State::Speaking:
      if (p) { id++; player::stop(); listen(); }
      else if (!player::playing()) { const bool all = ended; id++; if (sample || !all) st = State::Idle; else listen(); }  // the conversation goes on; without an answer it ends
      break;
  }
}
void open() {
  if (mic::recording() || st != State::Off) return;
  if (player::playing()) player::stop();
  {
    std::lock_guard<std::mutex> g(mx);
    if (chosen.empty()) chosen = settings.voice;
    text.clear(); doing.clear(); pressed = false; used = 0;
    st = State::Idle;
  }
  air::wake();
}
void close() {
  if (st == State::Off) return;
  std::lock_guard<std::mutex> g(mx);
  st = State::Off; id++;
  mic::stopListening();
  if (player::live()) player::stop();
  player::freeLive();
  heard.reset(); got = 0;
}
void press() { pressed = true; }
bool on() { return st != State::Off; }
State state() { return st; }
bool busy() { return st != State::Off && (st != State::Idle || newVoice || (used && millis() - used < 12000)); }
void seen() { polled = millis() | 1; }
bool laptop() { return polled && millis() - polled < 6000; }
int level() { return st == State::Listening ? mic::level() : st == State::Speaking ? player::level() : 0; }
std::string status() { std::lock_guard<std::mutex> g(mx); return doing; }
std::string words() { std::lock_guard<std::mutex> g(mx); return text; }
void setVoice(int i) {
  if (i < 0 || i >= kVoiceCount) return;
  std::lock_guard<std::mutex> g(mx);
  chosen = kVoices[i].id; newVoice = keep = true;
}
bool voice(const std::string& v) {
  if (voiceIndex(v.c_str()) < 0) return false;
  std::lock_guard<std::mutex> g(mx);
  newVoice = false;
  if (chosen != v) { chosen = v; keep = true; }
  return true;
}
std::string json() {
  seen();
  std::lock_guard<std::mutex> g(mx);
  static const char* n[] = {"off", "idle", "listening", "heard", "thinking", "speaking"};
  char b[200];
  snprintf(b, sizeof b, "{\"id\":%lu,\"state\":\"%s\",\"bytes\":%u,\"room\":%u,\"volume\":%d,\"voice\":\"%s\",\"newvoice\":%d}\n", (unsigned long)id, n[(int)st.load()], (unsigned)(got * 2), (unsigned)player::room(), (int)settings.noteVolume,
           (chosen.empty() ? "af_heart" : chosen.c_str()), (int)newVoice);
  return b;
}
std::shared_ptr<int16_t> audio(uint32_t i, size_t& n) { std::lock_guard<std::mutex> g(mx); if (i != id || st != State::Heard) return nullptr; st = State::Thinking; n = got * 2; return heard; }
void tell(uint32_t i, const std::string& s) { std::lock_guard<std::mutex> g(mx); if (i == id) doing = s; }
void setWords(uint32_t i, const std::string& s) { std::lock_guard<std::mutex> g(mx); if (i == id) text = s; }
bool say(uint32_t i, const void* p, size_t n) {
  std::lock_guard<std::mutex> g(mx);
  if (i != id || (st != State::Thinking && st != State::Speaking && st != State::Idle)) return false;  // idle: a sample of a voice
  if (st != State::Speaking) { if (!player::openLive(settings.noteVolume)) { doing = player::error(); return false; } ended = false; sample = st == State::Idle; st = State::Speaking; }
  return player::feed(p, n);
}
void end(uint32_t i) {
  std::lock_guard<std::mutex> g(mx);
  if (i != id) return;
  if (st == State::Speaking) { ended = true; player::finish(); } else if (st == State::Thinking || st == State::Heard) st = State::Idle;
}
}  // namespace notter::talk
