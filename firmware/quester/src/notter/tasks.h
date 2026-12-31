// The laptop's task list, kept on the device. A change made here waits until the laptop has fetched it.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "face.h"
namespace notter::tasks {
void begin();                                   // after notes::begin()
std::vector<face::Task> list(int& more);        // more: tasks that did not fit
bool set(const std::string& id, char state);    // false when it could not be stored
uint32_t rev();                                 // different after every change
int changed();                                  // changes the laptop has not fetched
uint32_t crc();                                 // of the list as the laptop sent it
std::string changesJson();
bool replace(const std::string& body, uint32_t crc, uint32_t rev);  // false if something changed here since rev
}
