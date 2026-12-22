#include "gps.h"
#include <Arduino.h>
#include <vector>
#include "board.h"

namespace gps {
namespace {
void (*cb)(const Fix&);
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
Fix cur;
Health hp;
volatile uint32_t lastData, simUntil;
Fix simFix;

// The module answers register reads at 0x54 after a request written to 0x50. Nothing else may use the
// bus until the exchange is finished, or its read side stops answering.
// Normally the answer is ready after 20 ms, after a wake-up only after about 100 ms. Asking again every few
// milliseconds keeps it from ever getting ready, so there are just two unhurried retries.
bool answer(i2c_master_dev_handle_t r, uint8_t* p, size_t n) {
  static const uint16_t pause[3] = {20, 120, 250};
  for (uint32_t i = 0; i < 3; i++) {
    delay(pause[i]);
    if (i2c_master_receive(r, p, n, 1000) == ESP_OK) { if (i > hp.maxWait) hp.maxWait = i; return true; }
  }
  return false;
}
enum class Poll { Data, Empty, AskFailed, LengthFailed, RequestFailed, ReadFailed };
Poll exchange(i2c_master_dev_handle_t w, i2c_master_dev_handle_t r, std::vector<uint8_t>& buf, uint32_t& l) {
  static const uint8_t ask[8] = {0x08, 0x00, 0x51, 0xAA, 0x04, 0x00, 0x00, 0x00};
  uint8_t len[4] = {};
  // It dozes off between polls: the first request only wakes it, so ask again straight away.
  bool asked = false, got = false;
  for (int i = 0; i < 6 && !got; i++) {
    if (i) delay(50);
    if (i2c_master_transmit(w, ask, 8, 100) != ESP_OK) continue;
    asked = true;
    delay(i ? 100 : 20);
    got = i2c_master_receive(r, len, 4, 100) == ESP_OK;
    if (got && (uint32_t)i > hp.maxWait) hp.maxWait = i;
  }
  if (!got) return asked ? Poll::LengthFailed : Poll::AskFailed;
  l = len[0] | len[1] << 8 | len[2] << 16 | (uint32_t)len[3] << 24;
  if (!l || l >= 65536) return Poll::Empty;
  if (l > buf.size()) l = buf.size();
  uint8_t req[8] = {0x00, 0x20, 0x51, 0xAA, (uint8_t)l, (uint8_t)(l >> 8), 0, 0};
  delay(15);
  if (i2c_master_transmit(w, req, 8, 100) != ESP_OK) return Poll::RequestFailed;
  return answer(r, buf.data(), l) ? Poll::Data : Poll::ReadFailed;
}

// The module stops filling its buffer after it has once been left full; any command wakes it (Quectel I2C note, 2.1).
bool say(i2c_master_dev_handle_t w, i2c_master_dev_handle_t r, i2c_master_dev_handle_t t, const char* body) {
  uint8_t sum = 0;
  for (const char* p = body; *p; p++) sum ^= (uint8_t)*p;
  char m[80];
  uint8_t n = (uint8_t)snprintf(m, sizeof m, "$%s*%02X\r\n", body, sum), room[4];
  static const uint8_t space[8] = {0x04, 0x00, 0x51, 0xAA, 0x04, 0x00, 0x00, 0x00};
  uint8_t put[8] = {0x00, 0x10, 0x53, 0xAA, n, 0, 0, 0};
  delay(10);
  if (i2c_master_transmit(w, space, 8, 100) != ESP_OK || !answer(r, room, 4)) return false;
  delay(10);
  if (i2c_master_transmit(w, put, 8, 100) != ESP_OK) return false;
  for (int i = 0; i < 20; i++) { delay(10); if (i2c_master_transmit(t, (const uint8_t*)m, n, 200) == ESP_OK) return true; }
  return false;
}

void task(void*) {
  auto w = board::addDevice(0x50, 100000), r = board::addDevice(0x54, 100000), t = board::addDevice(0x58, 100000);
  board::lockBus(); board::pulseGpsReset(); board::unlockBus();  // a restart may have cut an exchange in half
  delay(1500);
  uint32_t lastWake = millis();
  Nmea n;
  std::vector<uint8_t> buf(4096);
  int fails = 0;
  uint32_t lastSim = 0;
  for (;;) {
    for (int i = 0; i < 75 && board::touching(); i++) delay(20);  // keep dragging smooth; the module buffers meanwhile
    uint32_t l = 0;
    board::lockBus();
    Poll p = exchange(w, r, buf, l);
    hp.lastLen = l;
    if (p != Poll::Data && millis() - lastData > 4000 && millis() - lastWake > 4000) {
      lastWake = millis();
      hp.wakes++;
      if (say(w, r, t, "PQTMVERNO")) hp.wakesOk++;
    }
    board::unlockBus();
    if (p == Poll::Data) {
      hp.bytes += l;
      for (uint32_t i = 0; i < l; i++)
        if (n.feed((char)buf[i]) && (int32_t)(simUntil - millis()) <= 0) {
          portENTER_CRITICAL(&mux); cur = n.fix; portEXIT_CRITICAL(&mux);
          cb(n.fix);
        }
      hp.sentences = n.sentences;
      hp.badChecksums = n.badChecksums;
      lastData = millis();
    }
    if (p <= Poll::Empty) fails = 0;
    else {
      hp.i2cErrors++;
      hp.stage[(int)p - 2]++;
      if (++fails % 12 == 4) {
        hp.resets++;
        board::lockBus(); board::pulseGpsReset(); board::unlockBus();
        delay(1500);
      }
      delay(1200);  // leave it alone for a moment
    }
    if ((int32_t)(simUntil - millis()) > 0 && millis() - lastSim >= 1000) {
      lastSim = millis();
      simFix.utc = (uint32_t)time(nullptr);
      portENTER_CRITICAL(&mux); cur = simFix; portEXIT_CRITICAL(&mux);
      cb(simFix);
    }
    delay(p == Poll::Data && l > 1500 ? 100 : 400);  // about one second of sentences at a time
  }
}
}  // namespace

void begin(void (*f)(const Fix&)) { cb = f; xTaskCreatePinnedToCore(task, "gps", 6144, nullptr, 4, nullptr, 0); }
Fix last() {
  portENTER_CRITICAL(&mux); Fix f = cur; portEXIT_CRITICAL(&mux);
  if (millis() - lastData > 5000 && (int32_t)(simUntil - millis()) <= 0) f.valid = false;
  return f;
}
Health health() { Health h = hp; h.ageMs = millis() - lastData; return h; }
void simulate(double lat, double lon, float alt, float speed, float course) {
  Fix f;
  f.valid = true; f.lat = lat; f.lon = lon; f.alt = alt; f.speed = speed; f.course = course;
  f.hdop = 0.9f; f.used = 12; f.inView = 20; f.mode = 3;
  portENTER_CRITICAL(&mux); simFix = f; portEXIT_CRITICAL(&mux);
  simUntil = millis() + 60000;
}
}  // namespace gps

// USB console diagnostic: tries the module's I2C side with different timings and prints what it answers.
namespace gps {
void probe() {
  board::lockBus();
  static i2c_master_dev_handle_t w = board::addDevice(0x50, 100000), r = board::addDevice(0x54, 100000), w4 = board::addDevice(0x50, 400000), r4 = board::addDevice(0x54, 400000);
  auto one = [&](const char* name, i2c_master_dev_handle_t a, i2c_master_dev_handle_t b, uint8_t reg, int first, int step, int tries) {
    uint8_t q[8] = {reg, 0x00, 0x51, 0xAA, 0x04, 0, 0, 0}, v[4] = {};
    uint32_t t = millis();
    esp_err_t e1 = i2c_master_transmit(a, q, 8, 100), e2 = ESP_FAIL;
    int n = 0;
    delay(first);
    for (; n < tries && e2 != ESP_OK; n++) { if (n) delay(step); e2 = i2c_master_receive(b, v, 4, 100); }
    Serial.printf("probe %-14s reg=%02x ask=%s read=%s tries=%d ms=%lu value=%02x%02x%02x%02x\n", name, reg, esp_err_to_name(e1), esp_err_to_name(e2), n, millis() - t, v[3], v[2], v[1], v[0]);
    delay(50);
  };
  for (int k = 0; k < 2; k++) {
    one("once after 20", w, r, 0x08, 20, 0, 1);
    one("once after 100", w, r, 0x08, 100, 0, 1);
    one("once after 400", w, r, 0x08, 400, 0, 1);
    one("poll 10", w, r, 0x08, 10, 10, 30);
    one("poll 100", w, r, 0x08, 100, 100, 10);
    one("room 20", w, r, 0x04, 20, 0, 1);
    one("room poll", w, r, 0x04, 10, 10, 30);
    one("after room", w, r, 0x08, 20, 0, 1);
    one("400k 20", w4, r4, 0x08, 20, 0, 1);
    one("no gap", w, r, 0x08, 0, 1, 5);
  }
  board::unlockBus();
}
}  // namespace gps
