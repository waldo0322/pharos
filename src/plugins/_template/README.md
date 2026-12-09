<!-- SPDX-License-Identifier: MIT -->
<!-- src/plugins/_template/README.md -- skeleton of the definition file of an extension plugin (00 0.6.5) -->
# ALG-EXT-TEMPLATE-v1 Template of an extension plugin

From the repository root, create, compare and remove a local policy in an x64 developer PowerShell:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/new_policy.ps1 -Name demo2 -Roles L1,L3
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/try_policy.ps1 -Name demo2 -Baseline ALG-EDF-v1 -Scenario scenarios/scn_blair_t1.toml
$build = "out/build/_units/x_try_policy/win-release"
cmake --build $build --target pu_rrm_tests
ctest --test-dir $build -R '^plugin_ext_demo2$' --output-on-failure
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/new_policy.ps1 -Remove demo2
```

`demo2` and `ext_demo2` both create `src/plugins/ext_demo2/ext_demo2.cpp`, ID `ALG-EXT-DEMO2-v1`,
short name `DEMO2`, and parameter prefix `alg.ext_demo2.`. An explicit `-Id` changes the ID and its
parameter prefix. The generator also writes a Catch2 registration test and links its ID to the registry's
`validation.tst`. The commands above build and run that test before removing the policy.

- **Unified hooks** (`-Roles`, Python `--roles`). Pick any nonempty subset of L1, L2 and L3, each once.
  Both a PowerShell array and a comma list work. The skeleton in `policy.cpp.in` implements `IPlugin` and
  `IPolicy`. Each generated event hook has a matching subscription and receives one `PolicyContext`.
  Within any subscribed hook, L1 can request revisits and edit pending jobs, and L3 can decide admission
  or shed tracks. For L2, the host calls `key` at dispatch with a `ReadContext`.
  Update the event mask and the registration test when adding or removing hooks.
- **Layer hooks** (`-Layers`, Python `--layers`). The skeleton in `template.cpp` implements the separate
  interfaces for the selected layers. Omitting both selectors keeps this workflow. The default example
  owns L2 and dispatches by class weight. `-From template` starts with empty hooks and defaults to all
  three layers. In either interface, `-From example` supplies class-weight dispatch when L2 is selected.
- **Composition.** A run needs one L1 owner. `try_policy` replaces every baseline plug-in whose roles
  overlap the candidate's, retains compatible owners, and supplies `ALG-EDF-v1` if L1 is still missing.
  The host supplies dispatch when L2 is unowned. L3 is optional. A newly generated L1 requests no
  tracking jobs until you implement its hooks, so its tracking deadline-miss rate is undefined.

Document the following properties of your policy.

- Purpose: what the policy decides and where its rule comes from (publication, or your own design).
- Layer: L1 revisit, L2 dispatch (key or select mode) and/or L3 admission (CH08 8.6.1). With L2 or L3 only, name the
  L1 plugin it runs with, for example ALG-EDF-v1.
- Rule: the decision in terms of the plugin API (`TrackView`, `JobView`, `LookOutcome`, the planning functions), with
  the equations it uses.
- Host jobs: how INIT, CONFIRM and SEARCH jobs are treated (they compete with the same L2 key, CH08 8.2.1).
- Variant: STANDARD (only). Parameters `alg.<s>.<key>` with type, unit, default and range; decision kinds, counters,
  random numbers and permissions (K, SHED, REJECT).
- Plugin API: 1.0 or later.
- State when the policy gives the same result as an existing policy. Test that condition first.
