// LC76G GNSS receiver on the shared I2C bus.
#pragma once
#include "../core/nmea.h"
namespace gps {
void begin(void (*onFix)(const Fix&));  // callback runs on the GPS task, once per second
Fix last();
struct Health { uint32_t sentences, badChecksums, bytes, i2cErrors, ageMs, resets, maxWait, lastLen, wakes, wakesOk, stage[4]; };  // stage: failures at ask, length, request, read
Health health();
void probe();  // USB console only
void simulate(double lat, double lon, float alt, float speed, float course);  // USB test console only
}
