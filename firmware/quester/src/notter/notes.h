// Notter's recordings: notter/new until the laptop confirms it has them, then notter/old.
// The microSD card is used when there is one, otherwise the internal flash. Same layout as the Notter device.
#pragma once
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>
namespace notter::notes {
constexpr time_t kClockValid = 1750000000;  // anything earlier means the clock was never set
struct Kept { std::string name; uint32_t size; bool synced; };
void begin();                 // after storage::begin(); rescues a recording cut off by a flat battery
bool create(std::string& part, std::string& final, uint64_t& room);  // paths for a new note; false when full
std::vector<Kept> kept(size_t max);                     // everything still on the device, newest first
std::string path(const std::string& name);              // of a note, synced or not, or ""
enum class Erase { Gone, Sending, Failed };
Erase erase(const std::string& name, bool evenUnsynced);  // Gone also when there was none. Use recorder::remove(), which stops playback first
struct Hold { explicit Hold(const std::string& name); ~Hold(); };  // while it lives, this note cannot be erased
struct Fresh { std::string name; uint32_t size; };
std::vector<Fresh> unsynced();                          // not on the laptop yet, oldest first
std::string find(const std::string& name);              // path of one of those, or ""
bool confirm(const std::string& name, uint32_t size);   // the laptop has it
std::string folder();         // where Notter keeps its files, or ""
int waiting();                // how many are not on the laptop yet; remembered until changed()
void changed();               // a note was added
uint32_t version();           // different after every change
bool import(const std::string& path, time_t made);  // moves a WAV file on the same volume in as a new note; made: 0 when not known
long madeAt(const std::string& name);                   // unix seconds, 0 when the clock was not set
}
