// The voices of the assistant, in the order they are offered. The id is what the speech model calls them.
#pragma once
#include <cstring>
namespace notter {
struct Voice { const char *id, *name, *kind; };
constexpr const char* kRobot = "fx_core";  // made on the laptop from another voice, in the Notter app
constexpr Voice kVoices[] = {
  {kRobot, "Core", "Robotic"},
  {"af_heart", "Heart", "American"}, {"af_bella", "Bella", "American"}, {"af_nicole", "Nicole", "American"}, {"af_aoede", "Aoede", "American"}, {"af_kore", "Kore", "American"}, {"af_sarah", "Sarah", "American"},
  {"af_nova", "Nova", "American"}, {"af_sky", "Sky", "American"}, {"af_alloy", "Alloy", "American"}, {"af_jessica", "Jessica", "American"}, {"af_river", "River", "American"},
  {"am_michael", "Michael", "American"}, {"am_fenrir", "Fenrir", "American"}, {"am_puck", "Puck", "American"}, {"am_echo", "Echo", "American"}, {"am_eric", "Eric", "American"}, {"am_liam", "Liam", "American"}, {"am_onyx", "Onyx", "American"}, {"am_adam", "Adam", "American"}, {"am_santa", "Santa", "American"},
  {"bf_emma", "Emma", "British"}, {"bf_isabella", "Isabella", "British"}, {"bf_alice", "Alice", "British"}, {"bf_lily", "Lily", "British"},
  {"bm_george", "George", "British"}, {"bm_fable", "Fable", "British"}, {"bm_lewis", "Lewis", "British"}, {"bm_daniel", "Daniel", "British"}};
constexpr int kVoiceCount = sizeof kVoices / sizeof *kVoices;
inline int voiceIndex(const char* id) { for (int i = 0; i < kVoiceCount; i++) if (!strcmp(kVoices[i].id, id)) return i; return -1; }
}  // namespace notter
