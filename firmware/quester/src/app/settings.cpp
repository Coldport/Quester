#include "settings.h"
#include <Preferences.h>
#include <esp_random.h>
Settings settings;
void Settings::load() {
  Preferences p;
  p.begin("quester", false);
  brightness = p.getUChar("bright", brightness);
  sleepSec = p.getUShort("sleep", sleepSec);
  uint8_t f = p.getUChar("flags", 0b011100);
  imperial = f & 1; night = f & 2; contours = f & 4; relief = f & 8; tapWake = f & 16; wifiOn = f & 32; saverWifi = f & 64; saver = f & 128;
  tzMin = p.getShort("tz", 0);
  lat = p.getDouble("lat", lat); lon = p.getDouble("lon", lon);
  zoom = p.getUChar("zoom", zoom);
  theme = p.getUChar("theme", 0);
  hide = p.getUShort("hide", 0);
  rim = p.getBool("rim", true); turnMap = p.getBool("turn", true);
  rimWidth = p.getUChar("rimw", 38); if (rimWidth < 20 || rimWidth > 56) rimWidth = 38;
  peepVolume = p.getUChar("vpeep", 85); if (peepVolume > 100) peepVolume = 85;
  noteVolume = p.getUChar("vnote", 85); if (noteVolume > 100) noteVolume = 85;
  travel = p.getUChar("travel", 0);
  charge = p.getUChar("charge", 0); if (charge > 2) charge = 0;
  compassOffset = p.getShort("coff", 0); compassDown = p.getBool("cdown", false);
  compassSaved = p.getBytesLength("ccal") == sizeof compassCal && p.getBytes("ccal", compassCal, sizeof compassCal) == sizeof compassCal;
  pin = p.getUInt("pin", 0);
  voice = p.getString("voice", "af_heart").c_str();
  noteKey.assign(p.getBytesLength("nkey") == 32 ? 32 : 0, 0);
  if (!noteKey.empty() && p.getBytes("nkey", noteKey.data(), 32) != 32) noteKey.clear();
  networks.clear();
  for (int i = 0; i < 6; i++) {
    String s = p.getString(("s" + String(i)).c_str(), "");
    if (s.length()) networks.push_back({s.c_str(), p.getString(("p" + String(i)).c_str(), "").c_str()});
  }
  p.end();
  if (pin < 100000) { pin = 100000 + esp_random() % 900000; save(); }
}
void Settings::save() {
  Preferences p;
  p.begin("quester", false);
  p.putUChar("bright", brightness);
  p.putUShort("sleep", sleepSec);
  p.putUChar("flags", imperial | night << 1 | contours << 2 | relief << 3 | tapWake << 4 | wifiOn << 5 | saverWifi << 6 | saver << 7);
  p.putShort("tz", tzMin);
  p.putDouble("lat", lat); p.putDouble("lon", lon);
  p.putUChar("zoom", zoom);
  p.putUChar("theme", theme);
  p.putUShort("hide", hide);
  p.putBool("rim", rim); p.putBool("turn", turnMap);
  p.putUChar("rimw", rimWidth);
  p.putUChar("vpeep", peepVolume); p.putUChar("vnote", noteVolume);
  p.putUChar("travel", travel);
  p.putUChar("charge", charge);
  p.putShort("coff", compassOffset); p.putBool("cdown", compassDown);
  if (compassSaved) p.putBytes("ccal", compassCal, sizeof compassCal);
  p.putUInt("pin", pin);
  p.putString("voice", voice.c_str());
  if (noteKey.size() == 32) p.putBytes("nkey", noteKey.data(), 32); else if (p.isKey("nkey")) p.remove("nkey");
  for (int i = 0; i < 6; i++) {
    bool have = i < (int)networks.size();
    p.putString(("s" + String(i)).c_str(), have ? networks[i].first.c_str() : "");
    p.putString(("p" + String(i)).c_str(), have ? networks[i].second.c_str() : "");
  }
  p.end();
}
