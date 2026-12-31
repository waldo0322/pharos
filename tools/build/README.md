<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# Building and testing on Windows

Clone the repository into a local folder that no synchronization client (such as OneDrive or Dropbox) manages. In a synchronized folder, newly built programs may start slowly or Windows may refuse to start them.

Run the commands in PowerShell from the repository root. The [build script](build.ps1) opens the x64 Visual Studio developer shell and runs CMake from the system drive root. Each build unit has a definition in `cmake/units/`.

## Toolchain

| Tool | Version | Build setting |
|---|---|---|
| Visual Studio 2022 | MSVC v143 14.44 for x64 (`cl` 19.44.35228) | Install the Desktop development with C++ workload. The build prefers Visual Studio 2022, then the newest installation with x64 C++ tools. |
| Ninja | 1.12.1 | Use the copy bundled with Visual Studio. |
| CMake | 3.31.6-msvc6 | Use CMake 3.26 or later. Visual Studio includes a copy. |
| Windows PowerShell | 5.1 | Runs the build scripts. |
| Python | CPython 3.11 or later | The default registry checks use the standard library. |

`build.ps1` prints the Visual Studio path and compiler version. It warns if the compiler differs from the reference compiler (`cl` 19.44.35228). A different compiler can produce different result hashes. In that case, the scenario tests that compare them with the reference hashes fail even if the build is sound. If the compiler path or version differs from the one cached in a build tree, choose a new `-Tag`.

Use `win-release` for a Release build with the static runtime (`/MT`). Use `win-ci` to treat compiler warnings as errors. The `win-debug` preset uses the debug runtime (`/MTd`). Linking its tests requires a matching Debug build of Catch2.

## Catch2 (once per clone)

Open an x64 developer PowerShell for Visual Studio 2022 at the repository root. Build the bundled Catch2 3.8.1 with C++20 and the Release static runtime. The commands install it under `out/_deps/catch2`, where PHAROS looks for it.

```powershell
$repo = (Get-Location).Path
Push-Location C:\
cmake -S "$repo/third_party/catch2" -B "$repo/out/_deps/_catch2_build" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CXX_COMPILER=cl.exe" -DCMAKE_CXX_STANDARD=20 -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DCATCH_INSTALL_DOCS=OFF "-DCMAKE_INSTALL_PREFIX=$repo/out/_deps/catch2"
cmake --build "$repo/out/_deps/_catch2_build" --parallel 8
cmake --install "$repo/out/_deps/_catch2_build"
Pop-Location
```

If `build.ps1` reports a 32-bit Catch2 install, remove `out/_deps/catch2` and `out/_deps/_catch2_build` and repeat these commands in an x64 shell.

## Build

Build all units in the order listed in [units.txt](units.txt) and run their tests.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build\build.ps1 -Tag all -Preset win-release
```

To build part of the tree, pass `-Units` with dependencies first. This example builds through the [test vector pipeline](../../cmake/units/tv_pipeline.cmake).

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build\build.ps1 -Tag x_vectors -Preset win-release -Units "base;num;geo;kernel;serial;records;registry;config;platform;services;targets;radar;tracker;rrm;policies_l2;policies_l1;logs;manifest;eval_core;eval_stats;scenario;runctx;campaign;tv_pipeline"
```

The build directory is `out\build\_units\<Tag>\<Preset>`. Give concurrent builds separate tags. After moving a checkout, choose a new tag or pass `-Fresh` to delete and recreate the tagged build directory.

| Build option | Use |
|---|---|
| `-Jobs <n>` | Set the number of parallel compile jobs. The default is 4. |
| `-Target <name>` | Build a single CMake target and its dependencies. |
| `-TestRegex <regex>` | Run tests whose CTest names match the expression. |
| `-NoTest` | Skip the test run after building. |
| `-Define "NAME=VALUE,NAME2=VALUE2"` | Set CMake cache entries for this build directory. |
| `-Policies "C:\one;D:\two"` | Compile [policy folders](../../docs/policy_guide.md#keep-a-policy-in-a-folder-of-its-own) outside the checkout. Requires Python 3.11 or later even with registry checks off. Omit the option to drop all folders. |
| `-Incremental` | Skip configuration when the build paths, unit list, policy folders and compiler include prefix match the cache and no new definitions are supplied. |

CMake enables the registry's Python checks by default (`PILOT_REGISTRY_PY=ON`). They compare the configuration schema and published specification tables with their sources, verify the registry and run the [registry self-test](../registry/README.md#self-test). Use `-Define "Python3_EXECUTABLE=<path>"` to select an interpreter or `-Define "PILOT_REGISTRY_PY=OFF"` to skip these checks.

An engine build records the commit, exact tag if present, and dirty flag in `generated/build_info.hpp` under the build directory. An exported tree can supply the commit and tag on separate lines in `SOURCE_COMMIT`. Run `pharos.exe` with `--version` to see the recorded values.

## Adding a policy

Follow the [policy example](../../README.md#try-your-own-scheduling-policy) to generate a dispatch policy based on `ext_classfp`. The generator writes the source, a README, and a registration test. It registers the policy in `registry/alg.toml` and `cmake/ExtensionPolicies.cmake`. Pass `-Tag all` to `tools/plugin/try_policy.ps1` to reuse the whole-tree build above. The [template guide](../../src/plugins/_template/README.md) covers roles, layers, and removal.

## Tests

From a developer PowerShell, list the tests in the release build, then run them. The second command prints the output of any failed test.

```powershell
ctest --test-dir out\build\_units\all\win-release -N
ctest --test-dir out\build\_units\all\win-release --output-on-failure
```

| CTest name | What it checks |
|---|---|
| [`pu_tracker_th_tests`](../../tests/unit/tracker/test_gate_bypass.cpp) | The tracker's gate-bypass hook. |
| [`pu_runctx_th_tests`](../../tests/unit/tracker/test_candidate_reduction.cpp) | Cases tagged `[TST-TRK-013]` check a 300-target fixture and compare track assignments with reduced and exhaustive candidate sets. |
| `pu_tv_pipeline_th_tests` | The scenario generator's candidate groups against [TV-SCN-009.toml](../../tests/vectors/TV-SCN-009.toml). |
| [`pu_exp_edfcal_tests`](../../tools/exp/test_edf_calibrate.py) | The shared calibration presets used by the standard scenarios. |

CTest registers two more tests when Python 3.11 or later can import NumPy, SciPy and mpmath. [`pu_tv_emitter_field_counts`](../../tools/vv/test_tvlib.py) checks case counts and field names for selected vectors from each emitter and tests time rounding and `--only` selection. [`pu_tv_reference_rows`](../../tools/python/ch11/test_ref_stat_rows.py) checks boundary cases of the independent calculation of campaign tables. The C++ vector tests run independently of these Python packages.

## Executables

The whole-tree release build writes three programs to `out\build\_units\all\win-release\bin\`.

| Program | Use |
|---|---|
| `pharos.exe` | Run commands or start it without arguments to open the simulator GUI. |
| `pharos_gui_engine.exe` | Open the same GUI or run its hidden-window self-test with `--self-test <dir>`. |
| `pharos_gui.exe` | Open the GUI with demonstration data. |

The programs find their data in the parent of `bin\`. The [staging target](../../cmake/SimStage.cmake) copies the runtime data and test fixtures there and creates `gui\` for settings. Keep those folders alongside `bin\` when moving a build. Use the GUI to replay a saved run. To regenerate its model card, pass `--model-card <run_dir>` to `pharos.exe`.

## Run bundle

To run PHAROS on another Windows x64 PC, package the release build in a new folder and check the bundle.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build\bundle.ps1 -Tag all -Preset win-release -Out out\bundle\release
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build\bundle_check.ps1 -Bundle out\bundle\release -ExpectHash 9acb09f497ca5bad
```

The bundle contains `bin\pharos.exe`, staged data, an empty `gui\` folder, the license, third-party notices, and a `README.txt`. The bundle script warns if staged data differ from the source tree. It rejects an executable that contains the path to the repository or user profile.

Use `-BuildDir <directory>` to package a staged build outside the default build tree. For a release, rebuild after tagging the commit. Create the Windows x64 zip from the checked bundle using the tag reported by its executable.

```powershell
$bundle = (Resolve-Path 'out/bundle/release').Path
$version = ConvertFrom-StringData ((& "$bundle/bin/pharos.exe" --version) -join "`n")
$tag = $version.'tool.code.tag'
if ($tag -notmatch '^v[0-9]+\.[0-9]+\.[0-9]+$' -or $version.'tool.code.dirty' -ne 'false') { throw 'Rebuild the clean release tag.' }
$zip = Join-Path (Split-Path $bundle) "pharos-$($tag.Substring(1))-windows-x64.zip"
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory($bundle, $zip)
```

The check script copies the bundle to a temporary folder, validates and runs the Blair T1 scenario, and compares its result hash with the prefix in `-ExpectHash`. It runs `--verify` from another working directory and removes the temporary copy. To include the hidden-window GUI test, pass `-GuiSelfTest` to `bundle.ps1` when creating the bundle. Pass `-OpenWindow` to `bundle_check.ps1` to also check that the main GUI opens and saves its settings.

To check the engine directly from the repository root, use a fresh output folder for the run.

```powershell
.\out\build\_units\all\win-release\bin\pharos.exe --validate scenarios\scn_load_base.toml
.\out\build\_units\all\win-release\bin\pharos.exe --run scenarios\scn_blair_t1.toml --out out\run1
```

Validation exits with code 0. It prints a cell summary and any minimum-separation warnings, then reports the warning count in `summary cells=1 errors=0 warnings=<count>`.

Blair T1 defaults to seed 1996 and run index 0. Its `out\run1\SCN-BLAIR-T1\s1996-r00000\DONE` file records `status=OK` and `result_hash=9acb09f497ca5bad205c66f414ab8d3b8bfba034e6b9ac362f87c8ad87d01a36`.
