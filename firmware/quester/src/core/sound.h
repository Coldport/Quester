// Microphone and speaker share one I2S port, so only one part of the program can use it. A later User in the list wins:
// a recording stops a playback, and the SOS signal stops everything.
#pragma once
#include <atomic>
#include <mutex>
namespace sound {
enum class User : int { None, Peep, Player, Mic, Signal };
namespace detail { inline std::atomic<User> now{User::None}; inline std::mutex mx; inline void (*halt)() = nullptr; }
inline User user() { return detail::now; }
// halt has to stop the hardware and return after drop(). False when someone at least as important is using the sound.
inline bool take(User u, void (*halt)()) {
  std::lock_guard<std::mutex> g(detail::mx);
  const User had = detail::now;
  if (had >= u) return false;
  if (had != User::None && detail::halt) detail::halt();
  User none = User::None;
  if (!detail::now.compare_exchange_strong(none, u)) return false;  // it did not stop in time
  detail::halt = halt;
  return true;
}
inline void drop(User u) { detail::now.compare_exchange_strong(u, User::None); }  // once the hardware is free
}  // namespace sound
