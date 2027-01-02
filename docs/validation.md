<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# Validation and verification report

Describes PHAROS v1.1.0.

## What this report shows

This report describes the checks behind PHAROS policy comparisons and shows how to repeat them.

**Verification** checks PHAROS against its rules, worked examples and independent calculations within the project. PHAROS matched a second scheduler on every job start compared. Repeating all 1,800 runs of the PHAROS paper reproduced the archived hash prefixes of their target worlds, schedules, measurements and tracks.

**Validation** compares individual models with outside references. Signal strength matched Table 2.2 of Blair and Watson (1996) within rounding. Detection probabilities in the test code differed from MATLAB's by less than 1e-10. Required signal-to-noise ratios differed by less than 0.12 dB. Given the same simulated measurements, PHAROS had lower overall tracking errors than a stock MATLAB filter. Most of that advantage came at track startup, within the first 10 s of each run. During maneuvers the stock filter usually had lower errors.

When a policy changes the time of an observation, it can change the measurement, the track estimate and the next request. **This [closed loop](model_guide.md#the-loop-in-one-page) as a whole has no outside reference.** The checks support comparisons under the modeled conditions. They cannot predict how often a real radar would lose a target.

The [v1.0.0 records](../results/VALIDATION/README.txt) cover detection, the comparison with the MATLAB filter and closed-loop runs with a single target. The executable used for the single-target runs also produced the [paper results](../results/EXP-PAPER/provenance.txt). The v1.1.0 records hold the test output and the comparison of all 1,800 paper runs with the archive. With v1.1.0, the three files of the filter comparison and the single-target summary match their v1.0.0 counterparts byte for byte.

## Summary of the checks

| Check | Reference | Recorded result |
|---|---|---|
| [Release tests](#how-to-rerun-a-check) | Stored inputs and expected outputs (test vectors) | `pharos.exe` ran 62 of 67 files with no failures. The other 5 ran in CTest, where all 104 entries passed. |
| [Repeatability](#repeatability-and-paper-results) | Command-line runs and archived paper results | All 3 GUI comparisons passed. In all 1,800 paper runs the hash prefixes of the target world, schedule, measurements and tracks matched. |
| [Scheduling](#scheduling) | A separate earliest-deadline-first (EDF) scheduler and the supplied policy rules | Job starts agreed in all 500 task sets. Both policy test suites passed. |
| [Scoring](#evaluation-and-statistics) | Worked examples | All 3 evaluation suites passed, including 9 recorded cases covering loss, accuracy and assignment. |
| [Target motion](#target-trajectories) | Fit to the figures and Table 6.1 of Blair and Watson (1996), plus a second solver | All 6 trajectories met the duration, path and peak acceleration limits. One (T1) needed a lower bound of −6% instead of −5% for peak acceleration. The two solvers differed by at most 1.199e-5 m in position on the 4 trajectories checked. |
| [Signal strength and pointing](#signal-strength-and-pointing) | Benchmark Table 2.2 and monopulse slope, internal beamwidth and pointing loss values | All 8 signal-to-noise ratios (SNRs) matched within rounding (0.5 dB for the first two, 0.05 dB for the rest). All 3 antenna pattern tests below passed. |
| [Detection probability in the test code](#detection-probability) | MATLAB probability and required SNR | The largest probability difference was 4.46509e-11. The largest SNR difference, 0.113598 dB for a constant echo strength (Swerling 0), met its 0.114 dB bound but exceeded the 0.1 dB limit for the other cases. |
| [Simulated detections and planning](#simulated-detections-and-planning) | The calculation checked against MATLAB, plus values computed in Python for the packaged cases | In 5 cases of 400,000 observations each, the largest rate difference was about 0.0011, consistent with sampling variation (p = 0.484969). All 16 packaged probability cases passed. |
| [Static revisit tables](#static-revisit-tables) | Archived tables and a second calculation | Regeneration and the second calculation agreed for all 4 tables. |
| [Tracking filter](#tracking-filter) | Stock MATLAB filter on shared measurements | PHAROS had lower overall errors on all 6 trajectories, mainly because of startup. Excluding the first 10 s, the stock filter had lower velocity errors on all 6. During maneuvers it had lower velocity errors on all 6 and lower position errors on 5. |
| [Single-target closed loop](#single-target-closed-loop) | Three policies compared without an outside reference | VKB+EDF lost the target in 8 of 180 runs. Static+EDF and WB+EDF lost none in 180 runs each. |

## How to rerun a check

The italic label on each rerun names what you need.

*Package.* Open PowerShell in the [unpacked Windows x64 package](../README.md#start-with-the-binary-package) and run its test vectors.

```powershell
$exe = ".\bin\pharos.exe"
& $exe --verify vectors
```

Look for [`summary rows=67 pass=62 fail=0 not_run=5 skip=0`](../results/VALIDATION/verify_vectors.txt). The [five `NOT-RUN` files](../tests/vectors/README.md#current-coverage) are `TV-ARC-005`, `TV-EXE-005`, `TV-SCN-009`, `TV-SCN-017` and `TV-VV-001`. Two CTest suites run them, and [both passed](../results/VALIDATION/ctest_summary.txt).

*Checkout.* Run scripts from the repository root with Python 3.11 or later on PATH. To use the package there, set `$exe` to the full path of `pharos.exe`.

*Build.* Set up the compiler and Catch2 as in [Build and test from source](../README.md#build-and-test-from-source). Run these commands in an x64 developer PowerShell at the repository root.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build/build.ps1 -Tag x_pub
$bin = ".\out\build\_units\x_pub\win-release\bin"
$exe = "$bin\pharos.exe"
```

Expect `100% tests passed, 0 tests failed out of 104` on a clean default build. With NumPy, SciPy and mpmath in the Python that CMake finds, two more tests run. A suite can pass with a skipped test. For example, `pu_runctx_tests` skips the [statistical part of `TV-VV-013`](spec/14_verification_validation.md#1457-deletion-statistics-versus-analytical-tables) because the [test](../tests/unit/app/test_harness_vv.cpp) cannot inject a confirmed track. For Catch2 commands, look for `All tests passed` and the requested cases.

## Repeatability and paper results

To distinguish policy effects from run-to-run variation, repeat a run and compare its [result hash](user_guide.md#determinism-and-reproducibility), which combines five stream digests (checksums). Across policies, use the [truth digest](model_guide.md#time-order-and-common-random-numbers) to check for identical trajectories. Observation times and measurements can differ.

*Package.* Run benchmark trajectory T1 with the [command-line example](user_guide.md#the-command-line). Check `DONE` for `status=OK` and a `result_hash` beginning with `9acb09f497ca5bad`.

*Build.* In the [recorded tests](../results/VALIDATION/unit_tests.txt), [repeating T1](../tests/unit/app/test_closed_loop.cpp) preserved all five digests and the result hash. The hash also stayed the same when the tests disabled the interface that lets the GUI follow a run or raised the recording level to `L3`. Changing the run index from 0 to 1 changed the measurement digest and preserved the truth digest.

The [regression test](../tests/unit/app/test_run_assembly.cpp) runs [T1, the single-arc scenario and the 100-target load scenario](user_guide.md#choose-a-starting-scenario) with both [angle conversions](model_guide.md#36-the-measurement), `BLAIR-CAL` and `BLAIR-SIGNAL`. The first 16 hex digits of all six result hashes matched the stored values.

The [GUI tests](../tests/unit/gui_engine/test_live_run.cpp) matched the command-line runs on result hashes, stream digests, random draw counts and the bytes of every log file listed in the manifest.

```powershell
& "$bin\pu_runctx_tests.exe" "[determinism],[app][monopulse]"
& "$bin\pu_gui_engine_tests.exe" "[REQ-ARC-011]~[.]"
& "$bin\pu_gui_engine_tests.exe" "[REQ-ARC-011][golden]"
```

The second command runs T1 and the arc. Allow a few minutes for the third, the overload example.

The [command-line and campaign suites passed](../results/VALIDATION/ctest_summary.txt). The [executable test](../tests/unit/cli/test_pharos_exe.cpp) compares hashes from two T1 launches and an in-process run. The [campaign test](../tests/unit/campaign/test_campaign_run.cpp) compares aggregates with one and four workers. After interrupting three workers and resuming with two, it checks aggregates and run hashes against the uninterrupted run.

```powershell
& "$bin\pu_cli_tests.exe" "pharos.exe --run SCN-BLAIR-T1 twice*"
& "$bin\pu_campaign_tests.exe" "A resumed campaign equals*"
```

*Checkout.* The [v1.0.0 paper archive](../results/EXP-PAPER/stream_hashes.csv) lists 1,800 runs, all `OK`. In both campaigns every dwell lasts 1 ms at any range, as in the paper. All 1,800 were repeated with v1.1.0. In [every run](../results/VALIDATION/paper_rehash.txt), the policy, the status and the first 16 hex digits of four digests match the archive. The digests cover the target world (`truth`), schedule (`timeline`), measurements (`meas`) and tracks (`track`).

The full result hash also covers the evaluation. From v1.1.0 on, [`NIS_MEAN`](spec/11_evaluation_metrics.md#eq-11-021) covers only the components used in each update. An evaluated range-only or angles-only update can therefore change the full result hash, as in 1,798 of the 1,800 runs. In [those 1,798 runs](../results/VALIDATION/paper_rehash.txt), the only evaluation values that changed were `sum_nis` in `targets.csv` and the numerator and value of `NIS_MEAN` in `summary.csv`. In the other two runs, these values matched v1.0.0.

The paper tables keep all their estimates. Some confidence intervals follow the [new conditions](spec/11_evaluation_metrics.md#eq-11-058) of v1.1.0. Failure causes with few failures have wider limits, and the paired difference of the largest revisit interval has none.

To check v1.0.0 or v1.0.1, use a checkout of that release. Its scripts compare full result hashes.

The [spot check](../tools/exp/paper_rehash.py) repeats only a sample. `cell30` holds all 30 runs of Static+EDF with 100 targets and search disabled, and `run0` holds run index 0 of each policy, target count and search setting. Allow a few minutes for `cell30`. Without `--mode cell30` the script also runs `run0`, which takes hours.

```powershell
python tools/exp/paper_rehash.py --mode cell30 --exe $exe
```

Expect `cell30: matched=30 mismatched=0 missing=0 total=30`. The [full procedure](../README.md#reproduce-the-paper-results) repeats all 1,800 runs.

## Scheduling

Dispatch determines how long each track waits for the antenna. Under [earliest deadline first (EDF)](model_guide.md#real-time-terms-in-radar-words), the eligible job with the earliest deadline runs next. Execution is non-preemptive. Once a job starts, no other job can interrupt it.

The [timeline test](../tests/unit/rrm/test_timeline.cpp) gives PHAROS and a second scheduler in the project the same confirmation times, periods and execution times. The second scheduler [derives its own releases and deadlines](spec/14_verification_validation.md#alg-14-5) without using the PHAROS event queue.

The [test passed](../results/VALIDATION/unit_tests.txt) on 500 random task sets of 1 to 30 tracks, each simulated for 2 s. Periods range from 100 to 500 ms in 10 ms steps. Each observation job (look) takes 1 to 5 transmit-and-receive intervals (dwells). For each job the second scheduler starts, the test finds the same job ID in PHAROS and compares track, release, deadline and start time exactly.

In the blocking test, a job holds the antenna from 0 to 5,000 µs. A job released at 1 µs with an earlier deadline must wait until 5,000 µs. Tests for ties, overload, reserved blocks and scheduled search also passed.

The [job tests](../tests/unit/rrm/test_job_rules.cpp) check the minimum revisit interval, execution time and requested utilization. The [resource manager tests](../tests/unit/rrm/test_manager.cpp) check that after a missed detection the queue contains exactly the jobs the policy left there. [Static policy tests](../tests/unit/rrm/test_edf.cpp) cover range bands, releases and EDF order.

Both policy suites [passed](../results/VALIDATION/ctest_summary.txt) on examples of the [supplied rules](policy_guide.md#the-policies-in-the-tree).

- [VKB](../tests/unit/plugins_l1/test_vkb.cpp) and [WB](../tests/unit/plugins_l1/test_wb.cpp) choose revisit intervals from predicted uncertainty.
- [TB](../tests/unit/plugins_l1/test_tb.cpp) orders jobs by priority and time balance. [MWMR](../tests/unit/plugins_l1/test_mwmr.cpp) changes revisit intervals and priorities with the estimated maneuver state.
- [DM, WEDD and WMDD](../tests/unit/plugins_l2/test_keys.cpp) rank jobs by dispatch keys. [HPEDF](../tests/unit/plugins_l2/test_hpedf.cpp) combines deadline and priority ranks.

*Build.* Run the scheduling tests and both policy suites.

```powershell
& "$bin\pu_rrm_tests.exe" "[rrm],[edf]"
& "$bin\pu_policies_l1_tests.exe"
& "$bin\pu_policies_l2_tests.exe"
```

When dispatch keys tie, the host falls back to EDF. Two tests therefore require the result hash of Static+EDF. The [first](../tests/unit/cli/test_commands.cpp) assigns equal keys on the single arc, where no tracks compete. The [second](../tests/plugin/test_workflow.py) uses equal class weights on the 100-target load scenario. Both passed. Expect one CTest pass.

```powershell
& "$bin\pu_cli_tests.exe" "[ext]"
ctest --test-dir out/build/_units/x_pub/win-release -R '^plugin_example_equal_weights$' --output-on-failure
```

## Evaluation and statistics

A late job can still yield a useful measurement. PHAROS scores [target failures](model_guide.md#39-what-the-evaluator-records) separately from deadline misses.

A [deadline test](../tests/unit/eval/test_rt_metrics.cpp) expects a deadline-miss ratio of 3/4 for six tracking jobs. One finishes on time and three go unserved past their deadlines. The count excludes a job canceled early and one whose deadline falls after run end.

The [failure tests](../tests/unit/eval/test_judge.cpp) require position-error loss (F1) to take precedence when it coincides with deletion. The [accuracy tests](../tests/unit/eval/test_accuracy.cpp) check RMS errors over updated looks and on a common time grid. The [test record](../results/VALIDATION/unit_tests.txt) shows nine passes on loss, accuracy and assignment.

The [statistical tests](../tests/unit/eval_stats/test_cp_decision.cpp) check confidence limits and stopping decisions. In 200 trials, 3 is the largest failure count with a one-sided 95% upper limit at or below 4%. Other tests cover [resampling runs](../tests/unit/eval_stats/test_bootstrap.cpp), [paired differences](../tests/unit/eval_stats/test_paired.cpp), [survival with censoring](../tests/unit/eval_stats/test_survival.cpp) and [joint tests of counts](../tests/unit/eval_stats/test_vvstat_tv.cpp).

*Build.* Expect three passes and no failures, as in the [CTest record](../results/VALIDATION/ctest_summary.txt).

```powershell
ctest --test-dir out/build/_units/x_pub/win-release -R '^pu_eval_(core|stats|stats_vvstat)_tests$' --output-on-failure
```

## Target trajectories

A turning target can move farther from its predicted position while a job waits. The six [benchmark trajectories](model_guide.md#modeled), T1 through T6, let policies encounter the same maneuvers.

PHAROS fits the trajectories to the figures and Table 6.1 of Blair and Watson (1996). The [test](../tests/unit/targets/test_blair6.cpp) measures that fit against the same sources. Every 50 ms it finds the nearest digitized point on the figure's horizontal path. Path error is the root mean square (RMS) distance without a time match.

The PHAROS columns give expected values. The test allows deviations of 0.0006 km for path RMS and 0.01 m/s² for peak acceleration. Duration must match Table 6.1 and path RMS cannot exceed 0.5 km.

| Target | Duration (s) | PHAROS path RMS (km) | PHAROS peak (m/s²) | Figure peak (m/s²) | Table 6.1 peak (m/s²) |
|---|---:|---:|---:|---:|---:|
| T1 | 165 | 0.024 | 29.398 | 29.6 | 31 |
| T2 | 150 | 0.119 | 39.374 | 38.0 | 39 |
| T3 | 145 | 0.074 | 40.356 | 40.5 | 42 |
| T4 | 185 | 0.028 | 58.840 | 57.7 | 58 |
| T5 | 182 | 0.135 | 68.651 | 67.3 | 68 |
| T6 | 188 | 0.076 | 69.260 | 68.3 | 70 |

All six trajectories [passed](../results/VALIDATION/ctest_summary.txt). Peak acceleration must be within 5% of both the figure and Table 6.1, with one exception. **T1 needs a lower bound of −6%** because its expected peak is 5.2% below the value in Table 6.1. The [difference from the original files](../registry/tgt.toml) is unknown.

To isolate numerical error, a separate Dormand-Prince solver in the project evaluates the same motion at 3,000 random times per trajectory on T1, T4, T5 and T6. All three [largest differences](../results/VALIDATION/unit_tests.txt) occurred on T6.

| Quantity | Largest absolute difference | Test limit |
|---|---:|---:|
| Position | 1.199e-5 m | 1e-4 m |
| Velocity | 3.473e-7 m/s | 1e-5 m/s |
| Acceleration | 1.392e-5 m/s² | 1e-4 m/s² |

*Build.* Expect two passing cases. They print the reconstruction metrics and solver differences.

```powershell
& "$bin\pu_targets_tests.exe" "[TV-TGT-008],[TV-TGT-003]"
```

## Signal strength and pointing

The [signal-to-noise ratio](model_guide.md#35-detection) (SNR) compares echo power with noise power. If a delayed look points away from the target, [pointing loss](model_guide.md#33-pointing-and-the-range-gate) can reduce the SNR enough to prevent detection.

The [waveform test](../tests/unit/radar/test_link_waveform.cpp) compares SNR with Table 2.2 of Blair and Watson (1996) at 100 km for a radar cross section (effective reflecting area) of 1 m². With the default link constant (`PUBLISHED`, 257.6 dB), the SNRs for all eight waveforms matched the table within rounding. For waveform 8 the test expects 17.3128 dB against 17.3 dB in the table.

Recomputing the constant from the [published radar parameters](../registry/rad.toml) gives 0.17 dB less. That value falls outside the rounding tolerance for waveforms 3 through 8.

The [radar suite passed](../results/VALIDATION/ctest_summary.txt). The [test record](../results/VALIDATION/unit_tests.txt) shows passes for the three [pattern tests](../tests/unit/radar/test_pattern.cpp) below. Beamwidth and pointing loss use internal references.

| Quantity | What the test requires |
|---|---|
| Beamwidth at half power | At broadside, perpendicular to the antenna face, the one-way and two-way widths are 2.224139° and 1.593696°. At 60° off broadside they are 4.452748° and 3.187699°. Direct and tabulated widths must each agree with these values within 1e-5°. |
| Two-way pointing loss | For the default antenna pattern (`BLAIR-PI`), a 0.8° bearing error at broadside must give a loss of 3.0348 ± 0.001 dB. |
| [Monopulse](model_guide.md#36-the-measurement) slope | Across the one-way beamwidth, the change in the monopulse ratio per radian must be within 0.2% of the benchmark slope, 48 times the cosine of the steering angle. The test covers 0°, 20°, 40° and 60°. |

*Build.* Expect two cases for the waveforms and link constants, then three for the antenna pattern.

```powershell
& "$bin\pu_radar_tests.exe" "[TV-RAD-001],[TV-RAD-002]"
& "$bin\pu_radar_tests.exe" "[TV-RAD-008],[TV-RAD-009],[TV-RAD-011]"
```

The archive contains no comparison with the benchmark's antenna pattern curves.

## Detection probability

Adding dwells to a look uses more antenna time and can raise the [probability of detection](model_guide.md#35-detection). A *look rule* combines the dwells into one decision. Noncoherent integration (`NCI`) sums their observed powers. With `BLAIR-OR`, a detection in any dwell counts.

The check has two steps. First, [tests](../tests/unit/radar/test_matlab_oracle.cpp) compare a [reference calculation](../tests/unit/radar/pdcalc_oracle.cpp) in the test code with MATLAB ([cases and tolerances](spec/14_verification_validation.md#1432-matlab-r2026b-oracle-inventory)). Other tests then compare the sensor and the probability functions used in planning with that reference.

### Reference calculation against MATLAB

For a given SNR, what is the probability of detection? Each of 132 rows of [MATLAB values](../tests/unit/radar/tv_rad_matlab_data.hpp) combines a false-alarm probability per bin decision (1e-3, 1e-6 or 1e-12), a dwell count (1, 2, 3 or 5) and one of 11 SNRs from −10 to 50 dB. Each row covers both look rules and Swerling cases 0 through 4, which describe how the echo fluctuates.

The [v1.1.0 maxima](../results/VALIDATION/unit_tests.txt) met the common limit of 1e-9 and the tighter bounds below. These bounds come from earlier results and guard against regressions. The test adds 1e-15 to each tabulated bound because MATLAB printed the probabilities with 15 digits.

| Look rule | Swerling cases | Maximum absolute probability difference | Bound |
|---|---|---:|---:|
| `NCI` | 0 through 4 | 1.13687e-13 | 1.2e-13 |
| `BLAIR-OR` | 1 and 3 | 4.46509e-11 | 4.5e-11 |
| `BLAIR-OR` | 0, 2 and 4 | 8.99281e-15 | 1e-14 |

For the inverse calculation, MATLAB's `detectability` gives 60 required SNRs for `NCI`. The inputs are four Swerling cases, detection probabilities of 0.5, 0.9 and 0.99, one to five dwells and a false-alarm probability of 1e-6 per bin decision. The test adds 0.0005 dB to each bound below because the bounds are rounded to three decimal places.

| Swerling case | Maximum absolute SNR difference (dB) | Bound (dB) |
|---:|---:|---:|
| 0 | 0.113598 | 0.114 |
| 1 | 0.0170381 | 0.019 |
| 3 | 0.0134965 | 0.016 |
| 4 | 0.0733097 | 0.085 |

All four cases met their bounds. **Swerling 0 exceeded 0.1 dB**, a limit applied only to cases 1, 3 and 4. For these inputs `detectability` uses approximations. With one dwell and a detection probability of 0.99, it gives 14.381172 dB. Solving the probability equation gives 14.494770 dB, accounting for the full 0.113598 dB gap.

*Recorded.* The checkout includes the reference values. The MATLAB scripts that generated them are external.

### Simulated detections and planning

The [sensor test](../tests/unit/radar/test_mc.cpp) places a target 100 km away at 15° elevation. It centers the beam on the target and normalizes the response there to one. The false-alarm probability is 1e-6 per bin decision. Each [rate](../results/VALIDATION/unit_tests.txt) is the fraction of 400,000 looks with a detection.

| Case | Look rule | Swerling case | Dwells | SNR per dwell (dB) | Detection rate | Analytic probability |
|---:|---|---:|---:|---:|---:|---:|
| 0 | `BLAIR-OR` | 3 | 3 | 12 | 0.664013 | 0.665108 |
| 1 | `NCI` | 3 | 3 | 12 | 0.833723 | 0.83295 |
| 2 | `NCI` | 4 | 3 | 12 | 0.960477 | 0.960563 |
| 3 | `BLAIR-OR` | 1 | 2 | 15 | 0.713827 | 0.714053 |
| 4 | `NCI` | 0 | 5 | 6 | 0.560335 | 0.559831 |

A [joint test](../tests/vvstat/vvstat_tests.cpp) of the five counts gave p = 0.484969, above the cutoff of 0.01. The differences are consistent with sampling variation.

A [larger test](../tests/unit/app/test_harness_vv.cpp) ([design and decision](spec/14_verification_validation.md#1452-look-detection-probability-versus-analytical-values)) compared sensor rates with PHAROS probabilities in 102 cases of 200,000 looks each. It covered Swerling 3 and 4, 50 to 130 km and one to five dwells. Two cases used offsets of half and one full one-way beamwidth. The lowest of four joint p-values was 0.6344.

The [probability functions](../tests/unit/radar/test_detect_pd.cpp) used in [planning](model_guide.md#detection-probability-estimate) passed on the same grid as the MATLAB comparison. The absolute error limits against the reference calculation are 1e-12 for `NCI` and 1e-10 for `BLAIR-OR`.

*Package.* In the [vector output](#how-to-rerun-a-check), look for `PASS TV-EXE-009` and `PASS TV-EXE-010`. All 12 [`NCI` cases](../tests/vectors/TV-EXE-009.toml) and 4 [`BLAIR-OR` cases](../tests/vectors/TV-EXE-010.toml) passed with a probability tolerance of 1e-13.

*Build.* Expect two cases for probability, two for required SNR and one for each sensor test. Catch2 prints the maxima, five-case rates and joint p-value as warnings.

```powershell
& "$bin\pu_radar_tests.exe" "[TV-RAD-031]"
& "$bin\pu_radar_tests.exe" "[TV-RAD-018]"
& "$bin\pu_radar_tests.exe" "[TV-RAD-026]"
& "$bin\pu_runctx_tests.exe" "[mc][TST-VV-012]"
```

## Static revisit tables

A [static revisit table](model_guide.md#real-time-terms-in-radar-words) sets how often a track requests the antenna at each estimated range. In both paper campaigns the [four static policies](user_guide.md#where-the-static-observation-periods-come-from) use the same periods and dwell counts, so changing dispatch leaves the request rule fixed.

The [calibration test](../tools/exp/test_edf_calibrate.py) regenerates the paper's ladder table and three others from [edfcal.toml](../experiments/exp_cal/edfcal.toml). Every preset and CSV file [matched](../results/VALIDATION/ctest_summary.txt) its archived copy byte for byte.

A [second calculation](../tools/python/ch15/ch15_edfcal_check.py) in the project uses 40-digit arithmetic and Swerling 3 formulas. All four tables matched exactly on periods and dwell counts. SNR agreed within 0.0001 dB and probability within 1e-6. [Calibration](spec/15_experiment_protocol.md#inf-edfcal-v1) assumes a 1 m² target at broadside. The final design point is the 1 ms dwell's receive limit, about 135.9 km. The [last band](spec/09_scheduling_algorithms.md#921-class-and-range-band-tables) also applies beyond the calibrated range.

*Checkout.* Use a full Git clone with Git on PATH to check the recorded revisions. The second command needs NumPy and mpmath available to Python in isolated mode.

```powershell
python -I -B tools/exp/test_edf_calibrate.py
python -I -B tools/python/ch15/ch15_edfcal_check.py
```

Expect `OK` from the first command and `agrees` for each table from the second. The second simulates 2,000,000 looks per band and look rule (seven bands, two rules). Look for `14 of 14` rates within two standard errors and a final `OK`.

## Tracking filter

The [tracking filter](model_guide.md#imm-mode-probabilities) estimates position and velocity. Replaying the same measurements through two filters holds observation times fixed.

[Section 14.3.7](spec/14_verification_validation.md#1437-system-level-matlab-replay) gives the method. The [replay](../results/VALIDATION/README.txt) uses seed 1996 and run indices 0 through 19 for each trajectory. Static+EDF requests one dwell per tracking look under `BLAIR-OR`. The [extraction script](../tools/exp/tracker_replay_extract.ps1) selects completed looks on the primary track.

The [script](../tools/exp/tracker_replay.m) gives MATLAB's stock interacting multiple model (IMM) filter the measurement times and uncertainties from PHAROS. Without an assigned detection the stock filter predicts without updating.

From confirmation onward, both filters are scored against truth at the same times. Each ratio in [paired_ratios.csv](../results/VALIDATION/paired_ratios.csv) is PHAROS root mean square error (RMSE) divided by stock-filter RMSE. **Ratios below 1 favor PHAROS.** The script resamples 20 whole runs in pairs 10,000 times per trajectory, pooling squared errors in each sample. The 2.5th and 97.5th percentiles give approximate 95% intervals.

| Target | Paired looks | Position RMSE ratio [95% interval] | Velocity RMSE ratio [95% interval] |
|---|---:|---:|---:|
| T1 | 3,340 | 0.896 [0.879, 0.912] | 0.729 [0.686, 0.775] |
| T2 | 3,000 | 0.711 [0.685, 0.741] | 0.622 [0.561, 0.697] |
| T3 | 2,940 | 0.945 [0.901, 0.994] | 0.806 [0.697, 0.924] |
| T4 | 3,700 | 0.943 [0.934, 0.954] | 0.733 [0.703, 0.765] |
| T5 | 3,759 | 0.863 [0.842, 0.883] | 0.823 [0.799, 0.856] |
| T6 | 3,760 | 0.658 [0.634, 0.683] | 0.549 [0.505, 0.600] |

**The overall advantage of PHAROS came mainly from startup.** The stock filter starts with the first detection without an [angle warning](spec/06_radar_sensor_model.md#eq-06-052) (`initekfimm`) and updates with each later detection, even before confirmation. If a later detection has this warning, it uses the range alone. PHAROS [fits position and velocity](model_guide.md#how-a-track-starts-and-ends) using the initial cue and eight position measurements. The first 10 s accounted for 50% to 86% of the stock filter's summed squared velocity error. Excluding them gave velocity ratios of 1.02 to 1.40 and position ratios of 0.95 to 1.07.

**During maneuvers the stock filter had lower velocity RMSE on all six trajectories and lower position RMSE on all except T6.** On T1 during maneuvers, velocity RMSE was 21.9 m/s for the stock filter and 36.5 m/s for PHAROS. In [accuracy.csv](../results/VALIDATION/accuracy.csv), `sim` denotes PHAROS and `B` the stock filter. The `manoeuvre` rows cover looks with true acceleration above 5 m/s². None occurred in the first 10 s.

Normalized estimation error squared (NEES) scales error by the filter's uncertainty. For six position and velocity components, correct calibration gives a mean of 6. A higher mean indicates that the filter understates its error. In `accuracy.csv`, `iid_lower` and `iid_upper` bound the middle 95% of sample means for independent, zero-mean Gaussian errors with the reported covariances.

- PHAROS means ranged from 4.77 to 6.51 overall and 6.11 to 12.86 during maneuvers. The [evaluator](../src/eval/evaluator.cpp) records NEES only after an update. The means omit 5 looks on T3 and 35 on T5 with no finite NEES (`n_nees` versus `n_accuracy`). All were missed detections.
- Stock filter means ranged from 9.90 to 31.30 overall and from 4.65 to 8.06 without the first 10 s.

The [120 PHAROS runs](../results/VALIDATION/outcomes.csv) had no scored failures. The stock filter was untuned. PHAROS chose the pointing and assigned detections for both filters, so the replay cannot independently test assignment or track survival.

*Build.* The [IMM tests](../tests/unit/tracker/test_imm.cpp) compare filter updates with stored results from a separate Python implementation. [All four cases passed](../results/VALIDATION/unit_tests.txt).

```powershell
& "$bin\pu_tracker_tests.exe" "[TV-TRK-006],[TV-TRK-007],*against the Python reference"
```

*MATLAB.* Use a fresh Git clone with the build prerequisites above. The [three stages](../tools/exp/tracker_replay.ps1) build under `out/tracker_replay`, record runs and replay them. Replay needs MATLAB R2026b with Sensor Fusion and Tracking Toolbox. For a nonstandard installation, add `-MatlabExe` with the full path.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/exp/tracker_replay.ps1 -Stage Build
powershell -NoProfile -ExecutionPolicy Bypass -File tools/exp/tracker_replay.ps1 -Stage Runs
powershell -NoProfile -ExecutionPolicy Bypass -File tools/exp/tracker_replay.ps1 -Stage Replay
```

Compare `paired_ratios.csv`, `accuracy.csv` and `outcomes.csv` under `results/TRACKER-REPLAY` with the files in `results/VALIDATION`. With v1.1.0 all three match byte for byte. To repeat the comparison without startup, keep rows with `time_us >= 10000000` in `out/tracker_replay/per_look.csv`.

## Single-target closed loop

In the replay both filters saw the same looks. Here the [next look depends on the track estimate](model_guide.md#from-decisions-to-outcomes). One target and no search remove competition for the antenna, isolating the choice of request rule.

The [campaign](../results/VALIDATION/single.toml) uses seed 20270601 and 30 runs per policy and trajectory. All three policies use EDF, two dwells per tracking look, `BLAIR-OR` and Swerling 3. Static+EDF uses the ladder table as a fixed baseline, although it was calibrated for `NCI`. [VKB+EDF and WB+EDF](policy_guide.md#the-policies-in-the-tree) adapt the interval to predicted uncertainty.

In [single-summary.csv](../results/VALIDATION/single-summary.csv), `mean_s` measures the spacing of tracking-look starts on the primary track. [Update RMSE](user_guide.md#target-loss-and-accuracy) (`rms_pos_update`) covers position errors after the last update of each look. Grid RMSE (`rms_pos_grid`) also covers predictions between looks on a common 50 ms grid.

| Policy | Target | Failures in 30 runs | Mean revisit interval (s) | Update RMSE (m) | Grid RMSE (m) |
|---|---|---:|---:|---:|---:|
| Static+EDF | T1 | 0 | 0.994 | 31.27 | 39.64 |
| Static+EDF | T2 | 0 | 0.999 | 29.81 | 38.61 |
| Static+EDF | T3 | 0 | 0.993 | 50.70 | 66.19 |
| Static+EDF | T4 | 0 | 1.000 | 23.55 | 28.63 |
| Static+EDF | T5 | 0 | 0.987 | 65.56 | 85.28 |
| Static+EDF | T6 | 0 | 0.998 | 31.50 | 43.13 |
| VKB+EDF | T1 | 0 | 3.732 | 41.50 | 110.86 |
| VKB+EDF | T2 | 0 | 3.636 | 38.45 | 108.72 |
| VKB+EDF | T3 | 1 | 3.671 | 66.74 | 145.83 |
| VKB+EDF | T4 | 0 | 3.282 | 25.20 | 77.59 |
| VKB+EDF | T5 | 5 | 3.431 | 94.26 | 195.47 |
| VKB+EDF | T6 | 2 | 3.406 | 40.50 | 134.31 |
| WB+EDF | T1 | 0 | 1.024 | 30.91 | 41.15 |
| WB+EDF | T2 | 0 | 0.945 | 29.71 | 41.24 |
| WB+EDF | T3 | 0 | 1.222 | 53.36 | 78.72 |
| WB+EDF | T4 | 0 | 0.844 | 22.21 | 25.64 |
| WB+EDF | T5 | 0 | 1.306 | 67.46 | 102.94 |
| WB+EDF | T6 | 0 | 0.804 | 29.16 | 42.79 |

**VKB+EDF had the longest mean revisit interval and the largest gap between grid and update RMSE on every trajectory.** In all eight failures (F2B), the tracker deleted the primary track while the target was still in coverage. The errors of the estimate exceeded the evaluator's [visibility limits](model_guide.md#39-what-the-evaluator-records).

The default accuracy sample set, `MAINTAINED`, excludes failed targets from both RMSE columns. For VKB+EDF on T3, T5 and T6, that leaves 29, 25 and 28 runs, respectively.

Thirty runs are too few to establish a failure probability at or below the [default 4% limit](user_guide.md#read-or-resume-a-campaign). Even with zero failures, the two-sided 95% Clopper-Pearson interval extends to 0.1157 (`ci_high`).

*Checkout.* Use a fresh output folder. The [script](../results/VALIDATION/single_summary.py) writes 18 rows. Expect `True` for a byte match with the archive.

```powershell
& $exe --campaign results/VALIDATION/single.toml --out out/validation --threads 8
python results/VALIDATION/single_summary.py out/validation/SINGLE out/validation/single-summary.csv
(Get-FileHash out/validation/single-summary.csv).Hash -eq (Get-FileHash results/VALIDATION/single-summary.csv).Hash
```

*Build.* The [loop tests](../tests/unit/app/test_closed_loop.cpp) require run index 0 to finish with status `OK` on all six trajectories and the single arc. For T1 they also require zero failures and follow the track from its cue through confirmation and periodic looks.

On T1 and the arc, [pointing tests](../tests/unit/app/test_l2_checks.cpp) require commanded and predicted pointing to agree bit for bit and consecutive look starts on a track to be at least 100,000 µs apart. They reconstruct pointing loss and scan gain within 1e-9 dB. The [run suite passed](../results/VALIDATION/ctest_summary.txt).

```powershell
& "$bin\pu_runctx_tests.exe" "[loop],[l2]~[mc]"
```

## What is not validated

The [model guide](model_guide.md#what-is-modeled-simplified-and-not-modeled) describes the assumptions behind these limits.

- **Tracking outcomes.** The PHAROS records do not measure how [false alarms, search detections, reacquisition or separating merged returns](model_guide.md#four-simplifications-a-radar-reader-asks-about-first) would change tracking outcomes.
- **Close targets.** [Paired tests](../tools/exp/gate_confirm.py) with one target initially 200 to 760 m behind the other compared the default [association gate](model_guide.md#37-association-and-update) with one that uses only the combined prediction and a lower threshold. In some cases the upper confidence bounds exceeded the [limits](spec/14_verification_validation.md#14512-gate-confirmation-runs) on increases in failure probability and track swaps per run. A track swap occurs when a track switches targets. The [experiment](../tests/campaigns/gate_confirm_gc3_par.toml) has no public result files.
- **Angle conversion.** No archived result shows how choosing [`BLAIR-CAL` or `BLAIR-SIGNAL`](../tests/campaigns/mono_cmp_e2.toml) changes tracking outcomes.
- **Deletion.** A target scores F2A if its first failure is deletion of its primary track while the target is still within the [beam and range gate centered on the estimate](model_guide.md#39-what-the-evaluator-records). In the 180 s [paper runs](../results/EXP-PAPER/causes.csv), the share of evaluated targets with this failure (`FAIL_F2A_FRAC`) ranged from 0.1% to 0.8% with Static revisits, 0.6% to 1.6% with VKB and 5.6% to 21% with WB.

  After a missed detection, WB can request another look just 0.1 s after the previous start if predicted uncertainty already exceeds its limit. Each missed detection lowers the [existence probability](model_guide.md#existence-probability), so three missed detections can end the track in 0.2 s even when the radar detects the target but assigns the detection to another track.

  In the [overload scenario](../scenarios/scn_overload_demo.toml) with 300 targets, each combination of policy and deletion rule had 1,199 evaluated targets across four 60 s runs (indexes 0 to 3). With `EXISTENCE`, WB+EDF had 105 failures, including 70 F2A, and Static+EDF had 31, including 2 F2A. With [`NO-UPDATE`](policy_guide.md#comparing-policies-with-different-revisit-intervals), the totals were 34 and 32 respectively, with no F2A failures in either arm.

  In overload run 0, `EXISTENCE` ended 31 WB tracks. For 23 of them the last accepted detection came from merged echoes. Ten of the 31 targets had flown straight for the full 5 s before the deletion.

  The paper runs do not isolate the effects of range, revisit period and dwell count. The [campaigns](../tests/campaigns/gate_confirm_gc6_w2_c00.toml) for that comparison have no public result files. [Section 14.5.8](spec/14_verification_validation.md#1458-quantitative-criterion-tests-false-deletion-and-deletion-delay) gives their design and limit. A [separate test](../tests/unit/tracker/test_exist.cpp) checks the rate calculated from the existence rule.
- **Echo fluctuations.** No comparison with real targets tests the fit of the Swerling models.

## Finding a test

A [model card](../src/log/model_card.cpp) lists test vectors (`validation.tv`) and test identifiers (`validation.tst`) from the registry. For example, `TV-RAD-011` in the [radar registry](../registry/rad.toml) tags the [monopulse slope test](../tests/unit/radar/test_pattern.cpp). `TST-RAD-011` also tags [other angle tests](../tests/unit/radar/test_monopulse.cpp). To run the tests with one tag, pass it to every [test program](../cmake/units) that contains a matching case, for example `& "$bin\pu_radar_tests.exe" "[TV-RAD-011]"`.

Read the assertions for expected values. [unit_tests.txt](../results/VALIDATION/unit_tests.txt) records selected cases by name. For the others, [ctest_summary.txt](../results/VALIDATION/ctest_summary.txt) shows whether the suite passed.

*Build.* List the registered tests without running them.

```powershell
ctest --test-dir out/build/_units/x_pub/win-release -N
```

Expect `Total Tests: 104` for the default build, or 106 with the three Python packages.

## Sources

- W. D. Blair and G. A. Watson (1996). *Benchmark Problem for Radar Resource Allocation and Tracking Maneuvering Targets in the Presence of ECM*.
- The MathWorks. *MATLAB R2026b*, version 26.2.0.3386108. The [detection references](../tests/unit/radar/test_matlab_oracle.cpp) use `ncx2cdf`, `marcumq` and `integral` for detection probability and `detectability` for required SNR. The [replay](../results/VALIDATION/README.txt) uses Sensor Fusion and Tracking Toolbox 26.2.
