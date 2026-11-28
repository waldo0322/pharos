# SPDX-License-Identifier: MIT
# Pilot unit "eval_stats": the statistics across runs of CH11 MDL-EVL-STAT-v1 (11.10) and the capacity of
# MDL-EVL-CAP-v1 (EQ-11-027), part of sim_eval (src/eval/stats/), and the test-side statistics INF-VVSTAT-v1 of CH14
# 14.7.3 (tests/vvstat/, test executables only, REQ-VV-009).
#
#   pu_eval_stats              sim_eval part: forms, quantile, CP / t / bootstrap intervals, DEC_MAX, two-stage
#                              decision with abort imputation, capacity, paired and stopped-pair rules, McNemar, Holm,
#                              KM / AJ cell estimates, target-level terms and class rows, MetricRow
#   pu_eval_stats_vvstat       INF-VVSTAT-v1 (CH14), links pu_eval_stats for Holm, Clopper-Pearson and t
#   pu_eval_stats_tests        Catch2: the TV-EVL vectors of CH11 11.10 and EQ-11-027
#   pu_eval_stats_vvstat_tests Catch2: the TV-VV vectors of the CH14 statistics rules (TST-VV-005), binomial tails
#
# Allowed dependencies of sim_eval (CH02 2.1.3): sim_world, sim_core, sim_base, sim_api. This part uses sim_base only
# (base: RNG keys and streams; num: N13 Clopper-Pearson, N14 t distribution).
pilot_unit(eval_stats
  SOURCES
    src/eval/stats/stat_types.cpp
    src/eval/stats/estimators.cpp
    src/eval/stats/bootstrap.cpp
    src/eval/stats/decision.cpp
    src/eval/stats/capacity.cpp
    src/eval/stats/paired.cpp
    src/eval/stats/survival.cpp
    src/eval/stats/target_terms.cpp
    src/eval/stats/metric_row.cpp
  TESTS
    tests/unit/eval_stats/test_estimators.cpp
    tests/unit/eval_stats/test_cp_decision.cpp
    tests/unit/eval_stats/test_bootstrap.cpp
    tests/unit/eval_stats/test_capacity.cpp
    tests/unit/eval_stats/test_paired.cpp
    tests/unit/eval_stats/test_survival.cpp
    tests/unit/eval_stats/test_rows.cpp
  DEPS
    base num)

add_library(pu_eval_stats_vvstat STATIC tests/vvstat/vvstat_dist.cpp tests/vvstat/vvstat_tests.cpp)
target_link_libraries(pu_eval_stats_vvstat PUBLIC pu_eval_stats)
target_include_directories(pu_eval_stats_vvstat PUBLIC "${CMAKE_SOURCE_DIR}/tests")
target_link_libraries(pu_eval_stats_tests PRIVATE pu_eval_stats_vvstat)

add_executable(pu_eval_stats_vvstat_tests
  tests/unit/eval_stats/test_vvstat_tv.cpp
  tests/unit/eval_stats/test_vvstat_binom.cpp)
target_link_libraries(pu_eval_stats_vvstat_tests PRIVATE pu_eval_stats_vvstat pilot_test_main)
add_test(NAME pu_eval_stats_vvstat_tests COMMAND pu_eval_stats_vvstat_tests)
