#include "board.h"
#include <Arduino.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <ctime>
#include "../core/nmea.h"

namespace board {
namespace {
constexpr gpio_num_t kSda = GPIO_NUM_15, kScl = GPIO_NUM_14, kTouchRst = GPIO_NUM_40, kTouchInt = GPIO_NUM_11,
                     kLcdRst = GPIO_NUM_39, kLcdCs = GPIO_NUM_12, kLcdClk = GPIO_NUM_38;
i2c_master_bus_handle_t bus;
i2c_master_dev_handle_t touch, pmu, expander, rtc;
spi_device_handle_t lcd;
constexpr size_t kMaxTx = 32 * 1024;

SemaphoreHandle_t busMx = xSemaphoreCreateRecursiveMutex();
struct Bus {  // the GPS loses its I2C side if another chip is addressed in the middle of its exchange
  bool ok;
  explicit Bus(uint32_t ms = 1500) : ok(xSemaphoreTakeRecursive(busMx, pdMS_TO_TICKS(ms)) == pdTRUE) {}
  ~Bus() { if (ok) xSemaphoreGiveRecursive(busMx); }
};
bool rd(i2c_master_dev_handle_t d, uint8_t reg, uint8_t* v, size_t n) { Bus b; return b.ok && d && i2c_master_transmit_receive(d, &reg, 1, v, n, 50) == ESP_OK; }
bool wr(i2c_master_dev_handle_t d, uint8_t reg, uint8_t v) { Bus l; uint8_t b[2] = {reg, v}; return l.ok && d && i2c_master_transmit(d, b, 2, 50) == ESP_OK; }

void cmd(uint8_t c, const uint8_t* p = nullptr, size_t n = 0) {
  spi_transaction_t t = {};
  t.cmd = 0x02;
  t.addr = (uint32_t)c << 8;
  t.length = n * 8;
  if (n && n <= 4) { t.flags = SPI_TRANS_USE_TXDATA; memcpy(t.tx_data, p, n); }
  spi_device_polling_transmit(lcd, &t);
}
void cmd1(uint8_t c, uint8_t v) { cmd(c, &v, 1); }
void window(uint8_t c, int a, int b) { uint8_t d[4] = {(uint8_t)(a >> 8), (uint8_t)a, (uint8_t)(b >> 8), (uint8_t)b}; cmd(c, d, 4); }

void beginDisplay() {
  spi_bus_config_t b = {};
  b.sclk_io_num = kLcdClk;
  b.data0_io_num = 4; b.data1_io_num = 5; b.data2_io_num = 6; b.data3_io_num = 7;
  b.data4_io_num = b.data5_io_num = b.data6_io_num = b.data7_io_num = -1;
  b.max_transfer_sz = kMaxTx;
  b.flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_QUAD;
  ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &b, SPI_DMA_CH_AUTO));
  spi_device_interface_config_t d = {};
  d.command_bits = 8;
  d.address_bits = 24;
  d.clock_speed_hz = 80 * 1000 * 1000;
  d.spics_io_num = kLcdCs;
  d.queue_size = 2;
  d.flags = SPI_DEVICE_HALFDUPLEX;
  ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &d, &lcd));

  pinMode(kLcdRst, OUTPUT);
  digitalWrite(kLcdRst, HIGH); delay(10);
  digitalWrite(kLcdRst, LOW); delay(20);
  digitalWrite(kLcdRst, HIGH); delay(120);
  // Vendor initialisation (Waveshare BSP).
  cmd1(0xFE, 0x20); cmd1(0x19, 0x10); cmd1(0x1C, 0xA0);
  cmd1(0xFE, 0x00); cmd1(0xC4, 0x80); cmd1(0x3A, 0x55); cmd1(0x35, 0x00); cmd1(0x53, 0x20); cmd1(0x51, 0x00); cmd1(0x63, 0xFF);
  cmd(0x11); delay(150);
  auto* z = (uint16_t*)heap_caps_calloc(kW * 32, 2, MALLOC_CAP_DMA);
  for (int y = 0; z && y < kH; y += 32) flush(0, y, kW, y + 32 > kH ? kH - y : 32, z);
  free(z);
  cmd(0x29);
}
}  // namespace

i2c_master_bus_handle_t i2c() { return bus; }
bool regWrite(i2c_master_dev_handle_t d, uint8_t reg, uint8_t v) { return wr(d, reg, v); }
bool regRead(i2c_master_dev_handle_t d, uint8_t reg, uint8_t& v) { return rd(d, reg, &v, 1); }
void lockBus() { xSemaphoreTakeRecursive(busMx, portMAX_DELAY); }
void unlockBus() { xSemaphoreGiveRecursive(busMx); }

i2c_master_dev_handle_t addDevice(uint8_t addr, uint32_t hz) {
  i2c_device_config_t c = {};
  c.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  c.device_address = addr;
  c.scl_speed_hz = hz;
  i2c_master_dev_handle_t h = nullptr;
  return i2c_master_bus_add_device(bus, &c, &h) == ESP_OK ? h : nullptr;
}

bool begin() {
  i2c_master_bus_config_t c = {};
  c.i2c_port = I2C_NUM_0;
  c.sda_io_num = kSda;
  c.scl_io_num = kScl;
  c.clk_source = I2C_CLK_SRC_DEFAULT;
  c.glitch_ignore_cnt = 7;
  c.flags.enable_internal_pullup = true;
  if (i2c_new_master_bus(&c, &bus) != ESP_OK) return false;
  pinMode(0, INPUT_PULLUP);
  pinMode(kTouchInt, INPUT);
  pinMode(kTouchRst, OUTPUT);
  digitalWrite(kTouchRst, LOW); delay(10);
  digitalWrite(kTouchRst, HIGH); delay(60);
  touch = addDevice(0x5A, 400000);
  pmu = addDevice(0x34, 400000);
  expander = addDevice(0x20, 400000);
  rtc = addDevice(0x51, 400000);
  beginDisplay();
  return true;
}

void flush(int x, int y, int w, int h, uint16_t* px) {
  size_t n = (size_t)w * h;
  auto* p = (uint32_t*)px;
  for (size_t i = 0; i < n / 2; i++) p[i] = ((p[i] & 0x00FF00FF) << 8) | ((p[i] >> 8) & 0x00FF00FF);
  if (n & 1) px[n - 1] = __builtin_bswap16(px[n - 1]);
  window(0x2A, x + 6, x + 6 + w - 1);  // the glass starts six columns into panel RAM
  window(0x2B, y, y + h - 1);
  size_t bytes = n * 2, off = 0;
  while (off < bytes) {
    spi_transaction_t t = {};
    size_t k = bytes - off > kMaxTx - 64 ? kMaxTx - 64 : bytes - off;
    t.flags = SPI_TRANS_MODE_QIO;
    t.cmd = 0x32;
    t.addr = off ? 0x003C00 : 0x002C00;
    t.length = k * 8;
    t.tx_buffer = (uint8_t*)px + off;
    spi_device_transmit(lcd, &t);
    off += k;
  }
}

void setBrightness(uint8_t v) { cmd1(0x51, v); }
void setPanelOn(bool on) {
  if (on) { cmd(0x11); delay(120); cmd(0x29); }
  else { cmd(0x28); cmd(0x10); }
}

static volatile bool fingerDown = false;
bool touching() { return fingerDown; }
static bool pollTouch(Touch& t);
bool readTouch(Touch& t) {
  static Touch held;
  Bus l(0);
  if (!l.ok) { t = held; return true; }  // GPS exchange in progress: keep the last state for a moment
  bool ok = pollTouch(t);
  if (ok) held = t; else held.count = 0;
  fingerDown = held.count > 0;
  return ok;
}
static bool pollTouch(Touch& t) {
  t.count = 0;
  static const uint8_t c[2] = {0xD0, 0x00}, ack[3] = {0xD0, 0x00, 0xAB};
  uint8_t b[17] = {};
  if (!touch || i2c_master_transmit_receive(touch, c, 2, b, sizeof b, 20) != ESP_OK) return false;
  i2c_master_transmit(touch, ack, 3, 20);
  if (b[6] != 0xAB) return true;
  int n = b[5] & 0x7F;
  if (n > 2) n = 2;
  for (int i = 0; i < n; i++) {
    const uint8_t* d = b + i * 5 + (i ? 2 : 0);
    if ((d[0] & 0x0F) != 0x06) continue;
    int x = kW - 1 - (d[1] << 4 | d[3] >> 4), y = kH - 1 - (d[2] << 4 | (d[3] & 15));
    t.x[t.count] = (int16_t)constrain(x, 0, kW - 1);
    t.y[t.count++] = (int16_t)constrain(y, 0, kH - 1);
  }
  return true;
}

Power readPower() {
  Power p;
  uint8_t s[2], v;
  if (!rd(pmu, 0x00, s, 2)) return p;
  p.usb = s[0] & 0x20;
  p.charging = ((s[1] >> 5) & 3) == 1;
  if ((s[0] & 0x08) && rd(pmu, 0xA4, &v, 1) && v <= 100) p.percent = v;
  return p;
}
bool setCharge(uint8_t level) {
  static const uint8_t code[3] = {0x08, 0x0A, 0x0E};
  uint8_t v;
  if (!rd(pmu, 0x62, &v, 1)) return false;
  const uint8_t want = (v & 0xE0) | code[level > 2 ? 0 : level];
  return (v == want || wr(pmu, 0x62, want)) && rd(pmu, 0x62, &v, 1) && v == want;
}
bool powerReg(uint8_t reg, uint8_t& v) { return rd(pmu, reg, &v, 1); }
void powerOff() { uint8_t v; if (rd(pmu, 0x10, &v, 1)) wr(pmu, 0x10, v | 1); }
bool powerKey() { uint8_t v; return rd(expander, 0x00, &v, 1) && (v & 0x10); }
bool bootKey() { return digitalRead(0) == LOW; }
void pulseGpsReset() {
  uint8_t out = 0xFF, dir = 0xFF;
  rd(expander, 1, &out, 1); rd(expander, 3, &dir, 1);
  wr(expander, 1, out & 0x7F); wr(expander, 3, dir & 0x7F);
  delay(150);
  wr(expander, 1, out | 0x80);
  delay(20);
  wr(expander, 3, dir | 0x80);  // release: the board pull-up holds the module out of reset
}

static uint8_t bcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }
static uint8_t dec(int v) { return (uint8_t)((v / 10) << 4 | v % 10); }
uint32_t rtcRead() {
  uint8_t b[7];
  if (!rd(rtc, 0x04, b, 7) || (b[0] & 0x80)) return 0;
  int y = 2000 + bcd(b[6]);
  if (y < 2025) return 0;
  return unixTime(y, bcd(b[5] & 0x1F), bcd(b[3] & 0x3F), bcd(b[2] & 0x3F), bcd(b[1] & 0x7F), bcd(b[0] & 0x7F));
}
void rtcWrite(uint32_t utc) {
  time_t t = utc;
  struct tm m;
  gmtime_r(&t, &m);
  uint8_t b[8] = {0x04, dec(m.tm_sec), dec(m.tm_min), dec(m.tm_hour), dec(m.tm_mday), (uint8_t)m.tm_wday, dec(m.tm_mon + 1), dec(m.tm_year - 100)};
  Bus l;
  if (rtc && l.ok) i2c_master_transmit(rtc, b, 8, 50);
}
}  // namespace board
