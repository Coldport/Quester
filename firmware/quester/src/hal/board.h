// Waveshare ESP32-S3-Touch-AMOLED-1.75-G: display, touch, power, RTC, buttons.
#pragma once
#include <cstddef>
#include <cstdint>
#include <driver/i2c_master.h>

namespace board {
constexpr int kW = 466, kH = 466;

bool begin();
i2c_master_bus_handle_t i2c();
i2c_master_dev_handle_t addDevice(uint8_t addr, uint32_t hz);
bool regWrite(i2c_master_dev_handle_t d, uint8_t reg, uint8_t v);
bool regRead(i2c_master_dev_handle_t d, uint8_t reg, uint8_t& v);
void lockBus();    // hold for a whole multi-step exchange
void unlockBus();
bool touching();

// Blocks until the pixels are on the panel. px is byte-swapped in place; coordinates must be even-aligned.
void flush(int x, int y, int w, int h, uint16_t* px);
void setBrightness(uint8_t v);
void setPanelOn(bool on);

struct Touch { uint8_t count = 0; int16_t x[2]{}, y[2]{}; };
bool readTouch(Touch& t);

struct Power { int percent = -1; bool charging = false, usb = false; };
Power readPower();
bool setCharge(uint8_t level);  // 200, 400 or 800 mA into the battery (level 0 to 2); true when the chip took it
bool powerReg(uint8_t reg, uint8_t& v);  // read one register of the power chip (AXP2101)
void powerOff();
bool powerKey();  // true while held
bool bootKey();
void pulseGpsReset();

uint32_t rtcRead();  // unix seconds, 0 when unset
void rtcWrite(uint32_t utc);
}  // namespace board
