#include "player.h"
#include <Arduino.h>
#include <ESP_I2S.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include "../core/sound.h"
#include "../core/wav.h"
#include "../hal/codec.h"
#include "../hal/storage.h"
namespace notter::player {
namespace {
constexpr size_t kN = 512;
std::atomic<bool> on{false}, quit{false};
std::atomic<uint32_t> played{0};
std::atomic<const char*> why{""};
std::atomic<int> vol{0};
int file = -1;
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
  I2SClass i2s;
  i2s.setPins(codec::kBclk, codec::kWs, codec::kDout, codec::kDin, codec::kMclk);
  if (!i2s.begin(I2S_MODE_STD, wav::kRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH)) { why = "Sound hardware is busy"; return; }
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
      i2s.write((uint8_t*)both, n * 2);
      at += n; played += n / 2;
    }
    memset(both, 0, sizeof both);
    for (int i = 0; i < 4; i++) i2s.write((uint8_t*)both, sizeof both);  // let the end be heard, and no click
    digitalWrite(codec::kAmp, LOW);
  }
  codec::speakerOff();
  i2s.end();
}
void task(void*) {
  run();
  close(file); file = -1;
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
  size = st.st_size; vol = volume; played = 0; quit = false; on = true;
  return xTaskCreatePinnedToCore(task, "play", 8192, nullptr, 8, nullptr, 0) == pdPASS || fail("Out of memory");
}
void setVolume(int v) { vol = v; }
void stop() { quit = true; for (int i = 0; i < 300 && on; i++) delay(10); why = ""; }
bool playing() { return on; }
uint32_t seconds() { return played / wav::kRate; }
const char* error() { return why; }
}  // namespace notter::player
