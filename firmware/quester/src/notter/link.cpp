#include "link.h"
#include <Arduino.h>
#include <esp_random.h>
#include <lwip/sockets.h>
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
#include "air.h"
#include "mic.h"
#include "notes.h"
#include "player.h"
#include "recorder.h"
#include "secure.h"
#include "talk.h"
#include "tasks.h"
namespace notter::link {
namespace {
constexpr size_t kBlock = 8192;
std::atomic<bool> working{false};
std::atomic<int> pct{-1};
std::mutex mx;
std::string next, airKey;
int airSocket = -1;               // waiting to be served
std::atomic<bool> airing{false}, cut{false};
std::atomic<uint32_t> cableAt{0};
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

// Where a command came from, and where its answer goes.
struct Port {
  virtual ~Port() = default;
  virtual int read() = 0;                           // a byte, or -1 when there is none now
  virtual bool send(const void* d, size_t n) = 0;   // false once the laptop stops reading
  virtual bool fast(const void* d, size_t n) { return send(d, n); }  // parts of a note, between two flush()
  virtual void flush() = 0;
  virtual size_t block() const = 0;                 // of a list that is received
  virtual bool stop() const { return false; }
};
struct Cable : Port {
  int read() override { return Serial.read(); }
  bool send(const void* d, size_t n) override {
    auto* p = (const uint8_t*)d;
    uint32_t t = millis();
    while (n && millis() - t < 2000) { const size_t k = Serial.write(p, n); p += k; n -= k; if (k) t = millis(); else delay(1); }
    return !n;
  }
  // Arduino's driver sends one 64 byte packet per interrupt, about 44 KB/s. For notes, fill the USB hardware directly.
  // Only used between flush() and the next Serial call, so the two never write at the same time.
  bool fast(const void* d, size_t n) override {
    auto* p = (const uint8_t*)d;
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
  void flush() override { Serial.flush(); delay(2); }
  size_t block() const override { return 512; }
} cable;
struct Buffers { uint8_t in[secure::kHead + secure::kMost + secure::kTag], out[secure::kHead + secure::kMost + secure::kTag], text[1024]; };
class Air : public Port {
 public:
  Air(int s, Buffers& b) : s_(s), b_(b) {}
  bool hello(const std::string& key) {
    uint8_t h[20], mine[16];
    if (!all(h, 20, 4000) || memcmp(h, "NTR1", 4)) return false;
    esp_fill_random(mine, 16);
    k_.begin((const uint8_t*)key.data(), h + 4, mine, false);
    return put(mine, 16);
  }
  int read() override {
    if (at_ < have_) return b_.in[secure::kHead + at_++];
    const int k = dead_ ? 0 : recv(s_, b_.in, 1, MSG_DONTWAIT | MSG_PEEK);
    if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return -1;
    if (k <= 0) { dead_ = true; return -1; }
    at_ = have_ = 0;
    size_t n = 0;
    if (!all(b_.in, 2, 3000) || !(n = secure::Session::length(b_.in)) || n > secure::kMost || !all(b_.in + 2, n + secure::kTag, 5000) || !k_.open(b_.in)) { dead_ = true; return -1; }
    have_ = n;
    return b_.in[secure::kHead + at_++];
  }
  // Short answers are collected and sent as one record by flush().
  bool send(const void* p, size_t n) override {
    auto* b = (const uint8_t*)p;
    if (n + text_ <= sizeof b_.text) { memcpy(b_.text + text_, b, n); text_ += n; return !dead_; }
    flush();
    for (size_t k; n && !dead_; b += k, n -= k) { k = std::min(n, secure::kMost); record(b, k); }
    return !dead_;
  }
  void flush() override { const size_t n = text_; text_ = 0; if (n && !dead_) record(b_.text, n); }
  size_t block() const override { return 4096; }
  bool stop() const override { return dead_ || cut || mic::recording(); }
 private:
  bool all(uint8_t* d, size_t n, uint32_t ms) {
    for (const uint32_t t = millis(); n;) {
      const int k = recv(s_, d, n, MSG_DONTWAIT);
      if (k > 0) { d += k; n -= k; continue; }
      if (k == 0 || (errno != EAGAIN && errno != EWOULDBLOCK) || cut || millis() - t > ms) return false;
      delay(2);
    }
    return true;
  }
  bool put(const uint8_t* d, size_t n) {
    for (uint32_t t = millis(); n;) {
      const int k = ::send(s_, d, n, MSG_DONTWAIT);
      if (k > 0) { d += k; n -= k; t = millis(); continue; }
      if ((errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOMEM) || cut || millis() - t > 8000) return false;
      delay(2);
    }
    return true;
  }
  void record(const void* p, size_t n) { const size_t k = k_.seal(p, n, b_.out); if (!k || !put(b_.out, k)) dead_ = true; }
  int s_;
  Buffers& b_;
  secure::Session k_;
  size_t at_ = 0, have_ = 0, text_ = 0;
  bool dead_ = false;
};
Port* port = &cable;  // of the command that runs
bool send(const void* d, size_t n) { return port->send(d, n); }
void flush() { port->flush(); }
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
    gone = port->stop() || !port->fast(b.get(), k) || !port->fast(c, 4);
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
// Takes n bytes in blocks that are each answered with "+". Answers itself when something is wrong.
bool receive(std::string& s, size_t n, uint32_t crc) {
  s.assign(n, 0);
  say("+\n"); flush();
  uint32_t t = millis();
  for (size_t k = 0; k < n;) {
    const int c = port->read();
    if (c < 0) { if (port->stop() || millis() - t > 3000) { ok(false, "Timed out"); return false; } delay(1); continue; }
    s[k++] = (char)c; t = millis();
    if (k % port->block() == 0 || k == n) { say("+\n"); flush(); }
  }
  if (esp_rom_crc32_le(0, (const uint8_t*)s.data(), n) == crc) return true;
  ok(false, "Damaged");
  return false;
}
// "settasks <bytes> <crc32> <rev>", then the list
void setTasks(const char* a) {
  unsigned long n = 0, want = 0, rev = 0;
  std::string s;
  if (sscanf(a, "%lu %lu %lu", &n, &want, &rev) != 3 || n > 48000) return ok(false, "Bad request");
  if (receive(s, n, want)) ok(tasks::replace(s, want, rev), "Changed on the device");
}
// "say <id> <bytes> <crc32>", then speech, or "words" and text for the screen
void fromLaptop(const char* a, bool speech) {
  unsigned long id = 0, n = 0, want = 0;
  std::string s;
  if (sscanf(a, "%lu %lu %lu", &id, &n, &want) != 3 || n > (speech ? 32768 : 4000)) return ok(false, "Bad request");
  if (!receive(s, n, want)) return;
  if (!speech) talk::setWords(id, s);
  ok(!speech || talk::say(id, s.data(), n), "Interrupted");
}
void heard(const char* a) {  // like get
  size_t size = 0;
  const auto pcm = talk::audio(strtoul(a, nullptr, 10), size);
  if (!pcm) return ok(false, "No such question");
  say("FILE " + std::to_string(size) + "\n");
  flush();
  auto* p = (const uint8_t*)pcm.get();
  uint32_t crc = 0;
  for (size_t at = 0; at < size;) {
    const size_t k = std::min(kBlock, size - at);
    crc = esp_rom_crc32_le(crc, p + at, k);
    uint8_t c[4]; memcpy(c, &crc, 4);
    if (port->stop() || !port->fast(p + at, k) || !port->fast(c, 4)) return flush();
    at += k;
    delay(1);
  }
  flush();
  say("\n");
  ok(true);
}
std::string quoted(const std::string& s) { std::string o = "\""; for (unsigned char c : s) { if (c == '"' || c == '\\') o += '\\'; if (c >= 32) o += (char)c; } return o + "\""; }
void info() {
  talk::seen();
  std::string net, known, state;
  if (!onMain([&] { known = settings.networks.empty() ? "" : settings.networks[0].first; if (air::paired()) net = air::network(); state = air::state(); })) return ok(false, "Busy");
  const auto p = board::readPower();
  const auto s = mic::stats();
  const bool card = storage::sdReady();
  char b[700];
  // "host" tells the Mac app that this is not a Notter device: it must not offer its own firmware.
  snprintf(b, sizeof b, "{\"app\":\"notter\",\"host\":\"quester\",\"protocol\":3,\"fw\":\"%s\",\"board\":\"1.75\",\"id\":\"%012llx\",\"battery\":%d,\"charging\":%d,\"time\":%lld,\"tz\":%d,\"card\":%d,\"free\":%llu,\"recording\":%d,\"waiting\":%d,"
                        "\"tasks\":{\"changed\":%d,\"crc\":%lu},\"talk\":%d,\"near\":%d,\"volume\":%d,\"last\":{\"samples\":%lu,\"dropped\":%lu,\"clipped\":%lu,\"ms\":%lu,\"peak\":%d,\"ring\":%lu,\"error\":\"%s\"},",
           ota::version(), ESP.getEfuseMac(), p.percent, (int)p.charging, (long long)time(nullptr), settings.tzMin, (int)card, storage::freeBytes(card ? storage::Where::Sd : storage::Where::Internal), (int)mic::saving(), notes::waiting(),
           tasks::changed(), (unsigned long)tasks::crc(), (int)talk::busy(), (int)talk::on(), (int)settings.noteVolume, (unsigned long)s.samples, (unsigned long)s.dropped, (unsigned long)s.clipped, (unsigned long)s.ms, s.peak, (unsigned long)s.ringPeak, mic::error());
  say(b);
  // known: a network Quester can already join, so that nobody has to type it again.
  say("\"wifi\":{\"name\":" + quoted(net) + ",\"state\":\"" + state + "\",\"known\":" + quoted(known) + "}}\n");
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
bool hex(const std::string& h, std::string& o) {
  o.clear();
  if (h == "-") return true;  // empty
  if (h.size() % 2 || h.find_first_not_of("0123456789abcdef") != std::string::npos) return false;
  for (size_t i = 0; i < h.size(); i += 2) o += (char)strtol(h.substr(i, 2).c_str(), nullptr, 16);
  return true;
}
// "wifi <name> <password> <key>", each in hex, or "wifi off". Only over the cable: whoever holds the device decides who may read it.
void wifi(const std::string& a) {
  if (port != &cable) return ok(false, "Only over the cable");
  if (a == "off") return ok(onMain([] { air::unpair(); }), "Busy");
  char n[70] = {}, p[132] = {}, k[70] = {};
  std::string name, pass, key;
  if (sscanf(a.c_str(), "%69s %131s %69s", n, p, k) != 3 || !hex(n, name) || !hex(p, pass) || !hex(k, key) || name.empty() || name.size() > 32 || pass.size() > 64 || key.size() != 32) return ok(false, "Bad request");
  ok(onMain([&] { air::pair(name, pass, key); }), "Busy");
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
  else if (c == "wifi") wifi(arg);
  else if (c == "volume") {
    const int v = atoi(a);
    if (v < 10 || v > 100) return ok(false, "Bad volume");
    ok(onMain([=] { settings.noteVolume = (uint8_t)v; settings.save(); player::setVolume(v); }), "Busy");
  }
  else if (c == "talk") { say(talk::json()); ok(true); }
  else if (c == "heard") heard(a);
  else if (c == "say" || c == "words") fromLaptop(a, c == "say");
  else if (c == "tell") { const size_t p = arg.find(' '); talk::tell(strtoul(a, nullptr, 10), p == std::string::npos ? "" : arg.substr(p + 1)); ok(true); }
  else if (c == "end") { talk::end(strtoul(a, nullptr, 10)); ok(true); }
  else if (c == "voice") ok(talk::voice(arg), "No such voice");
  else ok(false, "Quester cannot do that yet");
}
void overAir(int s, const std::string& key) {
  const int yes = 1;
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes);
  if (auto* b = (Buffers*)heap_caps_malloc(sizeof(Buffers), MALLOC_CAP_SPIRAM)) {
    Air a(s, *b);
    if (a.hello(key)) {
      port = &a;
      std::string line;
      for (uint32_t t = millis(); !a.stop() && millis() - t < 15000;) {
        const int c = a.read();
        if (c < 0) { delay(3); continue; }
        t = millis();
        if (c == '\r') continue;
        if (c != '\n') { if (line.size() < 500) line += (char)c; continue; }
        if (!line.empty()) command(line);
        a.flush();
        line.clear();
        t = millis();
      }
      port = &cable;
    }
    heap_caps_free(b);
  }
  close(s);
}
void task(void*) {
  uint32_t last = millis();
  for (;;) {
    std::string s, key;
    int c = -1;
    {
      std::lock_guard<std::mutex> g(mx);
      s.swap(next);
      if (s.empty()) { std::swap(c, airSocket); key.swap(airKey); cut = false; }
      if (s.empty() && c < 0 && millis() - last > 10000) { alive = false; break; }
    }
    if (c >= 0) { overAir(c, key); airing = false; }
    else if (!s.empty()) { command(s); flush(); working = false; }
    else { delay(3); continue; }
    last = millis();
  }
  vTaskDelete(nullptr);
}
bool start() { if (!alive) alive = xTaskCreatePinnedToCore(task, "link", 7168, nullptr, 2, nullptr, 1) == pdPASS; return alive; }  // with mx held
}  // namespace
bool run(const std::string& s) {
  std::lock_guard<std::mutex> g(mx);
  if (s.empty()) return false;
  next = s; working = true; cut = true; cableAt = millis() | 1;
  if (!start()) { next.clear(); working = false; }
  return alive;
}
bool busy() { return working; }
bool serve(int s, const std::string& key) {
  std::lock_guard<std::mutex> g(mx);
  if (working || airing || !start()) return false;
  airSocket = s; airKey = key; airing = true;
  return true;
}
bool serving() { return airing; }
void hangUp() { if (airing) cut = true; }
bool cabled() { return cableAt && millis() - cableAt < 10000; }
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
