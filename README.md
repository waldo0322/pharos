<!-- SPDX-License-Identifier: CC-BY-4.0 -->
<p align="center"><img src="assets/pharos-banner.png" alt="PHAROS: an open phased-array radar simulator for real-time beam scheduling" width="820"></p>

# PHAROS

PHAROS (PHased-Array Radar Open Simulator) is an open benchmark for studying how real-time beam scheduling affects target tracking. It runs on Windows x64, with a GUI and a command line.

A single radar beam serves one observation job at a time, and each job holds the beam until it finishes. While a target waits for its next observation, the tracker can only predict its motion. Run different scheduling policies on the same target scenario to compare deadline misses, time between observations, and tracking failures.

![Run workspace of the PHAROS GUI: plan view with recent beam directions, track table, and beam timeline](assets/gui-run.png)

*The Run workspace during a 300-target overload scenario: the plan view with recent beam directions, the track table, and the beam timeline.*

![Results workspace of the PHAROS GUI: tracking failures by cause, deadline-miss ratio, and the beam timeline of the whole run](assets/gui-results.png)

*The Results workspace after the same run: tracking failures by cause, the deadline-miss ratio, and the beam timeline of the whole run.*

## Start with the binary package

1. Download the Windows x64 zip from the [latest release](https://github.com/waldo0322/pharos/releases/latest), unpack it, and open `bin/pharos.exe`. Choose **100 targets sharing one beam** to watch jobs compete for the beam, or **Follow one target** to follow an individual track.
2. Select **Start run** and watch the beam timeline. **Results** opens when the run finishes.
3. Select **Run again with another policy...**. PHAROS keeps the first run as A and opens **Setup** for run B. Under **Scheduling policy**, change any component. This example changes **Job dispatch (L2)** from **Non-preemptive EDF (built-in)** to **Non-preemptive DM**.
4. Select **Start run B**. **Compare** opens with both runs when run B finishes.

In this example the beam is lightly loaded, and both policies meet every tracking deadline. For a comparison with deadline misses, choose **File** → **Open scenario...**, open `scenarios/scn_overload_demo.toml`, the 300-target scenario of the screenshots above, and repeat steps 2 to 4.

For a single command-line run, open PowerShell in the package folder that contains `bin` and `scenarios`. The seed and run index select the random inputs.

```powershell
.\bin\pharos.exe --run scenarios/scn_blair_t1.toml --seed 1996 --run-index 0 --out out/run1
```

The run folder `out/run1/SCN-BLAIR-T1/s1996-r00000/` holds `summary.csv` with the metrics and `manifest.json`, whose `results.result_hash` identifies the result. Its `README.txt` explains every file and column, and `model_card.md` describes the models and settings.

## Build and test from source

You need Visual Studio 2022 with the Desktop development with C++ workload, including x64 MSVC v143 14.44 and the bundled CMake and Ninja, and Python 3.11 or later on PATH. The reference result hashes were produced with this compiler build (`cl` 19.44.35228), so the default test suite checks the compiler version, and that check fails with any other compiler. If several Visual Studio versions are installed, `build.ps1` uses the newest one that has the x64 C++ tools.

Open an x64 developer PowerShell at the source root. Once per checkout, follow [Catch2 setup](tools/build/README.md#catch2-once-per-clone) in the build guide. Then build PHAROS and run the default test suite.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build/build.ps1 -Tag x_pub
$exe = ".\out\build\_units\x_pub\win-release\bin\pharos.exe"
```

Here `x_pub` names a local build folder, and `$exe` stores the path to the built `pharos.exe` for the commands below. The [build guide](tools/build/README.md) describes other configurations.

## Reproduce the paper results

The PHAROS paper (see [Citation](#citation)) used [release v1.0.0](https://github.com/waldo0322/pharos/releases/tag/v1.0.0). Its records are in the [paper archive](results/EXP-PAPER): the tables, the result hashes of all 1,800 runs, and the reasons why some estimates and comparisons were excluded. [`provenance.txt`](results/EXP-PAPER/provenance.txt) names the commit and the executable that produced them.

Two campaigns run the same grid, one with [search disabled](campaigns/exp_alg_ladder_paper.toml) and one with [search scheduled](campaigns/exp_alg_sched_paper.toml) on the same beam: six policies at 100, 200, 300, 400, and 500 targets, with 30 runs for each policy and target count. Static+EDF requests the next observation of each track (a revisit) at an interval from a fixed table and dispatches the job with the earliest deadline. Static+WMDD, Static+TB, and Static+HPEDF change the dispatch rule. VKB+EDF and WB+EDF change the revisit rule.

Run the commands below in PowerShell at the root of a clean checkout of the v1.0.0 source, with Python 3.11 or later on PATH. Set `$exe` to the full path of `bin\pharos.exe` in the v1.0.0 package, or use a build of that checkout. For a later release, the [release history](#release-history) says whether it passed the spot check below. Repeating a run on the same platform gives the same result hash, so the checks compare your hashes with the archive.

For a spot check, rerun a sample of the runs. The script uses 8 worker threads. On an 8-core Intel Core Ultra 7 258V, it took about two and a half hours.

```powershell
python tools/exp/paper_rehash.py --exe $exe
```

The script compares the policy, status, and result hash of each rerun with the archive. Expect `cell30: matched=30` for the 30 runs of Static+EDF at 100 targets with search disabled, and `run0: matched=60` for run index 0 of every policy and target count in both campaigns, both with `mismatched=0 missing=0`.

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

Then compare the 1,800 run records with the archive. The command prints nothing if every record matches.

```powershell
Compare-Object (Import-Csv results/EXP-PAPER/run_hashes.csv) (Import-Csv "$runs/tables/run_hashes.csv") -Property campaign,world,targets,policy,cell,master_seed,run_index,status,result_hash -CaseSensitive
```

</details>

The [validation records](results/VALIDATION) hold the detection-model, single-target, and tracking-filter checks reported in the paper. Their [`README.txt`](results/VALIDATION/README.txt) lists the commands.

## Try your own scheduling policy

A scheduling policy can act in three layers: L1 requests observations, L2 dispatches ready jobs, and L3 controls admission and resources. This example adds an L2 policy. After the build above, run the command below at the source root. It generates a policy that gives priority to jobs with a higher class weight.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/new_policy.ps1 -Name demo -Layers L2
```

Among the jobs that can start, the one with the smallest key runs first. To give shorter jobs priority, replace the return statement of `key()` in `src/plugins/ext_demo/ext_demo.cpp` with this line.

```cpp
return DispatchKey{static_cast<double>(job.exec_us), 0.0};
```

Then build the policy and compare it with Static+EDF on the same scenario, seed, and run index. The row `Candidate - baseline` shows the differences in the metrics.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/try_policy.ps1 -Name demo -Tag x_pub
```

For the other layers, generate a policy with empty hooks under a new name, for example `-Name demo2 -From template -Layers L1,L3`. The [API 1.0 header](include/pharos/plugin_api.hpp) and the [policy template](src/plugins/_template/README.md) describe the interfaces.

## Release history

| Release | Changes | Result hashes |
|---|---|---|
| v1.0.1 | Fixed intermittent crashes when changing the output folder or the policy. Map views keep a steady size during playback, and display time advances more smoothly with many targets. Corrected program texts, test references in the registry, and tools. Added calibration records and test output under `results/`. | Same as v1.0.0 in the [spot check](results/VALIDATION/paper_rehash.txt) |
| v1.0.0 | First public release. | Reference: the [hashes of the 1,800 paper runs](results/EXP-PAPER/run_hashes.csv) |

## Source tree

| Folder | Contents |
|---|---|
| `assets/` | Images shown in this README |
| `campaigns/` | Experiment grids of policies, target counts, and repeated runs |
| `cmake/` | Build rules for units, plug-ins, and deployment |
| `experiments/` | Inputs for calibrating static observation periods |
| `include/` | Public C++ headers for policy authors |
| `presets/` | Settings shared across scenarios |
| `registry/` | Model and policy definitions, parameters, and variants |
| `scenarios/` | Target workloads and run settings |
| `schemas/` | Configuration, manifest, and output column definitions |
| `src/` | Simulator, GUI, and scheduling policies |
| `tests/` | Unit tests, test scenarios, and reference vectors |
| `third_party/` | Bundled dependencies and fonts |
| `tools/` | Build, policy authoring, and experiment scripts |
| `results/` | Paper records (`EXP-PAPER/`), validation records (`VALIDATION/`), and calibration records of the static observation periods (`EXP-CAL/`) |
| `LICENSES/` | License text for the documentation files |

In source comments, registry files, and model cards, identifiers such as CH08 8.3, EQ-06-059, and TV-RRM-031 refer to sections, equations, and test vectors of the PHAROS design specification.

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
