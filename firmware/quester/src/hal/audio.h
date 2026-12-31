// Quester's own sounds on the speaker: the SOS signal and the charging sound. Voice notes are in src/notter.
#pragma once
#include <cstddef>
#include <cstdint>
namespace audio {
enum class State : uint8_t { Idle, Signal, Peep };
bool signal();        // SOS in Morse on the speaker until stop(). Stops a recording, which is kept, or a playback
// Volume is 0 (silent) to 100, in steps of 0.4 dB. 85 is the level the SOS signal always has.
bool peep(int tune, int volume);  // a short, soft sound, see core/chime.h; nothing when the sound hardware is in use
void stop();          // returns once the hardware is free
State state();
bool morseOn();       // SOS pattern as it should look right now, also without sound
void dump(char* out, size_t n);
const char* error();  // why the last call failed
}
