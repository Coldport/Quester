#include "audio.h"
#include <Arduino.h>
#include <ESP_I2S.h>
#include <driver/i2s_std.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include "../core/chime.h"
#include "../core/sound.h"
#include "codec.h"
namespace audio {
namespace {
constexpr int kRate = 16000;
std::atomic<State> st{State::Idle};
std::atomic<bool> quit{false};
std::atomic<int> peeps{0};
int tuneNow = 0;
constexpr uint8_t kSosLevel = 0xE5;
uint8_t outLevel = kSosLevel;
uint8_t levelOf(int volume) { return volume <= 0 ? 0 : 0xF1 - (100 - std::min(volume, 100)) * 4 / 5; }
const char* why = "";

void finished(sound::User u) { sound::drop(u); st = State::Idle; vTaskDelete(nullptr); }
void sos() {
  constexpr size_t kN = 512;
  int16_t both[kN * 2];
  I2SClass i2s;
  i2s.setPins(codec::kBclk, codec::kWs, codec::kDout, codec::kDin, codec::kMclk);
  if (!i2s.begin(I2S_MODE_STD, kRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH)) { why = "Sound hardware is busy"; return; }
  if (!codec::speakerOn(outLevel)) why = "The speaker did not answer";
  else {
    pinMode(codec::kAmp, OUTPUT);
    digitalWrite(codec::kAmp, HIGH);
    float phase = 0;
    while (!quit) {
      for (size_t i = 0; i < kN; i++) {  // 2.9 kHz: loud on a small speaker and easy to hear outdoors
        phase += 2 * (float)M_PI * 2900 / kRate;
        if (phase > 2 * (float)M_PI) phase -= 2 * (float)M_PI;
        both[i * 2] = both[i * 2 + 1] = morseOn() ? (int16_t)(30000 * sinf(phase)) : 0;
      }
      i2s.write((uint8_t*)both, sizeof both);
    }
    digitalWrite(codec::kAmp, LOW);
  }
  codec::speakerOff();
  i2s.end();
}
void sosTask(void*) { sos(); finished(sound::User::Signal); }
// Has its own small sound output: the full one needs about 17 KB of internal memory, which is scarce with Wi-Fi on.
void peepTask(void*) {
  // Computed before it is played: in power saving the processor is too slow to do both at once.
  const int tones = chime::length(tuneNow);
  int16_t* wave = (int16_t*)heap_caps_malloc(tones * 2, MALLOC_CAP_SPIRAM);
  if (!wave) { why = "Out of memory"; finished(sound::User::Peep); return; }
  for (int i = 0; i < tones; i++) wave[i] = (int16_t)(32000 * std::min(1.f, std::max(-1.f, chime::sample(tuneNow, i))));
  i2s_chan_handle_t tx = nullptr;
  i2s_chan_config_t c = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
  c.dma_desc_num = 3; c.dma_frame_num = 160; c.auto_clear = true;
  i2s_std_config_t k = {.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kRate), .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
                        .gpio_cfg = {.mclk = (gpio_num_t)codec::kMclk, .bclk = (gpio_num_t)codec::kBclk, .ws = (gpio_num_t)codec::kWs, .dout = (gpio_num_t)codec::kDout, .din = I2S_GPIO_UNUSED, .invert_flags = {}}};
  bool ok = i2s_new_channel(&c, &tx, nullptr) == ESP_OK && i2s_channel_init_std_mode(tx, &k) == ESP_OK && i2s_channel_enable(tx) == ESP_OK;
  if (!ok) why = "Sound hardware is busy";
  else if (!(ok = codec::speakerOn(outLevel))) why = "The speaker did not answer";
  if (ok) {
    pinMode(codec::kAmp, OUTPUT);
    digitalWrite(codec::kAmp, HIGH);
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
    digitalWrite(codec::kAmp, LOW);
    if (!why[0]) peeps++;
  }
  codec::speakerOff();
  if (tx) { i2s_channel_disable(tx); i2s_del_channel(tx); }
  heap_caps_free(wave);
  finished(sound::User::Peep);
}
}  // namespace

bool signal() {
  stop();
  if (!sound::take(sound::User::Signal, stop)) { why = "Sound hardware is busy"; return false; }
  why = ""; quit = false; outLevel = kSosLevel; st = State::Signal;
  if (xTaskCreatePinnedToCore(sosTask, "sos", 6144, nullptr, 5, nullptr, 0) == pdPASS) return true;
  sound::drop(sound::User::Signal); st = State::Idle; why = "Out of memory";
  return false;
}
bool peep(int tune, int volume) {
  if (volume <= 0) return true;  // turned off
  if (st != State::Idle || heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 20000 || !sound::take(sound::User::Peep, stop)) return false;  // leave room for Wi-Fi
  why = ""; quit = false; tuneNow = tune; outLevel = levelOf(volume); st = State::Peep;
  if (xTaskCreatePinnedToCore(peepTask, "peep", 3584, nullptr, 5, nullptr, 0) == pdPASS) return true;
  sound::drop(sound::User::Peep); st = State::Idle;
  return false;
}
void stop() { quit = true; for (int i = 0; i < 300 && st != State::Idle; i++) delay(10); }
State state() { return st; }
const char* error() { return why; }
void dump(char* out, size_t n) { const int o = snprintf(out, n, "peeps=%d level=%02x user=%d ", (int)peeps, outLevel, (int)sound::user()); codec::dump(out + o, n - o); }
bool morseOn() {
  // ... --- ... in units of 200 ms: under three flashes a second.
  static const char p[] = "101010001110111011100010101" "0000000";
  return p[millis() / 200 % (sizeof p - 1)] == '1';
}
}  // namespace audio
