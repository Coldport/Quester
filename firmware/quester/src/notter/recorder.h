// Starting, stopping, playing and deleting voice notes, from the screen or the cable. Not to be confused with the trail recorder in src/app.
#pragma once
#include <string>
namespace notter::recorder {
bool start();
void stop();
bool play(const std::string& path);    // also a note in /voice, from before Notter
std::string playing();                 // path of the note that is heard now, or ""
std::string remove(const std::string& name, bool evenUnsynced);  // a Notter note; "" or what went wrong
const char* problem();                 // why the last of these failed, or ""
}
