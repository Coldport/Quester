// The assistant: listens, hands the question to the laptop and speaks the answer. Everything stays in memory: no recording, no note.
// It has no task of its own: tick() moves it on, from the main task. The part for the laptop is called by link's task.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
namespace notter::talk {
enum class State { Off, Idle, Listening, Heard, Thinking, Speaking };
void open();                  // the assistant's page is shown
void close();                 // returns once microphone and speaker are free
void press();                 // talk, send, cancel or interrupt, whichever fits
void tick();
bool on();
bool busy();                  // someone is talking to it, or did a moment ago
State state();
bool laptop();                // it asked for news a moment ago
int level();
std::string status();         // what the laptop is doing
std::string words();          // what was heard, then the answer
void setVoice(int index);     // chosen on the screen
// For the laptop:
void seen();                  // it asked how the device is
std::string json();
std::shared_ptr<int16_t> audio(uint32_t id, size_t& bytes);
void tell(uint32_t id, const std::string& s);
void setWords(uint32_t id, const std::string& s);
bool say(uint32_t id, const void* p, size_t n);  // 16 kHz, 16 bit; false when it was interrupted or there is no room
void end(uint32_t id);        // nothing more comes
bool voice(const std::string& id);
}
