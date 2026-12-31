// Plays a voice note through the speaker. Quiet recordings are made louder.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
namespace notter::player {
bool play(const std::string& path, int volume);  // volume 0..100; stops what was playing
void setVolume(int volume);                      // also while it plays
void stop();                                     // returns once the sound hardware is free
bool playing();
uint32_t seconds();
const char* error();
// Speech that arrives while it plays, for the assistant: 16 kHz, 16 bit.
bool openLive(int volume);
bool feed(const void* d, size_t bytes);            // all of it or nothing
size_t room();                                     // bytes that fit now
void finish();                                     // nothing more comes: stop when all of it was played
bool live();
void freeLive();                                   // gives the memory back, once it does not play
int level();                                       // 0..100, of what plays live
}
