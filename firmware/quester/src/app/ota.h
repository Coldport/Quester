// Replaces the firmware with an image sent over USB or Wi-Fi. The new image goes into the unused app slot, so a
// failed transfer changes nothing, and one that does not start properly is rolled back by the bootloader.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
namespace ota {
bool supported();          // false on the first layout, which had a single app slot
const char* version();
const char* slot();        // "app0" or "app1"
std::string begin(uint32_t size);  // returns an error, or empty
std::string write(const void* data, size_t n);
std::string finish();      // checks the image, selects it and restarts shortly after
void cancel();
bool onTrial();            // a new firmware that has not been confirmed yet
int percent();             // -1 when no update is running
void loop(bool healthy);   // confirms a new firmware once it has run for a while
}
