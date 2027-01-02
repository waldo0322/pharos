<!-- SPDX-License-Identifier: CC-BY-4.0 -->
<p align="center"><img src="assets/pharos-banner.png" alt="PHAROS: an open phased-array radar simulator for real-time beam scheduling" width="820"></p>

# PHAROS

PHAROS (PHased-Array Radar Open Simulator) is an open benchmark for studying how real-time beam scheduling affects target tracking. It runs on Windows x64, with a GUI and a command line.

A single radar antenna serves one observation job at a time, and each job holds the antenna until it finishes. While a target waits for its next observation, the tracker can only predict its motion. Run different scheduling policies on the same target scenario to compare deadline misses, time between observations, and tracking failures.

An observation of a track, called a *look*, consists of one or more *dwells*. Each dwell sends one pulse and allows time for the echo to return. The [radar](docs/model_guide.md#why-dwell-length-depends-on-range) allows more time for distant targets under the same rule for every policy. A policy can choose when to request a tracking look and how many pulses to send.

![Run workspace of the PHAROS GUI: plan view with recent beam directions, track list, and beam timeline](assets/gui-run.png)

*The Run workspace during a 300-target overload scenario: the plan view with recent beam directions, the track list, and the beam timeline.*

![Results workspace of the PHAROS GUI: tracking failures by cause, deadline-miss ratio, and the beam timeline of the whole run](assets/gui-results.png)

*The Results workspace after the same run: tracking failures by cause, the deadline-miss ratio, and the beam timeline of the whole run.*

## Start with the binary package

1. Download the Windows x64 zip from the [latest release](https://github.com/waldo0322/pharos/releases/latest), unpack it, and open `bin\pharos.exe`. Select **100 targets sharing one antenna** to watch jobs compete for the antenna, or **Follow one target** to watch a single track.
2. Select **Start run** and watch the beam timeline. **Results** opens when the run finishes.
3. Select **Run again with another policy...**. PHAROS keeps the first run as baseline A and opens **Setup** for run B. Under **Scheduling policy**, change any component. This example changes **Job dispatch (L2)** from **Non-preemptive EDF (built-in)** to **Non-preemptive DM**.
4. Select **Start run B**. **Compare** opens with both runs when run B finishes.

With 100 targets, the antenna is lightly loaded and both policies meet every tracking deadline. To see deadline misses, use the 300-target scenario of the screenshots above: choose **File** → **Open scenario...**, open `scenarios/scn_overload_demo.toml`, and repeat steps 2 to 4. **Compare** marks this pair **Not comparable** because [search falls short of its declared time](docs/user_guide.md#read-the-comparison) under EDF.

For a single command-line run, open PowerShell in the package folder that contains `bin` and `scenarios`. The seed and run index select the random inputs.

```powershell
.\bin\pharos.exe --run scenarios/scn_blair_t1.toml --seed 1996 --run-index 0 --out out/run1
```

The run folder `out/run1/SCN-BLAIR-T1/s1996-r00000/` holds `summary.csv` with the metrics and `manifest.json`, whose `results.result_hash` identifies the result. The folder's `README.txt` explains every file and column, and `model_card.md` describes the models and settings.

The [user guide](docs/user_guide.md) explains the GUI, the command line, the output files, and how to compare policies fairly. The [model guide](docs/model_guide.md) follows one observation from the scheduling decision to the tracking result.

## Build and test from source

Clone the repository into a local folder that no synchronization client (such as OneDrive or Dropbox) manages. In a synchronized folder, newly built programs may start slowly or Windows may refuse to start them.

You need Python 3.11 or later on PATH and Visual Studio with the Desktop development with C++ workload, including x64 MSVC, CMake 3.26 or later and Ninja. `build.ps1` prefers Visual Studio 2022 and otherwise selects the newest installation with x64 C++ tools. It warns if the compiler differs from the reference compiler (`cl` 19.44.35228). A different compiler can produce different result hashes. In that case, the scenario tests that compare them with the reference hashes fail even if the build is sound.

Open an x64 developer PowerShell at the repository root. Once per checkout, follow [Catch2 setup](tools/build/README.md#catch2-once-per-clone) in the build guide. Then the first command below builds PHAROS and runs the default test suite.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build/build.ps1 -Tag x_pub
$exe = ".\out\build\_units\x_pub\win-release\bin\pharos.exe"
```

Here `x_pub` names a local build folder, and `$exe` stores the path to the built `pharos.exe` for the commands below. The [build guide](tools/build/README.md) describes other configurations.

## Reproduce the paper results

The PHAROS paper (see [Citation](#citation)) used [release v1.0.0](https://github.com/waldo0322/pharos/releases/tag/v1.0.0). The paper's records are in the [paper archive](results/EXP-PAPER): the tables, the result hashes of all 1,800 runs, and the reasons why some statistical estimates and comparisons were excluded. [`provenance.txt`](results/EXP-PAPER/provenance.txt) names the commit and the executable that produced them.

[Two campaigns](docs/spec/15_experiment_protocol.md#1537a-reduced-paper-campaigns) run the same grid, one with [search disabled](campaigns/exp_alg_ladder_paper.toml) and one with [search scheduled](campaigns/exp_alg_sched_paper.toml) on the same antenna as tracking. The grid has six policies at 100, 200, 300, 400, and 500 targets, with 30 runs for each policy and target count. Static+EDF requests the next observation of each track (a revisit) at the period given by a fixed table and dispatches the job with the earliest deadline. Static+WMDD, Static+TB, and Static+HPEDF change the dispatch rule. VKB+EDF and WB+EDF change the revisit rule.

Run the commands in PowerShell at the root of a clean checkout of the release you want to check, with Python 3.11 or later on PATH. Set `$exe` to the full path of `bin\pharos.exe` in the matching package or use a build of that checkout. The [release history](#release-history) lists the recorded checks.

| Release | Compare each run with the v1.0.0 archive |
|---|---|
| v1.0.0 and v1.0.1 | Use [`run_hashes.csv`](results/EXP-PAPER/run_hashes.csv) for the full result hash. |
| v1.1.0 and later | Use [`stream_hashes.csv`](results/EXP-PAPER/stream_hashes.csv) for the first 16 hex digits of each of four SHA-256 digests. These cover the target world (`truth`), schedule (`timeline`), measurements (`meas`) and tracks (`track`). |

The full result hash also covers evaluation (`eval`). From v1.1.0 on, [`NIS_MEAN` (metric 26)](docs/spec/11_evaluation_metrics.md#eq-11-021) covers only the components used in each update. A range-only or angles-only update that enters the evaluation can therefore change the result hash, as in 1,798 of the 1,800 paper runs. The paper tables do not use this metric.

The spot check repeats the 30 runs of Static+EDF at 100 targets with search disabled (`cell30`) and run index 0 of every policy and target count in both campaigns (`run0`). It defaults to 8 worker threads and took about two and a half hours on an 8-core Intel Core Ultra 7 258V.

```powershell
python tools/exp/paper_rehash.py --exe $exe
```

The script checks policy and status in both modes. From v1.1.0 on, all four stream prefixes must match. The script reports how many full result hashes match for information only. To require full hashes, pass `--archive results/EXP-PAPER/run_hashes.csv`. Expect `cell30: matched=30` and `run0: matched=60`, both with `mismatched=0 missing=0`, using the default archive for your release.

<details>
<summary>Reproduce all 1,800 runs and the paper tables</summary>

The commands run and audit both campaigns and then build the tables. Set `$runs` to a new output folder. The paper tables accept only an executable built from a clean checkout at a Git tag.

```powershell
$runs = "out/paper"
$sha = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLowerInvariant()
foreach ($kind in "ladder", "sched") {
    $fixture = "campaigns/exp_alg_${kind}_paper.toml"
    $folder = "$runs/EXP-ALG-$($kind.ToUpperInvariant())-PAPER"
    python tools/exp/campaign_check.py launch --log "$runs/launch.jsonl" --exe-sha256 $sha -- $exe --campaign $fixture --out $runs --threads 8
    if ($LASTEXITCODE) { throw "Campaign failed: $kind" }
    python tools/exp/campaign_check.py $folder --fixture $fixture --exe-sha256 $sha
    if ($LASTEXITCODE) { throw "Audit failed: $kind" }
}
python tools/exp/paper_tables.py "$runs/EXP-ALG-LADDER-PAPER" "$runs/EXP-ALG-SCHED-PAPER" --exe-sha256 $sha --launch-log "$runs/launch.jsonl" --out "$runs/tables"
if ($LASTEXITCODE) { throw "Table generation failed" }
```

Compare all 1,800 runs with the archive. For v1.1.0 and later, use the following command. It prints nothing if every record matches.

```powershell
Compare-Object (Import-Csv results/EXP-PAPER/stream_hashes.csv) (Import-Csv "$runs/tables/stream_hashes.csv") -Property campaign,world,targets,policy,cell,master_seed,run_index,status,truth,timeline,meas,track -CaseSensitive
```

For v1.0.0 and v1.0.1, compare full result hashes.

```powershell
Compare-Object (Import-Csv results/EXP-PAPER/run_hashes.csv) (Import-Csv "$runs/tables/run_hashes.csv") -Property campaign,world,targets,policy,cell,master_seed,run_index,status,result_hash -CaseSensitive
```

Tables built with v1.1.0 contain the same estimates as the archive, but the [rules for confidence intervals](docs/spec/11_evaluation_metrics.md#eq-11-058) have changed. In `causes.csv` and `search.csv`, failure causes with few failures have wider limits. In `paired.csv`, the largest revisit interval (`INTERVAL_MAX_US`) has none. `exclusions.csv` gives one reason in other words.

</details>

The [validation records](results/VALIDATION) hold the detection-model, single-target, and tracking-filter checks reported in the paper. Their [`README.txt`](results/VALIDATION/README.txt) lists the commands that reproduce them, and the [validation and verification report](docs/validation.md) explains the results.

## Try your own scheduling policy

A scheduling policy can act in three layers: L1 requests observations, L2 dispatches eligible jobs, and L3 controls admission and resources. After [building from source](#build-and-test-from-source), run the command below at the repository root. It generates an L2 policy that gives priority to jobs with a higher class weight.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/new_policy.ps1 -Name demo -Layers L2
```

The function `key()` in `src/plugins/ext_demo/ext_demo.cpp` gives each eligible job a key, and the job with the smallest key runs first. To give shorter jobs priority, replace the return statement of `key()` with this line.

```cpp
return DispatchKey{static_cast<double>(job.exec_us), 0.0};
```

Then the command below builds the policy and compares it with Static+EDF on the same scenario, seed, and run index. In the table it prints, the row `Candidate - baseline` shows the differences in the metrics.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/try_policy.ps1 -Name demo -Tag x_pub
```

For the other layers, run `new_policy.ps1` again to generate a policy with empty hooks under a new name, for example with `-Name demo2 -From template -Layers L1,L3`. The [policy guide](docs/policy_guide.md) explains the plug-in API with complete examples for L1, L2, and L3. The [plug-in API 1.1 header](include/pharos/plugin_api.hpp) and the [policy template](src/plugins/_template/README.md) describe the interfaces.

## Release history

| Release | Changes | Result hashes |
|---|---|---|
| v1.1.0 | By default a tracking dwell now lasts 1, 1.5, or 2 ms depending on the predicted range of the target, by the same rule for every policy. Removed the scheduler options `FAST`, `SKIP`, and `CATCHUP`, because these decisions belong to the policy. Policies can be compiled from a folder outside the checkout. Corrected time-balance scheduling with adaptive revisit intervals, campaign confidence intervals, the checks before two runs are ranked, and `NIS_MEAN`. A 60 s simulation with 360 targets takes about 40% less CPU time than with v1.0.1. Read the [release notes](https://github.com/waldo0322/pharos/releases/tag/v1.1.0) before you rerun an existing scenario. | In all 1,800 paper runs, the first 16 hex digits of each hash for the target world, schedule, measurements, and tracks match the v1.0.0 archive ([record](results/VALIDATION/paper_rehash.txt)). The full result hash can change with `NIS_MEAN`. |
| v1.0.1 | Fixed intermittent crashes when changing the output folder or the policy. Stopped map views from changing size during playback, and made display time advance more smoothly with many targets. Corrected program texts, test references in the registry, and tools. Added calibration records and test output under `results/`. | Same as v1.0.0 in the [spot check](https://github.com/waldo0322/pharos/blob/v1.0.1/results/VALIDATION/paper_rehash.txt) |
| v1.0.0 | First public release. | [Full hashes](results/EXP-PAPER/run_hashes.csv) for all 1,800 paper runs and [stream prefixes](results/EXP-PAPER/stream_hashes.csv) for comparison with v1.1.0 and later |

## Source tree

| Folder | Contents |
|---|---|
| `assets/` | Images shown in this README |
| `campaigns/` | Experiment grids of policies, target counts, and repeated runs |
| `cmake/` | Build rules for units, plug-ins, and deployment |
| `docs/` | User guide, model guide, policy guide, validation report, and the published parts of the design specification (`spec/`) |
| `experiments/` | Inputs for calibrating static observation periods |
| `include/` | Public C++ headers for policy authors |
| `presets/` | Settings shared across scenarios |
| `registry/` | Model and policy definitions, parameters, and variants |
| `results/` | Paper records (`EXP-PAPER/`), validation records (`VALIDATION/`), and calibration records of the static observation periods (`EXP-CAL/`) |
| `scenarios/` | Target workloads and run settings |
| `schemas/` | Configuration, manifest, and output column definitions |
| `src/` | Simulator, GUI, and scheduling policies |
| `tests/` | Unit tests, test scenarios, and reference vectors |
| `third_party/` | Bundled dependencies and fonts |
| `tools/` | Build, policy authoring, and experiment scripts |
| `LICENSES/` | License text for the documentation files |

In source comments, registry files, and model cards, identifiers such as CH08 8.3, EQ-06-059, and TV-RRM-031 refer to sections, equations, and test vectors of the PHAROS design specification. Its [document guide](docs/spec/00_document_guide.md) lists the chapters and explains how to look up an identifier.

## License

The code and first-party data use the [MIT license](LICENSE). The documentation files marked `SPDX-License-Identifier: CC-BY-4.0`, including this README, use the [Creative Commons Attribution 4.0 International license](LICENSES/CC-BY-4.0.txt). Bundled third-party components retain their [own licenses](THIRD_PARTY_NOTICES).

## Citation

PHAROS is developed by Jinsoo Park. If you use PHAROS in your work, cite the paper:

> Jinsoo Park, Wonyeong Lee, and Jinkyu Lee, "PHAROS: Phased-Array Radar Open Simulator for Real-Time Beam Scheduling," manuscript under review, 2026.

```bibtex
@unpublished{park2026pharos,
  author = {Jinsoo Park and Wonyeong Lee and Jinkyu Lee},
  title  = {{PHAROS}: Phased-Array Radar Open Simulator for Real-Time Beam Scheduling},
  note   = {Manuscript under review},
  year   = {2026}
}
```

## Contact

Jinsoo Park, [waldo0322@gmail.com](mailto:waldo0322@gmail.com). Questions, bug reports, and collaboration inquiries are welcome.
