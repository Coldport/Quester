// Just enough of Arduino for the tests on the Mac.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
inline uint32_t millis() { return 5000; }
