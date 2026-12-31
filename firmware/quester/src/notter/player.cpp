#include "player.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <fcntl.h>
#include <freertos/stream_buffer.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include "../core/sound.h"
#include "../core/wav.h"
#include "../hal/i2s.h"
#include "../hal/storage.h"
namespace notter::player {
namespace {
constexpr size_t kN = 512;
std::atomic<bool> on{false}, quit{false};
std::atomic<uint32_t> played{0};
std::atomic<const char*> why{""};
std::atomic<int> vol{0};
int file = -1;
constexpr size_t kRing = 256 * 1024;  // 8 s
StreamBufferHandle_t ring = nullptr;
StaticStreamBuffer_t ringCtl;
uint8_t* ringMem = nullptr;
std::atomic<bool> isLive{false}, last{false};
std::atomic<int> loud{0};
uint32_t size = 0;
uint8_t levelOf(int v) { return v <= 0 ? 0 : (uint8_t)(110 + std::min(v, 100)); }  // with the gain below, the speaker distorts above this
int loudest(int16_t* b) {  // from pieces all over the recording
  int m = 1;
  for (int i = 0; i < 48 && !quit; i++) {
    const uint32_t at = wav::kHeader + ((uint32_t)((uint64_t)(size - wav::kHeader) * i / 48) & ~1u), n = std::min<uint32_t>(kN * 2, (size - at) & ~1u);
    if (!storage::readAt(file, at, b, n)) break;
    for (uint32_t j = 0; j < n / 2; j++) m = std::max(m, abs((int)b[j]));
  }
  return m;
}
void run() {
  int16_t mono[kN], both[kN * 2];
  codec::Wires i2s;
  if (!i2s.speaker()) { why = "Sound hardware is busy"; return; }
  const float gain = std::min(8.f, 26000.f / loudest(mono));
  int now = vol;
  if (!codec::speakerOn(levelOf(now))) why = "The speaker did not answer";
  else {
    pinMode(codec::kAmp, OUTPUT);
    digitalWrite(codec::kAmp, HIGH);
    for (uint32_t at = wav::kHeader; !quit && at + 1 < size;) {
      if (vol != now) { now = vol; codec::speakerLevel(levelOf(now)); }
      const uint32_t n = std::min<uint32_t>(sizeof mono, (size - at) & ~1u);
      if (!storage::readAt(file, at, mono, n)) { why = "The note could not be read"; break; }
      for (uint32_t i = 0; i < n / 2; i++) both[i * 2] = both[i * 2 + 1] = (int16_t)std::clamp(mono[i] * gain, -32000.f, 32000.f);
      if (!i2s.write(both, n * 2)) { why = "The speaker stopped"; break; }
      at += n; played += n / 2;
    }
    memset(both, 0, sizeof both);
    for (int i = 0; i < 4; i++) i2s.write(both, sizeof both);  // let the end be heard, and no click
    digitalWrite(codec::kAmp, LOW);
  }
  codec::speakerOff();
  i2s.end();
}
void runLive() {
  int16_t mono[kN], both[kN * 2];
  codec::Wires i2s;
  if (!i2s.speaker()) { why = "Sound hardware is busy"; return; }
  int now = vol;
  if (!codec::speakerOn(levelOf(now))) why = "The speaker did not answer";
  else {
    pinMode(codec::kAmp, OUTPUT);
    digitalWrite(codec::kAmp, HIGH);
    while (!quit) {
      if (vol != now) { now = vol; codec::speakerLevel(levelOf(now)); }
      size_t n = xStreamBufferReceive(ring, mono, sizeof mono, pdMS_TO_TICKS(15)) / 2;
      if (!n && last) break;
      if (!n) { n = kN / 2; memset(mono, 0, n * 2); }  // the next sentence is still being made
      int top = 0;
      for (size_t i = 0; i < n; i++) { both[i * 2] = both[i * 2 + 1] = mono[i]; top = std::max(top, abs((int)mono[i])); }
      loud = std::min(100, top / 240);
      if (!i2s.write(both, n * 4)) { why = "The speaker stopped"; break; }
      played += n;
    }
    memset(both, 0, sizeof both);
    for (int i = 0; i < 4 && !quit; i++) i2s.write(both, sizeof both);
    digitalWrite(codec::kAmp, LOW);
  }
  codec::speakerOff();
  loud = 0;
}
void task(void*) {
  if (isLive) runLive(); else { run(); close(file); file = -1; }
  sound::drop(sound::User::Player);
  on = false;
  vTaskDelete(nullptr);
}
}  // namespace
bool play(const std::string& path, int volume) {
  stop();
  why = "";
  if (!sound::take(sound::User::Player, stop)) { why = sound::user() == sound::User::Mic ? "Recording" : "Sound hardware is busy"; return false; }
  auto fail = [](const char* e) { if (file >= 0) close(file); file = -1; sound::drop(sound::User::Player); on = false; why = e; return false; };
  struct stat st;
  file = open(path.c_str(), O_RDONLY);
  if (file < 0 || fstat(file, &st) || st.st_size <= (long)wav::kHeader) return fail("The note could not be opened");
  size = st.st_size; vol = volume; played = 0; quit = false; isLive = false; on = true;
  return xTaskCreatePinnedToCore(task, "play", 6144, nullptr, 8, nullptr, 0) == pdPASS || fail("Out of memory");
}
bool openLive(int volume) {
  stop();
  if (on || !sound::take(sound::User::Player, stop)) { why = "Sound hardware is busy"; return false; }
  if (!ringMem) ringMem = (uint8_t*)heap_caps_malloc(kRing + 1, MALLOC_CAP_SPIRAM);
  if (ringMem) ring = xStreamBufferCreateStatic(kRing, 2, ringMem, &ringCtl);
  vol = volume; played = 0; quit = false; last = false; isLive = true; on = true;
  if (ringMem && xTaskCreatePinnedToCore(task, "play", 6144, nullptr, 8, nullptr, 0) == pdPASS) return true;
  sound::drop(sound::User::Player); on = isLive = false; why = "Out of memory";
  return false;
}
bool feed(const void* d, size_t n) { n &= ~(size_t)1; return live() && xStreamBufferSpacesAvailable(ring) >= n && xStreamBufferSend(ring, d, n, 0) == n; }
size_t room() { return live() ? xStreamBufferSpacesAvailable(ring) : kRing; }
void finish() { last = true; }
bool live() { return on && isLive; }
void freeLive() { if (live() || !ringMem) return; heap_caps_free(ringMem); ringMem = nullptr; ring = nullptr; }
int level() { return live() ? loud.load() : 0; }
void setVolume(int v) { vol = v; }
void stop() { quit = true; for (int i = 0; i < 300 && on; i++) delay(10); why = ""; }
bool playing() { return on; }
uint32_t seconds() { return played / wav::kRate; }
const char* error() { return why; }
}  // namespace notter::player
