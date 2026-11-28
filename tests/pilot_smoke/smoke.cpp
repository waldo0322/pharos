// SPDX-License-Identifier: MIT
// Pilot toolchain smoke unit: reports facts the spec fixes in CH02 2.10.5 and 2.10.6.
#include "pilot_smoke/smoke.hpp"

#include <math.h>  // _set_FMA3_enable
#include <xmmintrin.h>

namespace pilot_smoke {

long cplusplus_value() { return __cplusplus; }
int msc_full_ver() { return _MSC_FULL_VER; }
unsigned mxcsr() { return _mm_getcsr(); }
int disable_fma3() { return _set_FMA3_enable(0); }

// 0.1 * 10 - 1 is exactly 0 when the product is rounded before the subtraction (no FMA contraction).
double contraction_probe(double a, double b) { return a * b - 1.0; }

}  // namespace pilot_smoke
