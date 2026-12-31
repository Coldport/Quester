// Plays a voice note through the speaker. Quiet recordings are made louder.
#pragma once
#include <cstdint>
#include <string>
namespace notter::player {
bool play(const std::string& path, int volume);  // volume 0..100; stops what was playing
void setVolume(int volume);                      // also while it plays
void stop();                                     // returns once the sound hardware is free
bool playing();
uint32_t seconds();
const char* error();
}
