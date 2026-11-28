# SPDX-License-Identifier: MIT
# Pilot unit "num": the sim_base pieces of CH02 2.1.3 under src/core/linalg/ (fixed-size Vec/Mat
# operations, the run-time sized VarVec/VarMat up to 18, DynMat) and src/core/num/ (INF-NUM-v1 of
# CH03 3.10: N1-N7, N9, N10, N13, N14, plus the
# CH06 6.4.5 beamwidth table reader and CH02 2.4b.4 check_finite). N8 and N12 are sim::geo (CH04),
# N11 is an external oracle. linalg/ and most of num/ are header-only templates.
# Allowed dependency: sim_api (linked by pilot_unit); uses base's time.hpp and constants.hpp.
pilot_unit(num
  SOURCES
    src/core/num/expm.cpp
    src/core/num/gammainv.cpp
    src/core/num/pd_series.cpp
    src/core/num/munkres.cpp
    src/core/num/stat_bounds.cpp
  TESTS
    tests/unit/num/test_linalg.cpp
    tests/unit/num/test_linalg_var.cpp
    tests/unit/num/test_joseph.cpp
    tests/unit/num/test_expm.cpp
    tests/unit/num/test_eta.cpp
    tests/unit/num/test_pd_series.cpp
    tests/unit/num/test_fmin.cpp
    tests/unit/num/test_int_bisect_rk4.cpp
    tests/unit/num/test_munkres.cpp
    tests/unit/num/test_sqrt.cpp
    tests/unit/num/test_stat_bounds.cpp
    tests/unit/num/test_misc.cpp
  DEPS
    base)
