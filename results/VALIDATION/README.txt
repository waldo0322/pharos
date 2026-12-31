Validation records of PHAROS v1.0.0 and v1.1.0

Scope and provenance of sections 1 to 3 (v1.0.0)
  Source tag           v1.0.0
  Source commit        b72fcfddc29946beeee7d0ce2377d80fca7305c4 (an ancestor of the tagged commit; same simulator
                       source)
  Executable SHA-256   b2f171cf567ccb0285741bcd55dacc980c55ac90a5669070e1bea104ce66ac6f
                       (the executable that produced the campaign records, also named in ../EXP-PAPER/provenance.txt)
  Unit tests           pu_radar_tests.exe of the same build
  MATLAB               26.2.0.3386108 (R2026b), Sensor Fusion and Tracking Toolbox 26.2
  Commands             PowerShell, from the repository root; $exe and $bin point at pharos.exe and at the bin
                       folder of a build of the tag (out\build\_units\<tag>\win-release\bin)

1. Detection model
  & "$bin\pu_radar_tests.exe" "[TV-RAD-018]" --success
  & "$bin\pu_radar_tests.exe" "[TV-RAD-026]" --success

  For one to five dwells, TV-RAD-018 compares required SNR from the test-side analytic implementation in
  tests/unit/radar/pdcalc_oracle.cpp with MATLAB detectability values in tests/unit/radar/tv_rad_matlab_data.hpp.
  The maximum absolute difference must be at most 0.1 dB for SW1, SW3 and SW4. The per-case bounds for SW0,
  SW1, SW3 and SW4 are 0.114, 0.019, 0.016 and 0.085 dB, each with a 0.0005 dB rounding allowance.
  Observed maximum absolute differences:
    SW0 0.113598 dB   SW1 0.0170381 dB   SW3 0.0134965 dB   SW4 0.0733097 dB
  TV-RAD-026 draws 400,000 looks per case and compares the detection rate with the analytic probability:
    case 0  Blair OR, SW3, 3 dwells, 12 dB   rate 0.664013   analytic 0.665108
    case 1  NCI,      SW3, 3 dwells, 12 dB   rate 0.833723   analytic 0.83295
    case 2  NCI,      SW4, 3 dwells, 12 dB   rate 0.960477   analytic 0.960563
    case 3  Blair OR, SW1, 2 dwells, 15 dB   rate 0.713827   analytic 0.714053
    case 4  NCI,      SW0, 5 dwells,  6 dB   rate 0.560335   analytic 0.559831
  Case 1 with more digits: 333,489 detections in 400,000 looks (0.8337225); analytic 0.83294954.

2. Single-target runs (single.toml, single_summary.py, single-summary.csv)
  & $exe --campaign results/VALIDATION/single.toml --out out/validation --threads 8
  python results/VALIDATION/single_summary.py out/validation/SINGLE out/validation/single-summary.csv

  Six benchmark trajectories (T1 to T6), three policies, 30 runs per cell, two dwells per tracking look, Swerling 3,
  no search. The second command writes one row per policy and trajectory; on the same build the file equals
  single-summary.csv here byte for byte.
    failures, n                      lost tracks and runs (Static-EDF: 0 of 180 over the six trajectories)
    rms_pos_update, rms_vel_update   RMS error at accepted tracking updates
    rms_pos_grid, rms_vel_grid       RMS error on the common 50 ms grid
    T1 position error, at accepted updates / on the grid: Static-EDF 31.27 m / 39.64 m, VKB-EDF 41.50 m / 110.86 m

3. Tracking filter against a stock reference filter (paired_ratios.csv, accuracy.csv, outcomes.csv)
  powershell -NoProfile -ExecutionPolicy Bypass -File tools/exp/tracker_replay.ps1 -Stage Build
  powershell -NoProfile -ExecutionPolicy Bypass -File tools/exp/tracker_replay.ps1 -Stage Runs
  powershell -NoProfile -ExecutionPolicy Bypass -File tools/exp/tracker_replay.ps1 -Stage Replay

  The six trajectories, run indices 0 to 19 each, master seed 1996, policy Static+EDF, logging level L3. The last
  stage needs MATLAB R2026b with the Sensor Fusion and Tracking Toolbox: it replays the measurements of every
  completed look through the stock IMM filter of the toolbox and writes the three files to results/TRACKER-REPLAY;
  with the same MATLAB release they equal the files here byte for byte.
    paired_ratios.csv   PHAROS RMSE divided by the stock filter's RMSE on the same looks, per trajectory,
                        with 95 % bootstrap intervals; the six ratios lie between 0.66 and 0.95 (position)
                        and between 0.55 and 0.82 (velocity)
    accuracy.csv        RMSE and NEES of both filters, per trajectory and segment
    outcomes.csv        one row per run: confirmation time, end state, number of looks

4. Test output of the v1.1.0 build
  Each file names the release, the Git tree of the tested sources, and the run date. Run the commands of the first
  three files from the win-release build root.
    unit_tests.txt      Catch2 prints case names, timings, and numerical checks. Run the filtered
                        .\bin\pu_*_tests.exe commands in the file header with the compact reporter.
    verify_vectors.txt  .\bin\pharos.exe --verify vectors and .\bin\pharos.exe --verify smoke
                        print a verdict per item and totals for each command.
    ctest_summary.txt   CTest lists the result and elapsed time for each of the 104 registered tests.
                        ctest -C Release -j 3 --output-on-failure
    paper_rehash.txt    The commands under "Reproduce all 1,800 runs and the paper tables" in README.md repeated both
                        paper campaigns. The file compares policy, status, and the first 16 hex digits of the digests
                        of target world, schedule, measurements, and tracks with ../EXP-PAPER/stream_hashes.csv.
                        It also names the evaluation values and the paper tables that differ.
