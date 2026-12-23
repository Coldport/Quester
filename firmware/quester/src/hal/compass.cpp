#include "compass.h"
#include <Arduino.h>
#include <atomic>
#include <cmath>
#include <mutex>
#include "board.h"
namespace compass {
namespace {
enum : uint8_t { kId = 0x00, kHeading = 0x1A, kStatus = 0x35, kUnits = 0x3B, kMode = 0x3D, kPower = 0x3E, kTrigger = 0x3F, kSigns = 0x42, kOffsets = 0x55 };
i2c_master_dev_handle_t dev;
std::mutex mx;
State st;
uint8_t cal[kCal], got[kCal];
bool haveCal = false, haveGot = false;
std::atomic<bool> active{true}, down{false}, again{false}, grab{false};

bool rd(uint8_t reg, uint8_t* v, size_t n) { board::lockBus(); bool ok = i2c_master_transmit_receive(dev, &reg, 1, v, n, 60) == ESP_OK; board::unlockBus(); return ok; }
bool wr(uint8_t reg, uint8_t v) { uint8_t b[2] = {reg, v}; board::lockBus(); bool ok = i2c_master_transmit(dev, b, 2, 60) == ESP_OK; board::unlockBus(); return ok; }
bool mode(uint8_t m) { bool ok = wr(kMode, m); delay(30); return ok; }  // 7 to 19 ms by the data sheet

bool find() {
  static i2c_master_dev_handle_t at[2];
  for (int i = 0; i < 2; i++) {
    board::lockBus();
    bool there = i2c_master_probe(board::i2c(), 0x28 + i, 30) == ESP_OK;
    board::unlockBus();
    if (!there) continue;
    if (!at[i]) {  // the sensor holds the clock while it thinks
      i2c_device_config_t c = {};
      c.dev_addr_length = I2C_ADDR_BIT_LEN_7;
      c.device_address = 0x28 + i;
      c.scl_speed_hz = 100000;
      c.scl_wait_us = 20000;
      if (i2c_master_bus_add_device(board::i2c(), &c, &at[i]) != ESP_OK) continue;
    }
    dev = at[i];
    uint8_t id = 0;
    if (rd(kId, &id, 1) && id == 0xA0) return true;
  }
  return false;
}
bool setup() {
  uint8_t id = 0;
  if (!mode(0) || !wr(kTrigger, 0x20)) return false;  // reset, so that a stored calibration is taken over cleanly
  delay(650);
  for (int i = 0; i < 10 && id != 0xA0; i++) { if (!rd(kId, &id, 1)) id = 0; if (id != 0xA0) delay(50); }
  if (id != 0xA0 || !mode(0)) return false;
  bool ok = wr(kPower, 0) && wr(kTrigger, 0x80) && wr(kUnits, 0) && wr(kSigns, down ? 0x03 : 0x00);  // board crystal, degrees clockwise
  delay(20);
  uint8_t b[kCal + 1] = {kOffsets};
  bool use;
  { std::lock_guard<std::mutex> g(mx); use = haveCal; memcpy(b + 1, cal, kCal); }
  if (ok && use) { board::lockBus(); ok = i2c_master_transmit(dev, b, sizeof b, 60) == ESP_OK; board::unlockBus(); delay(10); }
  return ok && mode(0x0C);  // all nine axes
}
void task(void*) {
  int tries = 0, fails = 0, n = 0;
  bool asleep = false, first = true;
  float s = 0, c = 0;
  for (;;) {
    if (!st.present) {
      if (!active || !find() || !setup()) { delay(++tries < 5 ? 2000 : 30000); continue; }
      tries = fails = n = 0; asleep = false; first = true; again = false;
      std::lock_guard<std::mutex> g(mx);
      st = {}; st.present = true;
    }
    if (again.exchange(false)) {
      bool ok = setup();
      std::lock_guard<std::mutex> g(mx);
      st = {}; st.present = ok; first = true; asleep = false;
      if (!ok) continue;
    }
    if (active == asleep) {
      bool ok = active ? wr(kPower, 0) && mode(0x0C) : mode(0) && wr(kPower, 2);
      if (ok) { asleep = !active; first = true; } else fails++;
      std::lock_guard<std::mutex> g(mx);
      st.valid = false;
    }
    if (!asleep) {
      if (grab.exchange(false)) {
        uint8_t b[kCal];
        bool ok = mode(0) && rd(kOffsets, b, kCal);
        mode(0x0C);
        std::lock_guard<std::mutex> g(mx);
        if (ok) { memcpy(got, b, kCal); memcpy(cal, b, kCal); haveGot = haveCal = true; }
        first = true;
      }
      uint8_t v[2], k;
      if (rd(kHeading, v, 2)) {
        fails = 0;
        int raw = v[0] | v[1] << 8;
        if (raw <= 5760) {
          float a = raw / 16.f * (float)M_PI / 180;
          if (first) { s = sinf(a); c = cosf(a); first = false; }
          s += (sinf(a) - s) * .35f; c += (cosf(a) - c) * .35f;
          float d = atan2f(s, c) * 180 / (float)M_PI;
          std::lock_guard<std::mutex> g(mx);
          st.magnetic = d < 0 ? d + 360 : d; st.valid = true;
        }
      } else fails++;
      if (n++ % 5 == 0 && rd(kStatus, &k, 1)) { std::lock_guard<std::mutex> g(mx); st.sys = k >> 6; st.gyro = k >> 4 & 3; st.acc = k >> 2 & 3; st.mag = k & 3; }
    }
    if (fails > 8) { std::lock_guard<std::mutex> g(mx); st = {}; }  // unplugged: look for it again
    delay(asleep ? 200 : 100);
  }
}
}  // namespace

void begin(const uint8_t* c, bool faceDown) {
  down = faceDown;
  if (c) { memcpy(cal, c, kCal); haveCal = true; }
  xTaskCreatePinnedToCore(task, "compass", 4096, nullptr, 2, nullptr, 0);
}
State state() { std::lock_guard<std::mutex> g(mx); return st; }
void setActive(bool on) { active = on; }
void setFaceDown(bool on) { if (down.exchange(on) != on) again = true; }
void restart(const uint8_t* c) { { std::lock_guard<std::mutex> g(mx); haveCal = c != nullptr; haveGot = false; if (c) memcpy(cal, c, kCal); } again = true; }
void capture() { grab = true; }
bool captured(uint8_t* c) { std::lock_guard<std::mutex> g(mx); if (!haveGot) return false; haveGot = false; memcpy(c, got, kCal); return true; }
}  // namespace compass
