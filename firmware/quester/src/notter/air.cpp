#include "air.h"
#include <Arduino.h>
#include <WiFi.h>
#include <fcntl.h>
#include <lwip/sockets.h>
#include <mdns.h>
#include <algorithm>
#include "../app/download.h"
#include "../app/net.h"
#include "../app/recorder.h"
#include "../app/settings.h"
#include "../hal/board.h"
#include "link.h"
#include "mic.h"
#include "notes.h"
#include "secure.h"
#include "talk.h"
#include "tasks.h"
namespace notter::air {
namespace {
constexpr uint32_t kWindow = 90000, kAgain = 300000;
int ls = -1;
bool wide = false, poke = false, failed = false, plugged = false, declined = false, served = false, borrowed = false;
uint32_t until = 0, tried = 0;
std::string name;
void shut() { if (ls >= 0) close(ls); ls = -1; link::hangUp(); }
void announce() {  // the app looks for notter-<id>.local, and quester.local stays as it was
  char h[24]; snprintf(h, sizeof h, "notter-%012llx", ESP.getEfuseMac());
  mdns_ip_addr_t a = {};
  a.addr.type = ESP_IPADDR_TYPE_V4;
  a.addr.u_addr.ip4.addr = (uint32_t)WiFi.localIP();
  if (mdns_hostname_exists(h)) mdns_delegate_hostname_set_address(h, &a); else mdns_delegate_hostname_add(h, &a);
}
bool listen() {
  ls = socket(AF_INET, SOCK_STREAM, 0);
  if (ls < 0) return false;
  const int yes = 1;
  setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
  sockaddr_in a = {};
  a.sin_family = AF_INET; a.sin_port = htons(secure::kPort); a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(ls, (sockaddr*)&a, sizeof a) || ::listen(ls, 1) || fcntl(ls, F_SETFL, O_NONBLOCK)) { close(ls); ls = -1; return false; }
  announce();
  return true;
}
}  // namespace
bool paired() { return settings.noteKey.size() == 32; }
void wake() { poke = true; declined = false; }
void loop() {
  static uint32_t power = 0, rev = tasks::rev();
  static bool wasSaving = false;
  const uint32_t now = millis();
  if (now - power > 2000 || !power) { power = now; const bool p = board::readPower().usb; if (p != plugged) declined = false; plugged = p; }
  const bool saving = mic::saving(), hiking = ::recorder::state() != ::recorder::State::Idle;
  if (wasSaving && !saving) poke = true;
  wasSaving = saving;
  if (const uint32_t r = tasks::rev(); r != rev) { rev = r; if (tasks::changed()) poke = true; }
  static bool own = settings.wifiOn;
  if (own && !settings.wifiOn && !settings.saver) { declined = true; wide = false; }  // turned off by hand: it stays off until the next note, tap or time it is plugged in
  own = settings.wifiOn;
  if (poke) { poke = false; declined = false; wide = true; until = now + kWindow; tried = 0; }
  if (served && !link::serving()) { served = false; if (!notes::waiting() && !tasks::changed()) until = now + 8000; else if (wide) until = now + kWindow; }  // nothing left to do
  if (wide && !link::serving() && (int32_t)(now - until) > 0) wide = false;
  const auto s = net::state();
  if (borrowed && !net::borrowed()) { borrowed = false; if (s == net::State::Off) { declined = true; wide = false; } }  // the user turned it off, or on for good
  if (s == net::State::Online) failed = false;
  const bool want = paired() && !saving && !declined && !link::cabled() && (talk::on() || (!settings.saver && (plugged || (wide && !hiking))));
  if (want && s == net::State::Off && !settings.networks.empty() && (!tried || now - tried > kAgain)) { tried = now; failed = false; name = settings.networks[0].first; borrowed = net::borrow(); }
  else if (borrowed && s == net::State::Failed) { failed = true; tried = now; borrowed = false; net::giveBack(); }
  // A recording needs the memory that Wi-Fi takes, so it does not wait for anything but a download.
  else if (borrowed && !want && !download::busy() && (saving || (!link::serving() && net::idle() > 20000 && now - tried > 30000))) { borrowed = false; net::giveBack(); }
  if (!paired() || saving || net::state() != net::State::Online) { if (ls >= 0) shut(); return; }
  static bool quick = false;
  if (talk::on() != quick) { quick = talk::on(); WiFi.setSleep(!quick); }  // answers come faster, at some cost to the battery
  static uint32_t ip = 0;
  if (const uint32_t i = WiFi.localIP(); i != ip) { ip = i; if (ls >= 0) shut(); }
  if (ls < 0 && !listen()) return;
  const int c = accept(ls, nullptr, nullptr);
  if (c < 0) return;
  if (link::serve(c, settings.noteKey)) served = true; else close(c);
}
const char* state() {
  if (failed) return "failed";
  switch (net::state()) { case net::State::Connecting: return "joining"; case net::State::Online: return "online"; case net::State::Failed: return "failed"; default: return "off"; }
}
const char* status() {
  if (!paired() || (!notes::waiting() && !tasks::changed())) return "";
  const std::string s = state();
  return s == "joining" ? "Joining Wi-Fi" : s == "online" ? "Looking for laptop" : s == "failed" ? "Wi-Fi not found" : settings.saver ? "" : "Tap to sync";
}
std::string network() { const std::string s = net::ssid(); return net::state() != net::State::Off && net::state() != net::State::Hotspot && !s.empty() ? s : !name.empty() ? name : settings.networks.empty() ? "" : settings.networks[0].first; }
void pair(const std::string& n, const std::string& pass, const std::string& key) {
  link::hangUp();
  settings.noteKey = key; settings.save();
  const auto k = std::find_if(settings.networks.begin(), settings.networks.end(), [&](auto& e) { return e.first == n; });
  const bool known = k != settings.networks.end() && (pass.empty() || pass == k->second);
  const std::string p = known ? k->second : pass;
  name = n; failed = declined = false; wide = true; until = millis() + kWindow; tried = millis();
  if (net::state() == net::State::Online && net::ssid() == n && known) return;
  if (settings.wifiOn) net::connect(n, p); else borrowed = net::borrow(n, p);
}
void unpair() { link::hangUp(); settings.noteKey.clear(); settings.save(); wide = failed = false; name.clear(); }
}  // namespace notter::air
