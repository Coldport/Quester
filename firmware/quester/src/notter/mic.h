// Records the microphone as 16 kHz, 16 bit, mono WAV. One task reads the microphone into 8 s of memory and another writes the file,
// so a slow card does not lose sound.
#pragma once
#include <cstdint>
#include <string>
namespace notter::mic {
struct Stats { uint32_t samples = 0, dropped = 0, clipped = 0, ms = 0, ringPeak = 0; int peak = 0; };
bool start(const std::string& part, const std::string& final, uint64_t maxBytes);
void stop();                 // returns once the file is closed and has its final name
bool recording();            // the microphone is on
bool saving();               // also while the end is still being written
uint32_t seconds();
int level();                 // 0..100
Stats stats();               // of the current or last recording
const char* error();         // why the last recording failed or ended early, or ""
}
