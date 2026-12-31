// User preferences, persisted in NVS.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
struct Settings {
  uint8_t brightness = 200;
  uint16_t sleepSec = 60;     // 0 = never
  bool imperial = false, night = false, contours = true, relief = true, tapWake = true, wifiOn = false;
  bool saver = false;         // power saving: Wi-Fi off, dim screen, short timeout, dark map, slower processor
  bool saverWifi = false;     // Wi-Fi was on when power saving began, so it comes back afterwards
  uint8_t charge = 0;         // battery charging speed: 0 = 200 mA, 1 = 400 mA, 2 = 800 mA
  int16_t tzMin = 0;
  double lat = 46.5810, lon = 7.9080;  // last map centre
  uint8_t zoom = 14;
  uint8_t theme = 0;          // theme::Id
  bool rim = true;            // compass ring around the map, in every theme
  bool turnMap = true;        // the map turns with the compass; otherwise north stays up
  uint8_t rimWidth = 38;      // pixels
  uint8_t peepVolume = 85, noteVolume = 85;  // percent, see audio.h: charging sound and voice notes
  uint16_t hide = 0;          // Show bits in core/render.h that are off
  uint8_t travel = 0;         // route::Mode last used
  int16_t compassOffset = 0;  // degrees added to the compass, on top of the magnetic correction
  bool compassDown = false;   // sensor fitted with its parts facing away from the screen
  bool compassSaved = false;
  uint8_t compassCal[22] = {};
  uint32_t pin = 0;           // access code for the laptop app
  std::vector<std::pair<std::string, std::string>> networks;
  std::string voice = "af_heart";  // of the assistant, see notter/voices.h
  std::string noteKey;  // 32 bytes shared with the Notter app, for syncing over Wi-Fi. Empty: not set up
  void load();
  void save();
};
extern Settings settings;
