#include "link.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_rom_crc.h>
#include <fcntl.h>
#include <hal/usb_serial_jtag_ll.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include "../app/ota.h"
#include "../app/settings.h"
#include "../hal/board.h"
#include "../hal/gps.h"
#include "../hal/storage.h"
#include "mic.h"
#include "notes.h"
#include "player.h"
#include "recorder.h"
#include "tasks.h"
namespace notter::link {
namespace {
constexpr size_t kBlock = 8192;
std::atomic<bool> working{false};
std::atomic<int> pct{-1};
std::mutex mx;
std::string next;
bool alive = false;

// Settings belong to the main task, so changes to them are made there.
struct Job { std::function<void()> f; std::atomic<int> state{0}; };  // 0 waiting, 1 running, 2 done, 3 given up
std::shared_ptr<Job> job;
bool onMain(std::function<void()> f) {
  auto j = std::make_shared<Job>();
  j->f = std::move(f);
  { std::lock_guard<std::mutex> g(mx); job = j; }
  for (int i = 0; i < 1500 && j->state != 2; i++) delay(2);
  int waiting = 0;
  if (j->state.compare_exchange_strong(waiting, 3)) return false;
  while (j->state != 2) delay(2);
  return true;
}

bool send(const void* d, size_t n) {  // false once the laptop stops reading
  auto* p = (const uint8_t*)d;
  uint32_t t = millis();
  while (n && millis() - t < 2000) { const size_t k = Serial.write(p, n); p += k; n -= k; if (k) t = millis(); else delay(1); }
  return !n;
}
// Arduino's driver sends one 64 byte packet per interrupt, about 44 KB/s. For notes, fill the USB hardware directly.
// Only used between flush() and the next Serial call, so the two never write at the same time.
bool sendFast(const uint8_t* p, size_t n) {
  uint32_t t = millis();
  while (n) {
    if (!usb_serial_jtag_ll_txfifo_writable()) {
      if (millis() - t > 2000) return false;
      if (millis() - t > 5) delay(1);
      continue;
    }
    const int k = usb_serial_jtag_ll_write_txfifo(p, std::min<size_t>(n, 64));
    if (k <= 0) continue;
    usb_serial_jtag_ll_txfifo_flush();
    p += k; n -= k; t = millis();
  }
  return true;
}
void flush() { Serial.flush(); delay(2); }
void say(const std::string& s) { send(s.data(), s.size()); }
void ok(bool good, const char* e = "") { say(good ? "OK\n" : std::string("ERR ") + e + "\n"); }

void get(const char* a) {
  unsigned long from = 0; char name[64] = {};
  if (sscanf(a, "%lu %63s", &from, name) != 2) return ok(false, "Bad request");
  const notes::Hold hold(name);  // not deleted on the screen while it is read
  const std::string path = notes::find(name);
  const int f = path.empty() ? -1 : open(path.c_str(), O_RDONLY);
  if (f < 0) return ok(false, "No such note");
  struct stat st;
  const unsigned long size = fstat(f, &st) ? 0 : st.st_size;
  if (from > size) { close(f); return ok(false, "Bad offset"); }
  std::unique_ptr<uint8_t, decltype(&free)> b((uint8_t*)heap_caps_malloc(kBlock, MALLOC_CAP_SPIRAM), free);
  if (!b) { close(f); return ok(false, "Out of memory"); }
  say("FILE " + std::to_string(size - from) + "\n");
  flush();
  uint32_t crc = 0;
  unsigned long at = from;
  bool gone = false;
  // Each block is followed by the CRC32 of everything sent so far, so the laptop can keep what arrived if the connection breaks.
  while (at < size && !gone) {
    const size_t k = std::min<unsigned long>(kBlock, size - at);
    if (!storage::readAt(f, at, b.get(), k)) break;
    crc = esp_rom_crc32_le(crc, b.get(), k);
    uint8_t c[4]; memcpy(c, &crc, 4);
    gone = !sendFast(b.get(), k) || !sendFast(c, 4);
    at += k;
    pct = (int)(at * 100ull / size);
    delay(1);  // the screen gets its turn
  }
  close(f);
  pct = -1;
  flush();
  if (gone) return;
  say("\n");
  ok(at == size, "The card could not be read");
}
// "settasks <bytes> <crc32> <rev>", then the list in blocks that are each answered with "+".
void setTasks(const char* a) {
  unsigned long n = 0, want = 0, rev = 0;
  if (sscanf(a, "%lu %lu %lu", &n, &want, &rev) != 3 || n > 48000) return ok(false, "Bad request");
  std::string s(n, 0);
  say("+\n"); flush();
  uint32_t t = millis();
  for (size_t k = 0; k < n;) {
    const int c = Serial.read();
    if (c < 0) { if (millis() - t > 3000) return ok(false, "Timed out"); delay(1); continue; }
    s[k++] = (char)c; t = millis();
    if (k % 512 == 0 || k == n) { say("+\n"); flush(); }
  }
  if (esp_rom_crc32_le(0, (const uint8_t*)s.data(), n) != want) return ok(false, "Damaged");
  ok(tasks::replace(s, want, rev), "Changed on the device");
}
void info() {
  const auto p = board::readPower();
  const auto s = mic::stats();
  const bool card = storage::sdReady();
  char b[700];
  // "host" tells the Mac app that this is not a Notter device: it must not offer its own firmware.
  snprintf(b, sizeof b, "{\"app\":\"notter\",\"host\":\"quester\",\"protocol\":3,\"fw\":\"%s\",\"board\":\"1.75\",\"id\":\"%012llx\",\"battery\":%d,\"charging\":%d,\"time\":%lld,\"tz\":%d,\"card\":%d,\"free\":%llu,\"recording\":%d,\"waiting\":%d,"
                        "\"tasks\":{\"changed\":%d,\"crc\":%lu},\"talk\":0,\"near\":0,\"volume\":%d,\"last\":{\"samples\":%lu,\"dropped\":%lu,\"clipped\":%lu,\"ms\":%lu,\"peak\":%d,\"ring\":%lu,\"error\":\"%s\"}}\n",
           ota::version(), ESP.getEfuseMac(), p.percent, (int)p.charging, (long long)time(nullptr), settings.tzMin, (int)card, storage::freeBytes(card ? storage::Where::Sd : storage::Where::Internal), (int)mic::saving(), notes::waiting(),
           tasks::changed(), (unsigned long)tasks::crc(), (int)settings.noteVolume, (unsigned long)s.samples, (unsigned long)s.dropped, (unsigned long)s.clipped, (unsigned long)s.ms, s.peak, (unsigned long)s.ringPeak, mic::error());
  say(b);
  ok(true);
}
void clock(const char* a) {
  long t = 0; int z = 0;
  if (sscanf(a, "%ld %d", &t, &z) != 2 || t < (long)notes::kClockValid || z < -840 || z > 840) return ok(false, "Bad time");
  ok(onMain([=] {
    if (!gps::last().valid && labs(t - (long)time(nullptr)) > 2) { timeval v{t, 0}; settimeofday(&v, nullptr); board::rtcWrite((uint32_t)t); }  // satellites know better
    if (z != settings.tzMin) { settings.tzMin = (int16_t)z; settings.save(); }
  }), "Busy");
}
void command(const std::string& line) {
  const size_t sp = line.find(' ');
  const std::string c = line.substr(0, sp), arg = sp == std::string::npos ? "" : line.substr(sp + 1);
  const char* a = arg.c_str();
  if (c == "info") info();
  else if (c == "notes") {
    std::string o = "{\"notes\":[";
    for (auto& n : notes::unsynced()) o += (o.back() == '[' ? "{\"name\":\"" : ",{\"name\":\"") + n.name + "\",\"size\":" + std::to_string(n.size) + "}";
    say(o + "]}\n");
    ok(true);
  }
  else if (c == "get") get(a);
  else if (c == "ack") { unsigned long n = 0; char name[64] = {}; ok(sscanf(a, "%lu %63s", &n, name) == 2 && notes::confirm(name, n), "That note does not match"); }
  else if (c == "forget") { const std::string e = recorder::remove(arg, false); ok(e.empty(), e.c_str()); }
  else if (c == "changes") { say(tasks::changesJson()); ok(true); }
  else if (c == "settasks") setTasks(a);
  else if (c == "clock") clock(a);
  else if (c == "volume") {
    const int v = atoi(a);
    if (v < 10 || v > 100) return ok(false, "Bad volume");
    ok(onMain([=] { settings.noteVolume = (uint8_t)v; settings.save(); player::setVolume(v); }), "Busy");
  }
  else if (c == "talk") { say("{\"id\":0,\"state\":\"off\",\"bytes\":0,\"room\":0}\n"); ok(true); }
  else ok(false, "Quester cannot do that yet");
}
void task(void*) {
  uint32_t last = millis();
  for (;;) {
    std::string s;
    {
      std::lock_guard<std::mutex> g(mx);
      s.swap(next);
      if (s.empty() && millis() - last > 10000) { alive = false; break; }
    }
    if (s.empty()) { delay(3); continue; }
    command(s);
    flush();
    last = millis();
    working = false;
  }
  vTaskDelete(nullptr);
}
}  // namespace
bool run(const std::string& s) {
  std::lock_guard<std::mutex> g(mx);
  if (s.empty()) return false;
  next = s; working = true;
  if (!alive) alive = xTaskCreatePinnedToCore(task, "link", 6656, nullptr, 2, nullptr, 1) == pdPASS;
  if (!alive) { next.clear(); working = false; }
  return alive;
}
bool busy() { return working; }
int sending() { return pct; }
void loop() {
  std::shared_ptr<Job> j;
  { std::lock_guard<std::mutex> g(mx); j.swap(job); }
  int waiting = 0;
  if (!j || !j->state.compare_exchange_strong(waiting, 1)) return;
  j->f();
  j->state = 2;
}
}  // namespace notter::link
