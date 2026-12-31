#include "console.h"
#include <esp_rom_crc.h>
#include <esp_task_wdt.h>
#include <esp_core_dump.h>
#include <unistd.h>
#include <vector>
#include "api.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <lvgl.h>
#include "../hal/audio.h"
#include "../hal/board.h"
#include "../hal/compass.h"
#include "../hal/gps.h"
#include "../hal/storage.h"
#include "../notter/face.h"
#include "../notter/link.h"
#include "../notter/mic.h"
#include "../notter/notes.h"
#include "../notter/player.h"
#include "../notter/recorder.h"
#include "download.h"
#include "guide.h"
#include "maps.h"
#include "mapview.h"
#include "net.h"
#include "ota.h"
#include "places.h"
#include "recorder.h"
#include "settings.h"
#include "theme.h"
#include "ui.h"

namespace console {
// Incoming file: 8 KB blocks, each followed by its CRC32 and answered with ACK or NAK.
struct Rx { FILE* f = nullptr; std::string part, final; uint32_t left = 0, size = 0, at = 0; size_t have = 0; std::vector<uint8_t> b; bool on = false, fw = false; } static rx;
static constexpr size_t kBlock = 8192;
static void go(uint32_t size, bool fw) {
  rx.left = rx.size = size; rx.have = 0; rx.at = millis(); rx.b.resize(kBlock + 4); rx.fw = fw; rx.on = true;
  Serial.println("GO");
}
static void put(char* a) {
  unsigned size = 0; int sd = 0, n = 0;
  sscanf(a, "%u %d %n", &size, &sd, &n);
  std::string e = n ? api::incoming(a + n, size, sd, rx.part, rx.final) : "Bad request";
  if (e.empty() && !(rx.f = fopen(rx.part.c_str(), "wb"))) e = "Cannot write to storage";
  if (!e.empty()) { Serial.printf("ERR %s\n", e.c_str()); return; }
  go(size, false);
}
static void update(uint32_t size) {
  std::string e = ota::begin(size);
  if (!e.empty()) { Serial.printf("ERR %s\n", e.c_str()); return; }
  go(size, true);
}
static void drop(const char* why) {
  if (rx.fw) ota::cancel(); else { fclose(rx.f); unlink(rx.part.c_str()); }
  rx.f = nullptr; rx.on = false;
  Serial.printf("ERR %s\n", why);
}
static void receive() {
  size_t want = std::min<size_t>(rx.left, kBlock) + 4;
  // Stay with the transfer until the block is complete; the screen gets its turn between blocks.
  for (uint32_t t = millis(); rx.have < want && millis() - t < 50;) {
    int k = Serial.available();
    if (k > 0) { rx.have += Serial.read(&rx.b[rx.have], std::min<size_t>(k, want - rx.have)); rx.at = millis(); }
    else delayMicroseconds(100);
  }
  if (rx.have < want && millis() - rx.at > 6000) return drop("Transfer timed out");
  if (rx.have < want) return;
  uint32_t crc;
  size_t n = want - 4;
  memcpy(&crc, &rx.b[n], 4);
  rx.have = 0;
  if (crc != esp_rom_crc32_le(0, rx.b.data(), n)) { Serial.println("NAK"); return; }
  if (rx.fw) { std::string e = ota::write(rx.b.data(), n); if (!e.empty()) return drop(e.c_str()); }
  else if (!storage::writeAll(fileno(rx.f), rx.b.data(), n)) return drop("Storage write failed");
  rx.left -= n;
  if (rx.left) { Serial.println("ACK"); return; }
  rx.on = false;
  if (rx.fw) { std::string e = ota::finish(); Serial.println(e.empty() ? "OK" : ("ERR " + e).c_str()); return; }
  bool ok = !fclose(rx.f);
  rx.f = nullptr;
  Serial.println(ok && api::commit(rx.part, rx.final) ? "OK" : "ERR Could not save the file");
}
static bool sendAll(const uint8_t* p, size_t n) {  // false once the laptop stops reading
  uint32_t t = millis();
  while (n && millis() - t < 2000) { size_t k = Serial.write(p, n); p += k; n -= k; if (k) t = millis(); else delay(1); }
  esp_task_wdt_reset();
  return !n;
}
static void get(const char* path) {
  FILE* f = api::known(path, true) ? fopen(path, "rb") : nullptr;
  if (!f) { Serial.println("ERR No such trail"); return; }
  fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
  Serial.printf("FILE %ld\n", n);
  std::vector<uint8_t> b(4096);
  uint32_t crc = 0; size_t k;
  while ((k = fread(b.data(), 1, b.size(), f)) > 0) { crc = esp_rom_crc32_le(crc, b.data(), k); if (!sendAll(b.data(), k)) { fclose(f); return; } }
  fclose(f);
  Serial.printf("\nCRC %08lx\n", (unsigned long)crc);
}
static void shot() {
  ui::wake();
  lv_draw_buf_t* b = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB565);
  if (!b) { Serial.println("ERR snapshot"); return; }
  Serial.printf("SHOT %u %u\n", (unsigned)b->header.w, (unsigned)b->header.h);
  for (uint32_t y = 0; y < b->header.h; y++) {
    const uint8_t* p = b->data + y * b->header.stride;
    if (!sendAll(p, b->header.w * 2)) break;
  }
  lv_draw_buf_destroy(b);
  Serial.println("\nEND");
}
static void run(char* l) {
  char c[16] = {}, a[240] = {};
  double x = 0, y = 0;
  sscanf(l, "%15s %239[^\n]", c, a);
  sscanf(a, "%lf %lf", &x, &y);
  if (!strcmp(c, "shot")) return shot();
  if (!strcmp(c, "put")) return put(a);
  if (!strcmp(c, "update")) return update(strtoul(a, nullptr, 10));
  if (!strcmp(c, "get")) { get(a); Serial.println("OK"); return; }
  if (!strcmp(c, "info")) Serial.println(api::status().c_str());
  else if (!strcmp(c, "files")) Serial.println(api::files().c_str());
  else if (!strcmp(c, "networks")) Serial.println(api::networks().c_str());
  else if (!strcmp(c, "rm")) { if (!api::removeFile(a)) { Serial.println("ERR Could not delete that file"); return; } }
  else if (!strcmp(c, "clock")) { long t = 0; int z = 0; sscanf(a, "%ld %d", &t, &z); api::setClock(t, z); }
  else
  if (!strcmp(c, "page")) ui::go(a);
  else if (!strcmp(c, "center")) { mapview::setFollow(false); mapview::setCenter(x, y); }
  else if (!strcmp(c, "swipe")) { int p[5] = {}; sscanf(a, "%d %d %d %d %d", p, p + 1, p + 2, p + 3, p + 4); ui::testSwipe(p[0], p[1], p[2], p[3], p[4]); }
  else if (!strcmp(c, "boot")) ui::testBoot((int)x);
  else if (!strcmp(c, "audio")) {
    namespace nt = notter;
    if (!strcmp(a, "rec")) Serial.println(nt::recorder::start() ? "started" : "refused");
    else if (!strcmp(a, "play")) { auto v = nt::notes::kept(1); Serial.println(!v.empty() && nt::recorder::play(nt::notes::path(v[0].name)) ? "started" : "refused"); }
    else if (!strcmp(a, "sos")) Serial.println(audio::signal() ? "started" : "refused");
    else if (!strcmp(a, "list")) for (auto& n : nt::notes::kept(20)) Serial.printf("note %s %lu\n", nt::notes::path(n.name).c_str(), (unsigned long)n.size);
    else if (!strncmp(a, "peep", 4)) { Serial.println(audio::peep(a[4] ? atoi(a + 4) : settings.theme, settings.peepVolume)); delay(1100); } else if (!strcmp(a, "stop")) { audio::stop(); nt::player::stop(); nt::recorder::stop(); }
    auto k = nt::mic::stats();
    Serial.printf("audio state=%d recording=%d saving=%d playing=%d level=%d error=%s%s\n", (int)audio::state(), nt::mic::recording(), nt::mic::saving(), nt::player::playing(), nt::mic::level(), audio::error(), nt::recorder::problem());
    Serial.printf("last samples=%lu ms=%lu dropped=%lu clipped=%lu ring=%lu peak=%d\n", (unsigned long)k.samples, (unsigned long)k.ms, (unsigned long)k.dropped, (unsigned long)k.clipped, (unsigned long)k.ringPeak, k.peak);
    char d[300]; audio::dump(d, sizeof d); Serial.println(d);
  }
  else if (!strcmp(c, "code")) Serial.printf("code %lu\n", (unsigned long)settings.pin);  // the cable is trusted; the same code is on the Laptop link page
  else if (!strcmp(c, "gpsprobe")) gps::probe();
  else if (!strcmp(c, "zoom")) mapview::setZoom((int)x);
  else if (!strcmp(c, "follow")) mapview::setFollow(true);
  else if (!strcmp(c, "sim")) { float al = 0, sp = 0, co = 0; sscanf(a, "%*f %*f %f %f %f", &al, &sp, &co); gps::simulate(x, y, al, sp, co); }
  else if (!strcmp(c, "rec")) { if (!strcmp(a, "start")) Serial.println(recorder::start() ? "started" : "refused"); else Serial.println(recorder::finish().c_str()); }
  else if (!strcmp(c, "wifi")) { char* t = strchr(a, '\t'); if (t) *t++ = 0; net::connect(a, t ? t : ""); }
  else if (!strcmp(c, "battery")) theme::testBattery((int)x);
  else if (!strcmp(c, "layers")) { int h = 0, k = 1, r = 1; sscanf(a, "%d %d %d", &h, &k, &r); ui::setLayers(h, k, r); }
  else if (!strcmp(c, "speed")) {  // raw SD card speed
    std::string p = "/sd/speed.tmp";
    std::vector<uint8_t> v(65536, 0x5A);
    FILE* f = fopen(p.c_str(), "wb");
    uint32_t t = millis();
    bool ok = f;
    for (int i = 0; ok && i < 16; i++) ok = storage::writeAll(fileno(f), v.data(), v.size());
    if (f) fclose(f);
    uint32_t w = millis() - t;
    t = millis();
    f = fopen(p.c_str(), "rb");
    for (int i = 0; ok && i < 16; i++) ok = storage::readAt(fileno(f), i * 65536ull, v.data(), v.size());
    if (f) fclose(f);
    Serial.printf("speed ok=%d write=%lu KB/s read=%lu KB/s\n", ok, 1024000ul / std::max<uint32_t>(w, 1), 1024000ul / std::max<uint32_t>(millis() - t, 1));
    unlink(p.c_str());
  }
  else if (!strcmp(c, "goto")) { auto v = guide::results(); if (x < 0) guide::stop(); else if ((size_t)x < v.size()) { auto& p = v[(size_t)x]; guide::target = {true, p.name, {p.lat, p.lon}}; guide::go((route::Mode)settings.travel); } }
  else if (!strcmp(c, "crash")) {  // what the last crash left behind
    auto* s = (esp_core_dump_summary_t*)calloc(1, sizeof(esp_core_dump_summary_t));
    char why[160] = "";
    if (s && esp_core_dump_get_summary(s) == ESP_OK) {
      esp_core_dump_get_panic_reason(why, sizeof why);
      Serial.printf("crash task=%s pc=%08lx app=%.16s why=%s\nbacktrace", s->exc_task, (unsigned long)s->exc_pc, (const char*)s->app_elf_sha256, why);
      for (uint32_t i = 0; i < s->exc_bt_info.depth && i < 16; i++) Serial.printf(" %08lx", (unsigned long)s->exc_bt_info.bt[i]);
      Serial.println();
    } else Serial.println("crash none");
    free(s);
    Serial.printf("last restart reason %d, largest psram block %u\n", (int)esp_reset_reason(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
  }
  else if (!strcmp(c, "hog")) {  // test: leave only this many KB of PSRAM free, 0 gives it back
    static std::vector<void*> held;
    for (void* p : held) free(p);
    held.clear();
    while (x > 0 && heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > x * 1024 + 65536) { void* p = heap_caps_malloc(65536, MALLOC_CAP_SPIRAM); if (!p) break; held.push_back(p); }
  }
  else if (!strcmp(c, "charge")) { uint8_t n = x > 1 ? 2 : x > 0 ? 1 : 0; if (board::setCharge(n)) { settings.charge = n; settings.save(); } else Serial.println("charge speed not set"); }
  else if (!strcmp(c, "saver")) ui::setSaver(x > 0);
  else if (!strcmp(c, "i2c")) {  // which chips answer
    for (int i = 8; i < 0x78; i++) {
      if ((i == 0x28 || i == 0x29) && compass::state().present) { if (i == 0x28) Serial.print("compass "); continue; }  // an empty call upsets its program for some seconds
      board::lockBus(); bool ok = i2c_master_probe(board::i2c(), i, 20) == ESP_OK; board::unlockBus(); if (ok) Serial.printf("%02x ", i); }
    Serial.println();
  } else if (!strcmp(c, "compass")) {
    if (*a) compass::simulate((float)x);
    if (y > 0) { Serial.println("OK"); return; }
    auto s = compass::state();
    for (int i : {0x00, 0x01, 0x02, 0x03, 0x36, 0x38, 0x39, 0x3A, 0x3B, 0x3D, 0x3E, 0x3F, 0x41, 0x42}) Serial.printf("%02X=%02X ", i, compass::reg(i) & 255);
    Serial.printf("\ncompass status=%d error=%d crystal=%d present=%d valid=%d magnetic=%.1f sys=%d gyro=%d acc=%d mag=%d\n", s.status, s.error, s.crystal, s.present, s.valid, s.magnetic, s.sys, s.gyro, s.acc, s.mag);
  }
  else if (!strcmp(c, "travel")) settings.travel = (uint8_t)std::min(std::max((int)x, 0), 4);
  else if (!strcmp(c, "from") || !strcmp(c, "to")) { double p = 0, q = 0; auto& e = c[0] == 'f' ? guide::start : guide::target; e = {}; if (sscanf(a, "%lf %lf", &p, &q) == 2) e = {true, c[0] == 'f' ? "Test start" : "Test target", {p, q}}; }
  else if (!strcmp(c, "route")) guide::go((route::Mode)settings.travel);
  else if (!strcmp(c, "guide")) {
    auto v = guide::results(); auto i = guide::info();
    for (size_t k = 0; k < v.size(); k++) Serial.printf("place %u %.0fm %s %s [%s] %.6f %.6f\n", (unsigned)k, v[k].dist, nearby::direction(v[k].bearing), v[k].name.c_str(), v[k].what.c_str(), v[k].lat, v[k].lon);
    for (size_t k = 0; k < guide::steps().size() && k < 40; k++) Serial.printf("step %s%u %.0f %s\n", k == guide::nextStep() ? "*" : "", (unsigned)k, guide::steps()[k].at, guide::steps()[k].text.c_str());
    Serial.printf("way %s %.0fs up=%.0f next=%.0fm %s | %s\n", route::key(i.mode), i.seconds, i.up, i.stepIn, i.step.c_str(), i.note.c_str());
    Serial.printf("guide searching=%d routing=%d active=%d mapped=%d arrived=%d left=%.0f off=%.0f stack=%lu\n", guide::searching(), guide::routing(), i.active, i.mapped, i.arrived, i.left, i.offPath, (unsigned long)guide::spareStack());
  }
  else if (!strcmp(c, "theme")) ui::setTheme((int)x);
  else if (!strcmp(c, "rim")) ui::setRim(x > 0, (int)y);
  else if (!strcmp(c, "turn")) { if (*a) settings.turnMap = x > 0; uint32_t rm, sm; ui::refresh(rm, sm); Serial.printf("refresh=%lums send=%lums turn on=%d up=%.0f compose=%lums turns=%lu\n", (unsigned long)rm, (unsigned long)sm, settings.turnMap, mapview::turn(), (unsigned long)mapview::perf().turnMs, (unsigned long)mapview::perf().turns); }
  else if (!strcmp(c, "volume")) {
    if (*a) { settings.peepVolume = (uint8_t)std::clamp((int)x, 0, 100); settings.noteVolume = (uint8_t)std::clamp((int)y, 0, 100); settings.save(); }
    Serial.printf("volume charging=%d notes=%d\n", settings.peepVolume, settings.noteVolume);
  }
  else if (!strcmp(c, "places")) {
    if (!strncmp(a, "save", 4)) ui::savePlace();
    else if (int n = 0; sscanf(a, "rm %d", &n) == 1) Serial.println(places::remove(n));
    else if (int n = 0, k = 0; sscanf(a, "name %d %n", &n, &k) == 1 && k) Serial.println(places::rename(n, a + k));
    for (auto& p : places::all()) Serial.printf("place %.6f %.6f %lu %s\n", p.lat, p.lon, (unsigned long)p.at, p.name.c_str());
  }
  else if (!strcmp(c, "night")) { settings.night = x > 0; mapview::reloadStyle(); }
  else if (!strcmp(c, "plan")) {
    float r = 5; int z = 14, sd = 0; char n[30] = "Test";
    sscanf(a, "%*f %*f %f %d %d %29s", &r, &z, &sd, n);
    download::Request q; q.name = n; q.area = download::around(x, y, r); q.maxZoom = z; q.where = sd ? storage::Where::Sd : storage::Where::Internal;
    Serial.println(download::plan(q) ? "planning" : "busy");
  } else if (!strcmp(c, "start")) Serial.println(download::start() ? "started" : "not ready");
  else if (!strcmp(c, "clear")) { download::reset(); mapview::reloadStyle(); }
  else if (!strcmp(c, "scan")) net::scan();
  else if (!strcmp(c, "power")) {  // why the battery does or does not charge; only reads
    auto r = [](uint8_t reg) { uint8_t v = 0; return board::powerReg(reg, v) ? (int)v : -1; };
    int s1 = r(0x00), s2 = r(0x01), en = r(0x18), ts = r(0x50);
    if (s1 < 0 || s2 < 0) Serial.println("power chip does not answer");
    else {
      static const char* st[8] = {"trickle", "pre-charge", "constant current", "constant voltage", "done", "not charging", "?", "?"};
      auto adc = [&](uint8_t hi, int mask) { int h = r(hi), l = r(hi + 1); return h < 0 || l < 0 ? -1 : (h & mask) << 8 | l; };
      Serial.printf("usb=%d battery=%d charger=%s enabled=%d detect=%d inputlow=%d hot=%d\n", s1 >> 5 & 1, s1 >> 3 & 1, st[s2 & 7], en >> 1 & 1, r(0x68) & 1, s2 >> 3 & 1, s1 >> 1 & 1);
      Serial.printf("vbat=%dmV vbus=%dmV vsys=%dmV ts=%.1fmV tsblocks=%d percent=%d\n", adc(0x34, 0x3F), adc(0x38, 0x3F), adc(0x3A, 0x3F), adc(0x36, 0x3F) * 0.5f, !(ts & 0x10), r(0xA4));
      for (int i : {0x00, 0x01, 0x16, 0x18, 0x20, 0x21, 0x30, 0x48, 0x49, 0x4A, 0x50, 0x54, 0x55, 0x61, 0x62, 0x63, 0x64, 0x67, 0x68}) Serial.printf("%02X=%02X ", i, r(i) & 255);
      Serial.println();
    }
  }
  else if (!strcmp(c, "pace")) { uint32_t n, ms, all, sent; notter::face::pace(n, ms); ui::refresh(all, sent); Serial.printf("pace pictures=%lu at=%lu compute=%lu refresh=%lu send=%lu theme=%d\n", (unsigned long)n, millis(), (unsigned long)ms, (unsigned long)all, (unsigned long)sent, settings.theme); }
  else if (!strcmp(c, "stacks")) {  // least stack each task ever had left, and what sound and Wi-Fi can still get
    const UBaseType_t n = uxTaskGetNumberOfTasks() + 4;
    std::vector<TaskStatus_t> v(n);
    const UBaseType_t k = uxTaskGetSystemState(v.data(), n, nullptr);
    for (UBaseType_t i = 0; i < k; i++) Serial.printf("stack %s %lu\n", v[i].pcTaskName, (unsigned long)v[i].usStackHighWaterMark);
    Serial.printf("dma free=%u min=%u largest=%u\n", heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL), heap_caps_get_minimum_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  }
  else if (!strcmp(c, "stat")) {
    auto f = gps::last(); auto h = gps::health(); auto p = download::progress(); auto m = mapview::perf(); auto w = board::readPower();
    { auto h = gps::health(); Serial.printf("gpsbus len=%lu wakes=%lu/%lu resets=%lu wait=%lu fail ask=%lu len=%lu req=%lu read=%lu\n", (unsigned long)h.lastLen, (unsigned long)h.wakesOk, (unsigned long)h.wakes, (unsigned long)h.resets, (unsigned long)h.maxWait, (unsigned long)h.stage[0], (unsigned long)h.stage[1], (unsigned long)h.stage[2], (unsigned long)h.stage[3]); }
    Serial.printf("up=%lus heap=%u min=%u largest=%u psram=%u\n", millis() / 1000, heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                  heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    Serial.printf("gps valid=%d mode=%d used=%d view=%d %.6f,%.6f alt=%.1f hdop=%.1f utc=%lu sent=%lu bad=%lu bytes=%lu i2cerr=%lu age=%lums\n", f.valid, f.mode, f.used, f.inView, f.lat, f.lon, f.alt,
                  f.hdop, f.utc, h.sentences, h.badChecksums, h.bytes, h.i2cErrors, h.ageMs);
    Serial.printf("sd=%d unreadable=%d sdfree=%llu/%llu int=%llu/%llu maps=%u\n", storage::sdReady(), storage::sdPresentUnreadable(), storage::freeBytes(storage::Where::Sd), storage::total(storage::Where::Sd),
                  storage::freeBytes(storage::Where::Internal), storage::total(storage::Where::Internal), (unsigned)maps.list().size());
    Serial.printf("wifi=%d ip=%s saved=%u aps=%u time=%lu\n", (int)net::state(), net::ip().c_str(), (unsigned)settings.networks.size(), (unsigned)net::results().size(), (uint32_t)time(nullptr));
    Serial.printf("job phase=%d %llu/%llu %.0fKB/s tiles=%lu err=%s\n", (int)p.phase, p.done, p.total, p.kbps, p.tiles, p.error.c_str());
    Serial.printf("tiles=%lu last=%lums avg=%lums zoom=%d battery=%d usb=%d chg=%d screen=%d saver=%d mhz=%lu\n", m.tiles, m.lastMs, m.avgMs, mapview::zoom(), w.percent, w.usb, w.charging, ui::awake(), settings.saver, (unsigned long)getCpuFrequencyMhz());
  } else { Serial.println("ERR unknown"); return; }
  Serial.println("OK");
}
int receiving() { return rx.on ? (int)(100 - (uint64_t)rx.left * 100 / std::max<uint32_t>(rx.size, 1)) : -1; }
void loop() {
  static char b[512];
  if (rx.on) return receive();
  notter::link::loop();
  if (notter::link::busy()) return;  // the port belongs to a command from the Notter app
  static int n = 0;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      b[n] = 0;
      const bool any = n; n = 0;
      if (!strncmp(b, "notter ", 7)) { if (notter::link::run(b + 7)) return; Serial.println("ERR Out of memory"); }
      else if (any) run(b);
      if (rx.on) return;
    }
    else if (n < (int)sizeof b - 1) b[n++] = c;
  }
}
}  // namespace console
