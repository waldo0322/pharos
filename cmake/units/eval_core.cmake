# SPDX-License-Identifier: MIT
# Pilot unit "eval_core": the evaluator of CH11 11.0 - 11.9 and 11.12 (CH02 2.1.3 target sim_eval, src/eval/ without
# src/eval/stats/, which is the unit eval_stats):
#
#   lost.*         MDL-EVL-LOST-v1: EQ-11-009 - EQ-11-014, the pointing error of EQ-11-020, EQ-11-056
#   judge.*        Algorithm 11.3 and Algorithm 11.5 for one target, fed abstract observations
#   realtime.*     MDL-EVL-RT-v1: rt_metrics (rt_metrics.hpp), quantile_nearest_rank, interval helpers
#   assignment.*   Algorithm 11.2 swap counter, GOSPA (EQ-11-038, EQ-11-039)
#   accuracy.*     MDL-EVL-ACC-v1 sums, NEES, a-dagger, completeness, Blair cost terms
#   summary.*      the RunEvalSummary rows of CH12 12.6.4 and the QUANT multisets
#   eval_rows.*    eval/1 records, eval_events / targets / grid_err / gospa / quant rows, looks / updates / tracks parts
#   evaluator.*    eval::Evaluator : IEvaluator (CH02 2.4.4), the call routing of CH11 11.0.3
#
#   pu_eval_core         the library
#   pu_eval_core_tests   Catch2: the TV-EVL vectors of CH11 11.1 - 11.9 and 11.12, and the evaluator's call paths
#
# Allowed dependencies of sim_eval (CH02 2.1.3): sim_world (units targets, radar), sim_core (kernel, records,
# services), sim_base (base, num, geo), sim_api. Nothing of sim_control. Configure with
# -Units "base;num;geo;kernel;records;targets;eval_stats;radar;services;eval_core".
pilot_unit(eval_core
  SOURCES
    src/eval/lost.cpp
    src/eval/judge.cpp
    src/eval/realtime.cpp
    src/eval/assignment.cpp
    src/eval/accuracy.cpp
    src/eval/summary.cpp
    src/eval/eval_rows.cpp
    src/eval/evaluator.cpp
  TESTS
    tests/unit/eval/test_lost.cpp
    tests/unit/eval/test_judge.cpp
    tests/unit/eval/test_rt_metrics.cpp
    tests/unit/eval/test_rt_paths.cpp
    tests/unit/eval/test_accuracy.cpp
    tests/unit/eval/test_assignment.cpp
    tests/unit/eval/test_evaluator.cpp
    tests/unit/eval/test_evaluator_paths.cpp
  DEPS
    base num geo kernel records radar services)
