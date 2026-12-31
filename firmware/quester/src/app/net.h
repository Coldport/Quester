// Wi-Fi, HTTPS and place search.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "../core/pmtiles.h"
namespace net {
enum class State : uint8_t { Off, Connecting, Online, Hotspot, Failed };
struct Ap { std::string ssid; int rssi; bool open; };
void begin();
void setEnabled(bool on);
void connect(const std::string& ssid, const std::string& pass);  // remembered once it succeeds
void startHotspot();
bool borrow();         // on for Notter only, with the networks that are saved. The user's setting stays off
bool borrow(const std::string& ssid, const std::string& pass);
void giveBack();       // off again, unless the user turned it on meanwhile
bool borrowed();
uint32_t idle();       // ms since something was last fetched
void forget(const std::string& ssid);
void scan();
bool scanning();
std::vector<Ap> results();
State state();
std::string ssid(), ip();
std::string hotspotName(), hotspotPass();
void loop();  // UI task housekeeping

// One keep-alive HTTPS connection with retries.
class Https {
 public:
  ~Https();
  // Reads [off, off+len) when len > 0, else the whole body up to maxLen.
  bool get(const std::string& url, uint64_t off, uint32_t len, std::vector<uint8_t>& out, size_t maxLen = 1u << 20);
  int status = 0;
  volatile bool* cancel = nullptr;
 private:
  bool once(const std::string& url, uint64_t off, uint32_t len, std::vector<uint8_t>& out, size_t maxLen);
  void* h_ = nullptr;
  std::string host_;
};

struct Place { std::string name, detail; double lat, lon, minLat, minLon, maxLat, maxLon; bool park; };
// Blocking; call from a worker task.
bool searchPlaces(const std::string& q, std::vector<Place>& out);
bool parksNear(double lat, double lon, std::vector<Place>& out);
}  // namespace net
