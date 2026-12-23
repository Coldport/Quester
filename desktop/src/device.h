// Talks to the Quester device over USB (found automatically) or Wi-Fi. All I/O runs on one worker thread.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "flash.h"
#include "world.h"
struct DevFile { std::string path, name; uint64_t size = 0; bool sd = false, route = false, relief = false, lines = false; world::Area box; int zoom = 0; };
struct DevNet { std::string ssid; int rssi = 0; bool open = false; };
struct DevState {
  enum Link { None, Usb, Wifi } link = None;
  bool fix = false, sd = false, imperial = false;
  double lat = 0, lon = 0, alt = 0;
  int sats = 0, battery = -1, wifi = 0, recording = 0, theme = 0, hide = 0;
  bool contours = true, relief = true;
  bool blocked = false;  // macOS may be refusing local network access
  bool board = false, ota = false;   // board: something is on USB that does not answer as Quester
  std::string ssid, ip, wifiError, fw, slot;
  uint64_t intFree = 0, intTotal = 0, sdFree = 0, sdTotal = 0;
  std::vector<DevFile> maps, trails;
  std::vector<DevNet> nets;
  bool scanning = false;
};
namespace device {
void start();
void stop();
DevState state();
using Done = std::function<void(std::string error)>;              // called on the worker thread
void useWifi(const std::string& host, const std::string& code, Done done = nullptr);  // done: "" once the device has answered over Wi-Fi
bool paired(std::string& host, std::string& code);  // true once when the cable has told us new Wi-Fi details
void sendFiles(std::vector<std::string> files, bool sd, world::Progress* p, Done done);
void fetch(const std::string& path, const std::string& saveAs, Done done);
void remove(const std::string& path, Done done);
void setTheme(int id, Done done);
void setLayers(int hide, bool contours, bool relief, Done done);
// Updates over the current link, or with cable set, installs everything through the board's own loader.
void update(std::shared_ptr<flash::Firmware> fw, bool cable, const std::string& temp, world::Progress* p, Done done);
void joinWifi(const std::string& ssid, const std::string& pass, Done done);  // USB only
void scanWifi();                                                               // USB only
}
