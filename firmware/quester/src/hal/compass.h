// Optional BNO055 compass (Adafruit 2472) on the board's I2C lines, address 0x28 or 0x29.
#pragma once
#include <cstdint>
namespace compass {
constexpr int kCal = 22;  // bytes of sensor offsets
struct State {
  bool present = false, valid = false;       // fitted; has a recent reading
  float magnetic = 0;                        // degrees clockwise from magnetic north, before any correction
  uint8_t status = 0, error = 0;              // of the sensor's own program; 5 = working
  bool crystal = false;                      // runs from its accurate clock
  uint8_t sys = 0, gyro = 0, acc = 0, mag = 0;  // calibration, 0 (none) to 3 (good)
};
void begin(const uint8_t* cal, bool faceDown);  // cal may be null
State state();
void simulate(float degrees);  // for 20 s; console only
int reg(uint8_t r);            // one register, -1 when it cannot be read; console only
void setActive(bool on);       // sleeps with the screen
void setFaceDown(bool on);
void restart(const uint8_t* cal);  // reset the sensor; null forgets its calibration
void capture();                // read the calibration out of the sensor...
bool captured(uint8_t* cal);   // ...true once when it is there
}
