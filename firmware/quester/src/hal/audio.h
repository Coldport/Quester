// Microphones (ES7210) and speaker (ES8311) on one I2S port. 16 kHz, mono WAV files.
#pragma once
#include <cstdint>
#include <string>
namespace audio {
enum class State : uint8_t { Idle, Recording, Playing, Signal, Peep };
bool record(const std::string& path, uint64_t maxBytes);
// Volumes are 0 (silent) to 100, in steps of 0.4 dB. 85 is the level the SOS signal always has.
bool play(const std::string& path, int volume);
bool signal();        // SOS in Morse on the speaker until stop()
bool peep(int tune, int volume);  // a short, soft sound, see core/chime.h; nothing when the sound hardware is in use
void stop();          // returns once the file is closed
State state();
uint32_t seconds();   // position in the current recording or playback
int level();          // 0..100, microphone level or playback level
bool morseOn();       // SOS pattern as it should look right now, also without sound
void dump(char* out, size_t n);
const char* error();  // why the last call failed
}
