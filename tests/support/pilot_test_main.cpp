// SPDX-License-Identifier: MIT
// Entry point shared by every unit test executable. The product turns the C run-time's FMA3 code
// paths off before anything else (CH03 3.7.2, CH02 Algorithm 2.4), because they change the bits of
// the math functions; tests must run in that same environment, or a bit-exact expectation would
// be pinned to the wrong one.
#include <catch2/catch_session.hpp>

#include <math.h>

int main(int argc, char* argv[]) {
#if defined(_MSC_VER) && defined(_M_X64)
  _set_FMA3_enable(0);
#endif
  return Catch::Session().run(argc, argv);
}
