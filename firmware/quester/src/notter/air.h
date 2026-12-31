// When Notter syncs over Wi-Fi. The radio belongs to src/app/net: if the user has Wi-Fi on, Notter just listens there. If it is off, Notter borrows it
// while charging and for a while after a note, a changed task or a tap on the status line, but not in power saving, and on a hike only while charging.
// All of it runs on the main task; the connections are served by link.
#pragma once
#include <string>
namespace notter::air {
void loop();
void wake();               // look for the laptop now
bool paired();
const char* state();       // for the Mac app: off, joining, online, failed
const char* status();      // for the screen, "" when there is nothing to say
std::string network();     // that is used or was tried
void pair(const std::string& name, const std::string& pass, const std::string& key);  // an empty pass for a network Quester knows: the saved one
void unpair();             // Quester's own Wi-Fi settings stay
}
