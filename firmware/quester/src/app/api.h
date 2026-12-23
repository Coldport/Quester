// What the laptop app can ask for, shared by the USB and Wi-Fi links.
#pragma once
#include <string>
#include "../hal/storage.h"
namespace api {
std::string status();   // one-line JSON
std::string files();
std::string networks();
bool known(const std::string& path, bool gpxOnly = false);  // only listed files may be read or removed
bool removeFile(const std::string& path);
// Validates an upload and picks its destination. Returns an error message, or empty on success.
std::string incoming(const std::string& name, uint64_t size, bool sd, std::string& part, std::string& final);
bool commit(const std::string& part, const std::string& final);
void setClock(long utc, int tzMin);
void loop();            // UI task: applies map changes made by other tasks
}
