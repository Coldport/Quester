// Finds the end of a question. Speech is what is clearly louder than the quietest moment of the last three seconds, so steady noise never counts for long.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
struct Ear {
  static constexpr int kSkip = 12, kPast = 30, kPer = 6;  // blocks of 256 samples, 16 ms; the past is kept as 30 values of about 0.1 s
  float past[kPast], sum = 0, loud = 0;
  int blocks = 0, have = 0, voice = 0, quiet = 0;
  bool spoke = false;
  // True when the speaker is done, or when nobody spoke for 7 s.
  bool done(const int16_t* p, size_t n) {
    if (++blocks <= kSkip) return false;  // the microphone settles
    float s = 0; for (size_t i = 0; i < n; i++) s += (float)p[i] * p[i];
    const float r = std::sqrt(s / (float)n);
    sum += r;
    if ((blocks - kSkip) % kPer == 0) { past[have++ % kPast] = sum / kPer; sum = 0; }
    float floor = r;
    if (have) floor = *std::min_element(past, past + std::min(have, kPast));
    if (r > std::max({floor * 2.5f, 45.f, loud * 0.08f})) { voice++; quiet = 0; } else quiet++;
    if (voice >= 12) { spoke = true; loud = std::max(loud * 0.998f, r); } else if (quiet > 30) voice = 0;  // a fifth of a second: a knock is not speech
    return spoke ? quiet > 90 : blocks > 440;
  }
};
