<!-- SPDX-License-Identifier: CC-BY-4.0 -->
<p align="center"><img src="assets/pharos-banner.png" alt="PHAROS: an open phased-array radar simulator for real-time beam scheduling" width="820"></p>

# PHAROS

PHAROS (PHased-Array Radar Open Simulator) is a Windows C++20 benchmark for studying how real-time scheduling affects target tracking.
A single radar beam serves one observation job at a time, and each job holds the beam until it finishes. Run different policies on the same target scenario to compare deadline misses, time between observations, and tracking failures.

![Run workspace of the PHAROS GUI: plan view with beam looks, track table, and beam timeline](assets/gui-run.png)

*The Run workspace during a 300-target overload scenario: the plan view with beam looks, the track table, and the beam timeline.*

![Results workspace of the PHAROS GUI: tracking failures by cause, deadline-miss ratio, and the beam timeline of the whole run](assets/gui-results.png)

*The Results workspace after the same run: tracking failures by cause, the deadline-miss ratio, and the beam timeline of the whole run.*

## Start with the binary package

1. Download the Windows x64 zip attached to the v1.0.0 release on GitHub, unpack it, and open `bin/pharos.exe`. Choose **100 targets sharing one beam** to watch jobs compete for the beam, or **Follow one target** to follow an individual track.
2. Select **Start run**. Watch the beam timeline, then open **Results** when the run finishes.
3. Select **Run again with another policy...**, choose a different dispatch policy, and start the second run. When it finishes, view the two runs in **Compare**. If the second run's results are still on screen, open the comparison from there.

For a single command-line run, open PowerShell in the unpacked folder. The seed and run index select the random inputs.

```powershell
.\bin\pharos.exe --run scenarios/scn_blair_t1.toml --seed 1996 --run-index 0 --out out/run1
```

Find `results.result_hash` in `out/run1/SCN-BLAIR-T1/s1996-r00000/manifest.json`. Until the design specification and user guides appear in a later release, each successful run includes a file and column guide (`README.txt`) and a description of its models and settings (`model_card.md`).

## Build and test from source

Install Visual Studio 2022 with Desktop development with C++, x64 MSVC v143 14.44 (`cl` 19.44.35228; with any other compiler build the default suite fails its toolchain check), the bundled CMake and Ninja, and Python 3.11 or later on PATH. `build.ps1` uses the newest installed Visual Studio, so a newer Visual Studio beside 2022 changes the compiler and the toolchain check of the default suite fails. Open an x64 developer PowerShell at the source root. Once per copy, build and install the bundled Catch2 dependency.

```powershell
$repo = (Get-Location).Path
Push-Location C:\
cmake -S "$repo/third_party/catch2" -B "$repo/out/_deps/_catch2_build" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CXX_COMPILER=cl.exe" -DCMAKE_CXX_STANDARD=20 -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DCATCH_INSTALL_DOCS=OFF "-DCMAKE_INSTALL_PREFIX=$repo/out/_deps/catch2"
cmake --build "$repo/out/_deps/_catch2_build" --parallel 8
cmake --install "$repo/out/_deps/_catch2_build"
Pop-Location
```

Build all units and run the default test suite. The build tag names a local build directory. See the [build guide](tools/build/README.md) for other configurations.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build/build.ps1 -Tag x_pub
$exe = ".\out\build\_units\x_pub\win-release\bin\pharos.exe"
```

## Reproduce the paper results

Use the unmodified `v1.0.0` inputs. From the source root, point `$exe` at the packaged executable or use the build above from a clean checkout of the tag. The audit excludes runs from dirty or untagged builds. On the same platform and build, the same executable, resolved scenario, seed, and run index give the same result hash. For a different machine or compiler, check the hashes directly. The manifest records the compiler and build options.

The campaigns use the same grid with [search disabled](campaigns/exp_alg_ladder_paper.toml) and [search scheduled](campaigns/exp_alg_sched_paper.toml). Each crosses six policies with five target counts (100, 200, 300, 400, 500), giving 30 cells per campaign and 30 runs per cell, or 1,800 runs in total. Static+EDF uses static revisit requests and EDF dispatch. Static+WMDD, Static+TB, and Static+HPEDF change the dispatch rule. VKB+EDF and WB+EDF change the revisit rule. Campaign arm names use a hyphen in place of the plus sign, as in `Static-EDF`.

For a spot check, run `python tools/exp/paper_rehash.py --exe $exe`. It compares the policy, status, and full SHA-256 result hash for all 30 runs of the 100-target Static+EDF cell with search disabled, then for run index 0 of every cell in both campaigns.

For the full experiment, use a new output directory. The launch log records both commands and the executable digest. Stop if any command reports an error.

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
```

Compare all runs against the [paper archive](results/EXP-PAPER). An empty comparison means all rows match. To repeat the spot check on these outputs, use `python tools/exp/paper_rehash.py --existing $runs --archive results/EXP-PAPER/run_hashes.csv`.

```powershell
Compare-Object (Import-Csv results/EXP-PAPER/run_hashes.csv) (Import-Csv "$runs/tables/run_hashes.csv") -Property campaign,world,targets,policy,cell,master_seed,run_index,status,result_hash -CaseSensitive
```

The archive contains the paper tables, `run_hashes.csv`, the eligibility ledger `exclusions.csv`, and the inventory `files.csv`. The table command also writes `provenance.txt` with the source revision and the executable, input, and run-ledger hashes.

The [validation records](results/VALIDATION) hold the detection-model, single-target, and tracking-filter checks reported in the paper. The `README.txt` there lists the commands.

The records in this repository were produced by an executable built from commit `b72fcfddc299`. The archived `provenance.txt` names that commit and the SHA-256 of that executable; its `source_tag` line records the tag as it stood when the campaign ran, before the tag moved to the release commit. The packaged executable of the `v1.0.0` release is built from commit `76d490fcd75d`, which adds the program icon and a contact line in the About dialog. The other later commits add only the records, a license text, README text and images, and a correction to one experiment script (`tools/exp/tracker_replay.ps1`), so the simulator source is the same in all of them. The packaged executable gives the same result hashes as the recorded one, which the spot check above verifies.

## Try your own scheduling policy

In a working copy, generate a dispatch policy from the class-weight example. Edit `key()` in `src/plugins/ext_demo/ext_demo.cpp`. The smallest key runs first. For example, return `DispatchKey{static_cast<double>(job.exec_us), 0.0}` to try shortest execution time first.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/new_policy.ps1 -Name demo -Layers L2
# Edit src/plugins/ext_demo/ext_demo.cpp here.
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/try_policy.ps1 -Name demo -Tag x_pub
```

The second command builds the policy and prints its differences from Static+EDF on the same scenario, seed, and run index. L1 requests observations, L2 dispatches ready jobs, and L3 controls admission and resources. Use `-Layers` for separate interfaces or `-Roles` for hooks on one policy object. See the [API 1.0 header](include/pharos/plugin_api.hpp) and [policy template](src/plugins/_template/README.md).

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
| `results/` | Published campaign records and tables under `EXP-PAPER/`, validation records under `VALIDATION/` |
| `LICENSES/` | License text for the documentation files |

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

Report the release tag (v1.0.0) with the citation.

## Contact

Jinsoo Park, [waldo0322@gmail.com](mailto:waldo0322@gmail.com). Questions, bug reports, and collaboration inquiries are welcome.
