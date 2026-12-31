#include "mic.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <fcntl.h>
#include <freertos/stream_buffer.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include "../core/sound.h"
#include "../core/wav.h"
#include "../hal/i2s.h"
#include "../hal/storage.h"
#include "ear.h"
#include "notes.h"
namespace notter::mic {
namespace {
constexpr size_t kRing = 256 * 1024, kChunk = 8192;  // 8 s: longer than any pause of a slow card
std::atomic<bool> on{false}, quit{false}, micDone{true};
std::atomic<uint32_t> samples{0}, dropped{0}, clipped{0}, ringPeak{0}, tookMs{0};
std::atomic<int> lvl{0}, peak{0};
std::atomic<const char*> why{""};
std::string part, final;
uint64_t limit = 0;
StreamBufferHandle_t ring = nullptr;
StaticStreamBuffer_t ringCtl;
uint8_t *store = nullptr, *chunk = nullptr;
int16_t* mem = nullptr;  // set while listening for the assistant
size_t memMost = 0;
std::atomic<size_t> memHave{0};
std::atomic<bool> hearing{false}, voiced{false}, over{false};

void capture() {
  constexpr size_t kN = 256;
  int16_t mono[kN];
  codec::Wires i2s;
  if (!i2s.mic()) { why = "Sound hardware is busy"; return; }
  if (!codec::micOn()) { why = "The microphone did not answer"; quit = true; }
  for (int i = 0; i < 12 && !quit; i++) i2s.read(mono, sizeof mono);  // settling noise
  const uint32_t t0 = millis();
  Ear ear;
  while (!quit) {
    const size_t n = i2s.read(mono, sizeof mono) / 2;
    if (!n) { why = "The microphone stopped"; break; }
    int m = 0;
    for (size_t i = 0; i < n; i++) { const int a = abs((int)mono[i]); m = std::max(m, a); if (a > 32000) clipped++; }
    lvl = codec::loudness(m);
    if (m > peak) peak = m;
    if (mem) {
      const size_t k = std::min(n, memMost - memHave);
      memcpy(mem + memHave, mono, k * 2); memHave += k;
      const bool done = ear.done(mono, n);
      voiced = ear.spoke;
      if (done || memHave >= memMost) { over = true; break; }
      continue;
    }
    // Whole blocks or nothing, so samples never get out of step.
    if (xStreamBufferSpacesAvailable(ring) >= n * 2) xStreamBufferSend(ring, mono, n * 2, 0); else dropped += n;
    samples += n;
    ringPeak = std::max<uint32_t>(ringPeak, xStreamBufferBytesAvailable(ring));
    tookMs = millis() - t0;
  }
  codec::micOff();
  i2s.end();
}
void micTask(void*) {
  capture();
  lvl = 0;
  sound::drop(sound::User::Mic);
  micDone = true;
  hearing = false;
  vTaskDelete(nullptr);
}
void save() {
  const int f = open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0664);
  uint8_t h[wav::kHeader];
  uint32_t bytes = 0, flushed = 0;
  size_t have = 0;
  auto sync = [&] {
    wav::header(h, bytes);
    const bool k = lseek(f, 0, SEEK_SET) == 0 && storage::writeAll(f, h, sizeof h);
    return lseek(f, 0, SEEK_END) >= 0 && fsync(f) == 0 && k;
  };
  bool ok = f >= 0 && sync();
  if (!ok) { why = "The file could not be saved"; quit = true; }
  while (ok) {
    have += xStreamBufferReceive(ring, chunk + have, kChunk - have, pdMS_TO_TICKS(100));
    const bool last = micDone && xStreamBufferIsEmpty(ring);
    if (have == kChunk || (last && have)) {
      if (!storage::writeAll(f, chunk, have)) { why = "Storage is full"; quit = true; break; }
      bytes += have; have = 0;
      if (bytes - flushed > wav::kRate * 2 * 5) { flushed = bytes; sync(); }  // at most 5 s are lost with a flat battery
      if (bytes + kRing > limit) { why = "Storage is full"; quit = true; }
    }
    if (last) break;
  }
  while (!micDone) delay(5);
  bool closed = false;
  if (f >= 0) { closed = sync(); closed = close(f) == 0 && closed; }
  if (bytes < wav::kRate) unlink(part.c_str());  // under half a second
  else if (rename(part.c_str(), final.c_str()) || !closed) why = "The file could not be saved";
  notes::changed();
}
void fileTask(void*) { save(); on = false; vTaskDelete(nullptr); }
// For the SOS signal, which cannot wait for the card: the microphone stops now, the file is finished behind it.
void cut() { quit = true; for (int i = 0; i < 300 && !micDone; i++) delay(10); }
}  // namespace

bool start(const std::string& p, const std::string& f, uint64_t max) {
  if (on) { why = "Still saving the last note"; return false; }
  stopListening();
  why = ""; mem = nullptr;
  if (!store) store = (uint8_t*)heap_caps_malloc(kRing + 1, MALLOC_CAP_SPIRAM);
  if (!chunk) chunk = (uint8_t*)heap_caps_malloc(kChunk, MALLOC_CAP_SPIRAM);  // storage::writeAll() has the internal buffer the card needs
  if (!store || !chunk) { why = "Out of memory"; return false; }
  if (!ring) ring = xStreamBufferCreateStatic(kRing, 1, store, &ringCtl);
  if (!sound::take(sound::User::Mic, cut)) { why = sound::user() == sound::User::Signal ? "The SOS signal is on" : "Sound hardware is busy"; return false; }
  xStreamBufferReset(ring);
  part = p; final = f; limit = std::min<uint64_t>(max, 0x7FFFFFFF);
  samples = dropped = clipped = ringPeak = tookMs = 0; peak = 0;
  quit = false; micDone = false; on = true;
  if (xTaskCreatePinnedToCore(fileTask, "file", 5120, nullptr, 3, nullptr, 0) != pdPASS) { on = false; micDone = true; sound::drop(sound::User::Mic); why = "Out of memory"; return false; }
  if (xTaskCreatePinnedToCore(micTask, "mic", 4096, nullptr, 10, nullptr, 0) != pdPASS) { why = "Out of memory"; quit = true; sound::drop(sound::User::Mic); micDone = true; return false; }
  return true;
}
void stop() { quit = true; for (int i = 0; i < 1500 && on; i++) delay(10); }
bool listen(int16_t* to, size_t n) {
  if (on || hearing) return false;
  if (!sound::take(sound::User::Mic, cut)) { why = sound::user() == sound::User::Signal ? "The SOS signal is on" : "Sound hardware is busy"; return false; }
  why = ""; mem = to; memMost = n; memHave = 0; voiced = over = quit = micDone = false; hearing = true;
  if (xTaskCreatePinnedToCore(micTask, "mic", 4096, nullptr, 10, nullptr, 0) == pdPASS) return true;
  why = "Out of memory"; sound::drop(sound::User::Mic); micDone = true; hearing = false;
  return false;
}
void stopListening() { if (!hearing) return; quit = true; for (int i = 0; i < 300 && hearing; i++) delay(5); }
bool listening() { return hearing; }
bool ended() { return over; }
bool spoke() { return voiced; }
size_t heard() { return memHave; }
bool recording() { return on && !micDone; }
bool saving() { return on; }
uint32_t seconds() { return samples / wav::kRate; }
int level() { return lvl; }
Stats stats() { return {samples, dropped, clipped, tookMs, ringPeak, peak}; }
const char* error() { return why; }
}  // namespace notter::mic
