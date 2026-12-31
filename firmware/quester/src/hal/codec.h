// The microphone (ES7210) and speaker (ES8311) chips: 16 kHz with a 4.096 MHz master clock, both as I2S slaves, 16 bit.
#pragma once
#include <cstddef>
#include <cstdint>
namespace codec {
constexpr int kMclk = 42, kBclk = 9, kWs = 45, kDout = 8, kDin = 10, kAmp = 46;
bool speakerOn(uint8_t level);  // level: register 0x32, half a decibel a step, 0xBF is 0 dB
bool speakerLevel(uint8_t level);
void speakerOff();
bool micOn();
void micOff();
int loudness(int peak);         // 0..100 for a peak of 0..32767
void dump(char* out, size_t n);  // registers of the microphone chip
}
