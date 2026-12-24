#include "audio.h"
#include <Arduino.h>
#include <ESP_I2S.h>
#include <driver/i2s_std.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <unistd.h>
#include <vector>
#include "../core/chime.h"
#include "board.h"
namespace audio {
namespace {
constexpr int kMclk = 42, kBclk = 9, kWs = 45, kDout = 8, kDin = 10, kAmp = 46, kRate = 16000;
std::atomic<State> st{State::Idle};
std::atomic<bool> quit{false};
std::atomic<uint32_t> samples{0};
std::atomic<int> lvl{0};
std::atomic<int> peeps{0};
int tuneNow = 0;
constexpr uint8_t kSosLevel = 0xE5;  // register 0x32 of the speaker chip: 0.5 dB a step, 0xBF is 0 dB
uint8_t outLevel = kSosLevel;
uint8_t levelOf(int volume) { return volume <= 0 ? 0 : 0xF1 - (100 - std::min(volume, 100)) * 4 / 5; }
const char* why = "";
int peakL = 0, peakR = 0;
std::string file;
uint64_t limit;
i2c_master_dev_handle_t spk, mic;

bool set(i2c_master_dev_handle_t d, std::initializer_list<std::pair<uint8_t, uint8_t>> v) {
  for (auto& p : v) if (!board::regWrite(d, p.first, p.second)) return false;
  return true;
}
// Register values for 16 kHz with a 4.096 MHz master clock, both chips as I2S slaves, 16 bit.
bool speakerOn() {
  if (!spk) spk = board::addDevice(0x18, 100000);
  if (!set(spk, {{0x00, 0x1F}})) return false;
  delay(20);
  return set(spk, {{0x00, 0x00}, {0x00, 0x80}, {0x01, 0x3F}, {0x02, 0x00}, {0x03, 0x10}, {0x04, 0x10}, {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xFF},
                   {0x09, 0x0C}, {0x0A, 0x0C}, {0x0D, 0x01}, {0x0E, 0x02}, {0x12, 0x00}, {0x13, 0x10}, {0x1C, 0x6A}, {0x37, 0x08}, {0x32, outLevel}});
}
bool micOn() {
  if (!mic) mic = board::addDevice(0x40, 100000);
  return set(mic, {{0x00, 0xFF}, {0x00, 0x41}, {0x01, 0x3F}, {0x09, 0x30}, {0x0A, 0x30}, {0x23, 0x2A}, {0x22, 0x0A}, {0x20, 0x0A}, {0x21, 0x2A}, {0x08, 0x10},
                   {0x40, 0x43}, {0x41, 0x70}, {0x42, 0x70}, {0x07, 0x20}, {0x02, 0xC1}, {0x11, 0x60}, {0x12, 0x00}, {0x4B, 0xFF}, {0x4C, 0xFF},
                   {0x01, 0x34}, {0x4B, 0x00}, {0x43, 0x1E}, {0x44, 0x1E}, {0x06, 0x00}, {0x47, 0x08}, {0x48, 0x08}, {0x49, 0x08}, {0x4A, 0x08}, {0x40, 0x43},
                   {0x00, 0x71}, {0x00, 0x41}});
}
void header(FILE* f, uint32_t data) {
  uint8_t h[44] = {'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,0,0,0,0,0,0,0,0,2,0,16,0,'d','a','t','a',0,0,0,0};
  uint32_t riff = data + 36, rate = kRate, bps = kRate * 2;
  memcpy(h + 4, &riff, 4); memcpy(h + 24, &rate, 4); memcpy(h + 28, &bps, 4); memcpy(h + 40, &data, 4);
  fseek(f, 0, SEEK_SET);
  fwrite(h, 1, 44, f);
}
int loud(const int16_t* p, size_t n) {
  int m = 0;
  for (size_t i = 0; i < n; i++) m = std::max(m, abs((int)p[i]));
  return m < 40 ? 0 : std::min(100, (int)(20 * log10f(m / 40.f) * 100 / 58));
}

void run(void*) {
  const State s = st;
  constexpr size_t kN = 512;
  std::vector<int16_t> mono(kN), both(kN * 2);
  I2SClass i2s;
  FILE* f = nullptr;
  i2s.setPins(kBclk, kWs, kDout, kDin, kMclk);
  bool ok = i2s.begin(I2S_MODE_STD, kRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH);
  if (!ok) why = "Sound hardware is busy";
  else if (!(ok = s == State::Recording ? micOn() : speakerOn())) why = s == State::Recording ? "The microphone did not answer" : "The speaker did not answer";
  if (ok && s != State::Signal && !(f = fopen(file.c_str(), s == State::Recording ? "wb" : "rb"))) { ok = false; why = "The file could not be opened"; }
  if (ok && s == State::Recording) {
    header(f, 0);
    uint32_t bytes = 0, flushed = 0;
    for (int i = 0; i < 6; i++) i2s.readBytes((char*)both.data(), kN * 4);  // settling noise
    while (!quit && bytes + 2048 < limit) {
      size_t n = i2s.readBytes((char*)both.data(), kN * 4) / 4;
      if (!n) { why = "The microphone stopped"; break; }
      for (size_t i = 0; i < n; i++) { mono[i] = both[i * 2]; peakL = std::max(peakL, abs((int)both[i * 2])); peakR = std::max(peakR, abs((int)both[i * 2 + 1])); }
      lvl = loud(mono.data(), n);
      if (fwrite(mono.data(), 2, n, f) != n) { why = "Storage is full"; break; }
      bytes += n * 2;
      samples = bytes / 2;
      if (bytes - flushed > kRate * 2 * 5) { flushed = bytes; header(f, bytes); fseek(f, 0, SEEK_END); fflush(f); fsync(fileno(f)); }  // survives a flat battery
    }
    header(f, bytes);
  } else if (ok) {
    pinMode(kAmp, OUTPUT);
    digitalWrite(kAmp, HIGH);
    if (f) fseek(f, 44, SEEK_SET);
    float phase = 0;
    while (!quit) {
      size_t n = kN;
      if (f) { n = fread(mono.data(), 2, kN, f); if (!n) break; samples += n; }
      else for (size_t i = 0; i < n; i++) {  // 2.9 kHz: loud on a small speaker and easy to hear outdoors
        phase += 2 * (float)M_PI * 2900 / kRate;
        if (phase > 2 * (float)M_PI) phase -= 2 * (float)M_PI;
        mono[i] = morseOn() ? (int16_t)(30000 * sinf(phase)) : 0;
      }
      lvl = loud(mono.data(), n);
      for (size_t i = 0; i < n; i++) both[i * 2] = both[i * 2 + 1] = mono[i];
      i2s.write((uint8_t*)both.data(), n * 4);
    }
    if (f && !quit) delay(150);
    digitalWrite(kAmp, LOW);
  }
  if (f) fclose(f);
  if (s == State::Recording) { if (mic) set(mic, {{0x06, 0x07}, {0x01, 0x7F}}); }
  else if (spk) set(spk, {{0x32, 0x00}, {0x12, 0x02}, {0x0D, 0xFC}});
  i2s.end();
  lvl = 0;
  st = State::Idle;
  vTaskDelete(nullptr);
}
// Has its own small sound output: the full one needs about 17 KB of internal memory, which is scarce with Wi-Fi on.
void peepTask(void*) {
  // Computed before it is played: in power saving the processor is too slow to do both at once.
  const int tones = chime::length(tuneNow);
  int16_t* wave = (int16_t*)heap_caps_malloc(tones * 2, MALLOC_CAP_SPIRAM);
  if (!wave) { why = "Out of memory"; st = State::Idle; vTaskDelete(nullptr); return; }
  for (int i = 0; i < tones; i++) wave[i] = (int16_t)(32000 * std::min(1.f, std::max(-1.f, chime::sample(tuneNow, i))));
  i2s_chan_handle_t tx = nullptr;
  i2s_chan_config_t c = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
  c.dma_desc_num = 3; c.dma_frame_num = 160; c.auto_clear = true;
  i2s_std_config_t k = {.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kRate), .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
                        .gpio_cfg = {.mclk = (gpio_num_t)kMclk, .bclk = (gpio_num_t)kBclk, .ws = (gpio_num_t)kWs, .dout = (gpio_num_t)kDout, .din = I2S_GPIO_UNUSED, .invert_flags = {}}};
  bool ok = i2s_new_channel(&c, &tx, nullptr) == ESP_OK && i2s_channel_init_std_mode(tx, &k) == ESP_OK && i2s_channel_enable(tx) == ESP_OK;
  if (!ok) why = "Sound hardware is busy";
  else if (!(ok = speakerOn())) why = "The speaker did not answer";
  if (ok) {
    pinMode(kAmp, OUTPUT);
    digitalWrite(kAmp, HIGH);
    constexpr int kQuiet = kRate / 25;  // 40 ms for the amplifier to settle
    const int all = kQuiet * 2 + tones;
    int16_t b[160];
    for (int i = 0; i < all && !quit; i += 80) {
      for (int j = 0; j < 80; j++) {
        const int t = i + j - kQuiet;
        b[j * 2] = b[j * 2 + 1] = t >= 0 && t < tones ? wave[t] : 0;
      }
      size_t n;
      if (i2s_channel_write(tx, b, sizeof b, &n, 200) != ESP_OK) { why = "The speaker stopped"; break; }
    }
    delay(35);
    digitalWrite(kAmp, LOW);
    if (!why[0]) peeps++;
  }
  if (spk) set(spk, {{0x32, 0x00}, {0x12, 0x02}, {0x0D, 0xFC}});
  if (tx) { i2s_channel_disable(tx); i2s_del_channel(tx); }
  heap_caps_free(wave);
  st = State::Idle;
  vTaskDelete(nullptr);
}
bool launch(State s) {
  stop();
  why = "";
  quit = false;
  samples = 0;
  st = s;
  if (xTaskCreatePinnedToCore(run, "audio", 6144, nullptr, 5, nullptr, 0) == pdPASS) return true;
  st = State::Idle;
  why = "Out of memory";
  return false;
}
}  // namespace

bool record(const std::string& p, uint64_t max) { stop(); file = p; limit = std::min<uint64_t>(max, 0x7FFFFFFF); return launch(State::Recording); }
bool play(const std::string& p, int volume) { stop(); file = p; outLevel = levelOf(volume); return launch(State::Playing); }
bool signal() { stop(); outLevel = kSosLevel; return launch(State::Signal); }
bool peep(int tune, int volume) {
  if (volume <= 0) return true;  // turned off
  if (st != State::Idle || heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 20000) return false;  // leave room for Wi-Fi
  why = ""; quit = false; tuneNow = tune; outLevel = levelOf(volume); st = State::Peep;
  if (xTaskCreatePinnedToCore(peepTask, "peep", 3584, nullptr, 5, nullptr, 0) == pdPASS) return true;
  st = State::Idle;
  return false;
}
void stop() { quit = true; for (int i = 0; i < 300 && st != State::Idle; i++) delay(10); }
State state() { return st; }
uint32_t seconds() { return samples / kRate; }
int level() { return lvl; }
const char* error() { return why; }
void dump(char* out, size_t n) {  // console: did the microphone chip keep its settings?
  int o = snprintf(out, n, "peeps=%d level=%02x peak L=%d R=%d mic:", (int)peeps, outLevel, peakL, peakR);
  peakL = peakR = 0;
  for (uint8_t r : {0x00, 0x01, 0x02, 0x06, 0x07, 0x08, 0x11, 0x12, 0x40, 0x41, 0x43, 0x44, 0x47, 0x4B, 0x4C, 0x3D, 0x3E}) { uint8_t v = 0xEE; if (mic) board::regRead(mic, r, v); if (o < (int)n) o += snprintf(out + o, n - o, " %02x=%02x", r, v); }
}
bool morseOn() {
  // ... --- ... in units of 200 ms: under three flashes a second.
  static const char p[] = "101010001110111011100010101" "0000000";
  return p[millis() / 200 % (sizeof p - 1)] == '1';
}
}  // namespace audio
