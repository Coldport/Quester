#include "recorder.h"
#include <atomic>
#include <mutex>
#include "../app/settings.h"
#include "mic.h"
#include "notes.h"
#include "player.h"
namespace notter::recorder {
static std::atomic<const char*> why{""};
static std::mutex mx;
static std::string now;  // path of what was played last
bool start() {
  std::lock_guard<std::mutex> g(mx);
  if (mic::recording()) return true;
  std::string part, final;
  uint64_t room = 0;
  why = "";
  player::stop();
  if (!notes::create(part, final, room)) { why = "Storage is full"; return false; }
  if (mic::start(part, final, room)) return true;
  why = mic::error();
  return false;
}
void stop() { std::lock_guard<std::mutex> g(mx); mic::stop(); why = mic::error(); }
bool play(const std::string& path) {
  std::lock_guard<std::mutex> g(mx);
  now = path;
  const bool ok = player::play(path, settings.noteVolume);
  why = player::error();
  return ok;
}
std::string remove(const std::string& name, bool evenUnsynced) {
  std::lock_guard<std::mutex> g(mx);
  if (player::playing() && now == notes::path(name)) player::stop();
  switch (notes::erase(name, evenUnsynced)) {
    case notes::Erase::Gone: return "";
    case notes::Erase::Sending: return "It is being sent. Try again in a moment.";
    default: return "Could not delete it";
  }
}
std::string playing() { std::lock_guard<std::mutex> g(mx); return player::playing() ? now : ""; }
const char* problem() { return why.load()[0] ? why.load() : player::error()[0] ? player::error() : mic::error(); }
}  // namespace notter::recorder
