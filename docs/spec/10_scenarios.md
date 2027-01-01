<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 10 Scenario specification

Describes PHAROS v1.1.0.

A scenario describes the targets a radar observes and the settings for observing them. A campaign repeats a scenario with different settings. For example, it can give two scheduling policies the same targets.

1. **Inputs.** The scenario file can name presets, each a reusable set of values. A campaign supplies overrides for each combination of settings, a *cell*. The command line can override individual values.
2. **Resolved configuration.** PHAROS combines these inputs, fills in defaults and checks the settings together. `config.resolved.toml` gives the value of each setting in use, including the instructions for generating targets.
3. **Resolved scenario.** PHAROS uses the master seed and the run index, which numbers the repetitions, to generate any random motion and target groups. In `scenario.resolved.toml` each target has its own trajectory.
4. **Run.** With these targets and settings the simulator schedules observation jobs on the antenna and scores the results. [CH12](12_logs_manifest.md) defines the files it records.

**Example.** This complete scenario specifies a single target by its distance from the radar, altitude, speed and mean radar cross section (`rcs_mean_m2`), a measure of how strongly it reflects radar signals. The [default policy](09_scheduling_algorithms.md#92-default-policy) uses the estimated distance to look up the observation period and the number of *dwells* per observation. A dwell is one transmit-and-receive interval.

```toml
[meta] # Identify this scenario and its file format.
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-ONE-ARC"

[run] # Simulate 180 seconds with a fixed seed.
master_seed = 17
end_us = 180_000_000

[models] # Disable search jobs and reserved search time.
MDL-RRM-SEARCH-v1 = "NONE"

[alg.edf.aircraft] # Use a one-second period and one dwell at every range.
band_edges_m = [0.0]
period_us = [1_000_000]
k = [1]

[[target]] # Start one target on an arc 90 km from the radar.
name = "a1"
kind = "AIRCRAFT-ARC"
rcs_mean_m2 = 1.0
arc.slant_range_m = 90_000.0
arc.alt_m = 5_000.0
arc.speed_mps = 280.0
```

Run the file with `--run <file> --out <folder>`, then find `a1` in both resolved files of the run folder. The configuration retains `arc.slant_range_m`, while the scenario gives the initial position and motion segments that produce the arc.

| What you want to know | Section |
|---|---|
| Which files and symbols describe one run? | [10.0](#100-scope-and-reading-guide) |
| Which setting wins, when does a key apply and what does a hash identify? | [10.1](#inf-config-v1) |
| Where does a key go and what values can it take? | [10.2](#102-top-level-structure) |
| How do I specify a target or group? | [10.3](#103-target-definition-schema) |
| How does a group become individual targets? | [10.4](#mdl-scn-mixgen-v1) |
| Why did validation report this message and how is load estimated? | [10.5.2](#1052-rule-list) and [10.5.4](#1054-load-estimate-eq-10-018-eq-10-019) |
| Which scenarios are supplied and where are the examples? | [10.6](#106-standard-scenarios) and [10.7](#107-example-files) |
| Which cells and run indices does a campaign use? | [10.8](#inf-campaign-v1) |
| Which tests check these rules? | [10.9](#109-test-vectors-and-test-summary) |

## 10.0 Scope and reading guide

### 10.0.1 Model items in this chapter

The [registry](../../registry/) describes each model, algorithm and file format as an *item*. Five [registry items](../../registry/scn.toml) have their definitions in this chapter.

| Item | What it decides | Section |
|---|---|---|
| [INF-CONFIG-v1](#inf-config-v1) | Which values the run uses and how to write and identify them | [10.1](#101-file-format-inf-config-v1) and [10.2](#102-top-level-structure) |
| [MDL-SCN-ARC-v1](#mdl-scn-arc-v1) | Which motion segments describe a constant-range arc | [10.3.4](#1034-aircraft-arc-mdl-scn-arc-v1) |
| [MDL-SCN-MIXGEN-v1](#mdl-scn-mixgen-v1) | Which targets each group supplies | [10.4](#104-generator-and-resolved-scenario-mdl-scn-mixgen-v1) |
| [MDL-SCN-MINSEP-v1](#mdl-scn-minsep-v1) | Whether two targets come too close together | [10.5](#105-validation-rules-and-minimum-separation-mdl-scn-minsep-v1) |
| [INF-CAMPAIGN-v1](#inf-campaign-v1) | Which combinations to run and which repetitions to add after the first stage | [10.8](#108-campaign-files-inf-campaign-v1) |

### 10.0.2 Symbols

| Symbol | Meaning | Unit |
|---|---|---|
| $`\mathcal C,\mathcal S`$ | Resolved configuration and resolved scenario | — |
| $`M,r`$ | Master seed and run index for the [random streams](03_execution_semantics.md#36-purpose-codes-and-crn-keys) | — |
| $`c`$ | Campaign cell, numbered from zero | — |
| $`R_1,R_2`$ | Initial and maximum total numbers of runs per [campaign cell](#1084-two-stage-seed-expansion-eq-10-022) | — |
| $`H_{cfg},H_{scn}`$ | [Cell hash and scenario hash](#eq-10-003), recorded as `config.hash_cell` and `config.hash_scenario` | — |
| $`T_{end},t_{spawn}`$ | Run end and target spawn time, both measured from run start | µs |
| $`g,m`$ | Group index in file order and member index within that group, both from zero | — |
| $`N_{rd}`$ | Maximum number of attempts to generate one group member | — |
| $`E_{min}`$ | Minimum spawn elevation for a generated member, converted from `scenario.min_elev_deg` | rad |
| $`s_a,a_{arc},A_0`$ | Arc distance, lateral acceleration along the arc and initial azimuth | m, m/s², rad |
| $`\kappa,k_\kappa,w`$ | Track class, its declared dwell count and the waveform ID shared by all classes | — |
| $`\Delta_g,\mathcal G_i`$ | Time step for scenario checks and set of check times for target $`i`$ | µs |
| $`n_r`$ | Number of range bins in the minimum separation test | — |
| $`\hat U_{scn}(t)`$ | Estimated fraction of beam time demanded at time $`t`$ | — |
| $`\rho_s`$ | [Nominal share of beam time for search](08_resource_management.md#eq-08-025) | — |

Times on the run timeline and durations in `_us` fields are integer microseconds. [CH00 0.8](00_document_guide.md#08-units-and-numeric-notation) lists unit suffixes.

### 10.0.3 File types and terms

For an experiment file, `meta.kind` identifies the input. For a scenario, `meta.resolution` distinguishes the two resolved files from an ordinary input.

| File | How to recognize it | Contents |
|---|---|---|
| Scenario | `SCENARIO`, resolution omitted or `NONE` | The settings and declarations for one run or the base of a campaign. |
| Preset | `PRESET` | Settings shared by scenarios that list the preset in `meta.presets`. |
| Campaign | `CAMPAIGN` | A base scenario, a seed, the settings to vary and the comparisons to make. |
| `config.resolved.toml` | `SCENARIO`, `CONFIG` | $`\mathcal C`$ before target generation. |
| `scenario.resolved.toml` | `SCENARIO`, `FULL` | $`\mathcal S`$ after expanding the target declarations. |

A **configuration tree** is the hierarchy of tables, arrays and values in a file or in the combined settings. Each table associates names (keys) with values. A [configuration path](#1013-configuration-paths-and-selectors) names a location in the tree.

PHAROS checks a scenario in four [stages](#1015-resolution-stages). S0 parses each input and S1 checks it against the [schema](#1017-schema-definition-and-file), the list of permitted keys with their types and ranges. S2 checks the combined configuration and S3 checks the resulting scenario. A message starts with a class and a rule, as in `E-CFG CFG_RANGE`. The class identifies a configuration error (`E-CFG`), a resource or internal failure (`E-RES`), a failed file operation (`E-IO`) or a warning (`W-` prefix).

An **explicit target** has its own `[[target]]` entry. A **template** specifies a target's motion by an [arc](#mdl-scn-arc-v1) or a [benchmark trajectory](#1032-blair-preset) selected by name from [built-in tables](../../src/world/target/blair6.cpp). A [target group](#1037-target-group-schema) describes a population from which PHAROS samples individual targets. A [redraw](#1042-acceptance-checks-and-redraws-eq-10-015) takes another sample after a failed acceptance check.

## 10.1 File format (INF-CONFIG-v1)

<a id="inf-config-v1"></a>
### INF-CONFIG-v1 Configuration syntax, resolution, validation, and hashes

**The last assignment wins.** Command-line assignments take precedence over the campaign cell. The cell overrides the scenario, which in turn overrides its presets. [Defaults](#1014-resolution-order-eq-10-001) fill the gaps. The resulting choices help determine [whether the run counts as standard](#1016-variant-selection-exploratory-flags-and-purpose).

PHAROS checks each input before merging it, so a value of the wrong type can fail even if another input replaces it. [Algorithm 10.1](#alg-10-1) gives the order of the checks.

### 10.1.1 Syntax

Scenario, preset and campaign files use TOML 1.0.0 [B] ([Preston-Werner, Gedam et al. (2021)](C_references.md#toml-v1)), encoded as UTF-8 with LF or CRLF line endings. The [TOML parser](../../third_party/tomlplusplus/include/toml++/impl/parser.inl) applies these rules at S0.

| Input | S0 result |
|---|---|
| UTF-8 byte-order mark (`EF BB BF`) at the start | `E-CFG CFG_BOM` at line 1, column 1. Parse the rest and count the three bytes in first-line columns. |
| Duplicate definition, conflicting tables such as `[target]` followed by `[[target]]`, or other syntax error | `E-CFG CFG_TOML_SYNTAX`. Stop parsing that file at the first such error. |
| Integer | A signed 64-bit value. Overflow gives `E-CFG CFG_TOML_SYNTAX`. |
| Floating-point value | A binary64 value. A nonzero literal that rounds to zero (`1e-400`) or a decimal real longer than 128 characters excluding the leading sign and digit separators gives `E-CFG CFG_TOML_SYNTAX`. Overflow (`1e400`) gives `E-CFG CFG_FORBIDDEN_TYPE`. |
| `inf` or `nan` with or without a sign, offset or local date-time, local date or local time | `E-CFG CFG_FORBIDDEN_TYPE` for each occurrence in the parsed tree. |

**Names and values.** S1 matches decoded key names case-sensitively. Ordinary names must match `[A-Za-z0-9_-]+` even when quoted, or S1 treats them as [unknown keys](#1017-schema-definition-and-file). The [model table](#1016-variant-selection-exploratory-flags-and-purpose) and [test settings](#1021-section-table) have separate checks. [CH00 0.7](00_document_guide.md#07-parameter-tables) lists the values that fit each type. A type mismatch gives `E-CFG CFG_TYPE` and an unlisted enumeration string gives `E-CFG CFG_ENUM`.

### 10.1.2 Metadata table `[meta]` and file locations

Each input declares its [file kind](#1003-file-types-and-terms) and [format version](#10110-schema-version-metaformat_version) in `[meta]`. The role in which PHAROS reads the file determines the required kind. For example, `--run` expects `SCENARIO` even if the file name ends in `preset.toml`.

A missing, non-string or mismatched `meta.kind` gives `E-CFG CFG_FILE_KIND`. If `[meta]` is absent, the header check reports only `E-CFG CFG_FILE_KIND` and skips the version check. S1 still checks the other sections.

| Reference | Where PHAROS looks |
|---|---|
| Scenario or campaign on the command line | The supplied path. |
| `campaign.base` | A relative path starts in the campaign file's directory. |
| Name `p` in `meta.presets` | Look for `presets/p.toml` first in the scenario file's directory, then in the **package folder** that contains `bin` (`deploy root` in messages). Check both locations if distinct. For a source build the second root is the build directory. |

If supplied, `meta.presets` must be a list of distinct preset names matching `[a-z0-9_]+`. Lookup visits the first occurrence of each well-formed name in list order. S1 reports `E-CFG CFG_RANGE` for a pattern failure or repetition.

PHAROS takes the first readable copy unless both are readable and their **file bytes** differ. In that case it reports `E-CFG CFG_PRESET_AMBIGUOUS` and parses neither. With no readable copy it reports `E-CFG CFG_PRESET_NOT_FOUND`.

### 10.1.3 Configuration paths and selectors

A campaign override or `--set` uses a path from the root of the configuration tree. Each dot leads into a table. A selector in brackets chooses a target or group by its `name`. The examples include a *track class*, which groups targets with shared tracking settings, and a *plug-in*, which supplies part or all of a scheduling policy.

```text
path     := segment ("." segment)*
segment  := name ["[" selector "]"]
name     := [A-Za-z0-9_-]+
selector := [A-Za-z][A-Za-z0-9_-]{0,31}
```

| Form | Example | What it selects |
|---|---|---|
| Global key | `run.end_us` | Run end time |
| Model choice | `models.MDL-RRM-SEARCH-v1` | Search variant for the run |
| Track class | `track_class.aircraft.weight` | Weight for class `aircraft` |
| Plug-in | `alg.tb.level_host` | Parameter `level_host` of `ALG-TB-v1` |
| Plug-in and class | `alg.edf.aircraft.period_us` | Entire array of periods for that class |
| Explicit target | `target[a1].arc.alt_m` | Arc altitude of `a1` in the opening example |
| Target group | `target_group[ac].count` | Member count of group `ac` in [the load scenario](../../scenarios/scn_load_base.toml) |

The [plug-in prefix](00_document_guide.md#07-parameter-tables) comes from the algorithm ID. A class name replaces `*` in the schema. For the schema lookup, remove selectors, so `target[a1].arc.alt_m` uses `target.arc.alt_m`.

Only the first segment can have a selector, and only `target` and `target_group` take one. The name must match exactly one element at the time of the assignment. A path may add a field or create intermediate tables, but it cannot pass through a scalar, index an array by number, or create, delete or replace a whole target or group. Path and selection failures at merge give `E-CFG CFG_PATH`.

A `--set` argument has the form `<path>=<value>`. PHAROS splits it at the first `=`, keeps the path unchanged and parses the value as TOML, so the quotes in `models.MDL-RRM-SEARCH-v1='NONE'` are part of the argument.

**PowerShell example.** With the opening scenario saved as `arc.toml` in the package folder, the outer double quotes group the argument for the shell.

```powershell
.\bin\pharos.exe --validate .\arc.toml --set "models.MDL-RRM-SEARCH-v1='NONE'"
```

### 10.1.4 Resolution order (EQ-10-001)

The table follows `track_class.aircraft.weight` from the weakest layer to the strongest. A preset changes the default and the command line overrides the preset.

| Layer | Source | Order within the layer | Weight after this layer |
|---|---|---|---|
| $`\mathcal L_1`$ | Registry and schema | Supply defaults where needed after the merge | `1.0` |
| $`\mathcal L_2`$ | Presets | In `meta.presets` order, here one preset with `weight = 2.0` | `2.0` |
| $`\mathcal L_3`$ | Scenario | One file, here with no weight | `2.0` |
| $`\mathcal L_4`$ | [Campaign cell](#inf-campaign-v1) | Common assignments, selected arm, axes in file order and keys within each axis. None sets the weight here. | `2.0` |
| $`\mathcal L_5`$ | Command line | `--set` arguments from left to right, here `--set track_class.aircraft.weight=5.0` | `5.0` |

<a id="eq-10-001"></a>
**EQ-10-001 Resolution order** [A] so that one experiment can override shared settings (ADR-0013)

```math
D=\mathcal L_2\oplus\mathcal L_3\oplus\mathcal L_4\oplus\mathcal L_5,
\qquad \mathcal C=\mathrm{fill}_{M,r}(\mathcal L_1,D).
```

$`D`$ holds the merged declarations. At each $`\oplus`$, merge two tables recursively by key. For any other pair the right value replaces the left, including a whole array. For example, assigning `k = [2]` over `k = [1, 1]` leaves one band value. The same rule applies within a layer. An absent layer contributes nothing.

Here $`\mathrm{fill}_{M,r}`$ denotes the remaining work of [stage S2](#alg-10-1), including the choice of applicable defaults and the insertion of the seed and run index.

Only the scenario supplies the resolved `[meta]` and creates targets and groups. Layers 4 and 5 can change target and group fields through [selectors](#1013-configuration-paths-and-selectors). A preset's metadata is limited to `kind`, `format_version`, `title` and `description`, so a preset cannot include another preset. Assignments to `meta` in layers 4 and 5, and forbidden preset sections or keys, give `E-CFG CFG_SECTION_NOT_ALLOWED`.

**Seed and run index.** Only the scenario can declare `run.master_seed` and `run.index`. For a single run, `--seed` and `--run-index` replace the file values after the values are checked. A campaign supplies its own $`M`$ and $`r`$ ([CH03 3.6.2](03_execution_semantics.md#362-run-indices-and-cells)). A missing seed gives `E-CFG CFG_REQUIRED`.

### 10.1.5 Resolution stages

| Stage | Work | Known on success | Example errors |
|---|---|---|---|
| S0, syntax | Read the files and parse the `--set` values | Typed TOML inputs | `E-CFG CFG_TOML_SYNTAX`, `E-CFG CFG_FORBIDDEN_TYPE` |
| S1, schema | Check file roles, lookups, keys and values | Individually checked inputs | `E-CFG CFG_PRESET_NOT_FOUND`, `E-CFG CFG_TYPE`, `E-CFG CFG_RANGE` |
| S2, configuration | Merge, fill and check combinations | $`\mathcal C`$, explicit target IDs and $`H_{cfg}`$ | `E-CFG CFG_PATH`, `E-CFG CFG_MODEL_ID`, `E-CFG CFG_REQUIRED`, `E-CFG CFG_COMBINATION` |
| S3, scenario | Resolve trajectories, check the scenario and estimate load | $`\mathcal S`$, $`H_{scn}`$ and any load estimate | `E-CFG SCN_NO_TARGET`, `E-CFG SCN_TRACK_CLASS` |

**Startup.** Before reading any input, PHAROS checks its embedded registry, schema and [registered plug-ins](08_resource_management.md#865-determinism-registration-and-versions), stopping with exit code 1 on `E-RES REGISTRY_EMBEDDED`, `E-RES SCHEMA_EMBEDDED` or `E-RES SELF_CHECK`.

<a id="alg-10-1"></a>
**Algorithm 10.1 Resolving one scenario or one campaign cell**

The [resolver](../../src/core/config/resolve.cpp) proceeds to the next stage only if the current one has no errors. [Campaign preparation](#1086-execution-and-resumption) runs steps 1–8 for each cell. [Message order](#1051-validation-stages-and-ordering) can differ from the order of the checks.

1. **Read the scenario.** An unreadable file ends resolution immediately with `E-CFG CFG_TOML_SYNTAX`. Otherwise record its path and the SHA-256 digest of its bytes, then [parse it](#1011-syntax). A successful S0 parse starts [preset lookup](#1012-metadata-table-meta-and-file-locations) unless `meta.resolution` is `CONFIG` or `FULL`. Record the path and digest of each preset found and parse it, saving lookup errors for S1.
2. **Parse every `--set`**, even after a parse error. A bad TOML value gives an S0 error, while a missing `=` gives `E-CFG CFG_PATH` deferred to S2. If S0 failed, return only S0 messages.
3. **Check the [schema](#1017-schema-definition-and-file).** S1 checks the scenario, adds any lookup errors, then checks the presets, cell assignments and `--set` arguments in that order, even for settings later replaced or inactive. It leaves malformed paths for S2. In `[models]` or an assignment to `models` or one of its entries, S1 checks only that the choices are strings. If S1 fails, discard deferred S2 errors and stop.
4. **Merge the declarations** in [layer order](#eq-10-001). On a path error, report it and continue with the next assignment. From the winning strings [select variants](#1016-variant-selection-exploratory-flags-and-purpose), then expand [track class inheritance](#1025-track_classclass).
5. **Fill the [active keys](#1016a-used-items-and-active-keys).** Determine which items and classes the run uses, fill the settings for those items and known classes, then insert $`M`$ and $`r`$.
6. **Check the combination.** Assign [explicit target IDs](#1036-assigning-targetids-eq-10-006), then check spawn times, fixed arrays, combinations, constraints between keys, the search grid and the bin count under the [validation rules](#1052-rule-list).
7. **Apply the [test settings](#1021-section-table) and check the plug-ins.** Even after an earlier S2 error, apply the [plug-in checks](08_resource_management.md#865-determinism-registration-and-versions) and [combination rules](08_resource_management.md#8163-e-cfg-combinations), including the final ordering of `policy.plugins`. Any error now ends resolution without $`\mathcal C`$.
8. **Finish S2.** Determine the [exploratory reasons](#1016-variant-selection-exploratory-flags-and-purpose), sort the explicit targets by ID, compute the [cell hash](#eq-10-003) and return the resolved configuration and sorted messages.
9. **Resolve the scenario.** Compute the [beamwidth table](06_radar_sensor_model.md#mdl-rad-pattern-v1). If one of its nodes has no half-power point, report `E-CFG CFG_COMBINATION` and stop. If the input lists neither targets nor groups, report `E-CFG SCN_NO_TARGET` unless it [already contains the result of target expansion](#1018-writing-resolved-files-in-canonical-form). Process the explicit targets, check separation among those accepted, then [generate the groups](#mdl-scn-mixgen-v1). A failed target need not prevent checks on others. Compute the [load estimate](#1054-load-estimate-eq-10-018-eq-10-019) where available, order the targets by ID and form the [resolved scenario](#1044-resolved-scenario-output) and its hash. Include any S3 exploratory reason.
10. **Run assembly.** After S3 succeeds, each model checks its settings, including [limits outside the schema](#1017-schema-definition-and-file). Run assembly also checks that each target has a [correlation time](05_target_models.md#mdl-tgt-rcscorr-v1) if the radar cross section model needs one. A setting error counts as S2 and a target error as S3.

[Validation with `--validate`](#reading-validate) includes run assembly without writing run files.

**Execution.** Both `--run` and `--campaign` first create the output root if needed (`E-IO OUTPUT_ROOT` on failure). A campaign run reuses its cell through S2 and inserts the run's seed and index. After S2 or an earlier rejection, PHAROS determines the [run folder](12_logs_manifest.md#1211-paths). The run stops here if it lacks a usable ID or seed, or if an existing folder may not be replaced.

PHAROS writes `config.resolved.toml` before S3 and `scenario.resolved.toml` after successful run assembly, then [enqueues the initial events](03_execution_semantics.md#332-initial-enqueue-order). A failed write of either file aborts with `E-IO FILE_WRITE`. [CH12 12.1.3](12_logs_manifest.md#1213-completion-and-done) gives the files left by a rejection or stop.

### 10.1.6 Variant selection, exploratory flags, and purpose

**Does a run count as standard?** A *standard* run has no exploratory reason. A run with at least one reason is *exploratory* and can still finish and be scored as usual. The settings below can add reasons.

**Variant selection.** A variant is a named choice for a registry item. For example, `MDL-RRM-SEARCH-v1 = "NONE"` in `[models]` disables [search](08_resource_management.md#mdl-rrm-search-v1). Unless the resolved-file rule below applies, each `ACTIVE` item starts with its registry default. One choice applies to the whole run.

**Dwell selection.** After merging all declarations and before filling active keys, use the winning `MDL-RAD-DWELL-v1` choice if present. Otherwise use `BY-RANGE` for an ordinary scenario and `BLAIR` for a file with `meta.resolution` equal to `CONFIG` or `FULL`. This preserves the fixed duration of resolved files from v1.0.1 and earlier, even when `meta.resolved_from` is empty. Always write the selected variant to both resolved files.

S2 checks each surviving entry in `[models]`, even for an unused item. The ID must name an `ACTIVE` item and the name must select an implemented variant, even if it is the only one. The first failure for an entry gives `E-CFG CFG_MODEL_ID`. PHAROS continues with the other entries.

The resolved `[models]` lists exactly the used items with a choice of variants, including choices supplied by default. Naming the sole variant of a used item changes neither the resolved configuration nor its hash and produces no warning. A valid explicit choice for an unused item follows the [inactive-key rule](#1016a-used-items-and-active-keys).

**Exploratory reasons.** The resolution compares the variants in use and the values present in $`\mathcal C`$ with their registry and schema definitions. A key's `layer` gives its role, such as `REFERENCE` for a model setting with a comparison value. Its `class` can mark the key itself or individual values as experimental or for validation only.

| Reason | Condition | Example |
|---|---|---|
| `EXPERIMENTAL_VARIANT` | An experimental variant or enumeration value is in use, or an experimental key has no applicable default or differs from it. S3 also adds this reason for a [benchmark trajectory on curved Earth](#1032-blair-preset). | `models.MDL-RAD-FA-v1 = "ON"` enables false alarms. |
| `REFERENCE_CHANGED` | A `REFERENCE` value differs from its comparison value, unless it contains an enumeration value marked experimental or for validation only. | `radar.dwell_time_us = 1100` changes the default of 1,000 µs. |
| `VALIDATION_VARIANT` | A validation variant or enumeration value is in use outside `VALIDATION` and `TEST`. | `tracker.imm.mixing = "ZERO-FILL"` in an `EXPERIMENT`. |

The [user guide](../user_guide.md#what-a-change-does-to-the-standing-of-a-run) explains what a mark says about a run and how to read it. [CH00 0.7](00_document_guide.md#07-parameter-tables) shows how the classes of a key and its values combine.

`--allow-unknown-keys`, `oracle.enabled = true` and `plugins.error_mode = "LENIENT"` add reasons of their own. [CH12 12.7.4](12_logs_manifest.md#1274-exploratory-classification) gives the order in `flags.exploratory_reasons` and two checks of the registry entries.

**Comparison values.** S2 compares each value with its applicable default by exact typed equality, matching array entries in order and table members by name. A key without a comparison value adds no reference change.

- **Track class.** Compare each resolved setting with its registry value for that class. If the class has no registry value, use the value for `aircraft`, the only predefined class. This comparison is independent of `inherit`. A plug-in class key uses its own schema default.
- **Target or group.** Each element uses the defaults selected by its own declarations. For a target field passed on by a group, the comparison uses the default for `AIRCRAFT-RANDOM`.

**Purpose.** The scenario's `meta.purpose` enters both the [cell and scenario hashes](#eq-10-003). It determines when validation choices contribute a reason and which settings a scenario admits.

| `meta.purpose` | Reason for a validation choice | Additional rule |
|---|---|---|
| `EXPERIMENT` (default) | `VALIDATION_VARIANT` | — |
| `DEMO` | `VALIDATION_VARIANT` | `oracle.enabled = true` gives `E-CFG CFG_COMBINATION`. |
| `VALIDATION` | None | — |
| `TEST` | None | Admits [test settings](#1021-section-table). |

### 10.1.6a Used items and active keys

**Example.** Selecting a model determines which keys can affect the run. In the opening file, change the search choice to `SCHEDULED` and add the following table as a new section.

```toml
[search]
frame_us = 1_000_000
dwells_per_frame = 100
```

The search model now needs both values. Omitting `frame_us` gives `E-CFG CFG_REQUIRED`, while `phase_us` takes its default of zero.

Changing the search choice back to `NONE` while keeping the table makes its two keys inactive. S2 warns about them and leaves them out of $`\mathcal C`$. The model is still used and `search.weight` still takes its default of `1.0` because it applies to all variants.

A **conditional default** depends on another setting. For `a1`, `cue_range_rule` defaults to `"PD-LEVEL"`, so `cue_pd` defaults to 0.9. PHAROS uses this detection probability to compute the [cue range](#1038-cue-range-rule-pd-level-eq-10-013), the slant range (straight-line distance from the radar) within which the radar can receive the first position report (*cue*). Choosing `DECLARED` instead requires `cue_range_m`.

**From an item to a value.** PHAROS decides which settings are needed before generation so that a missing input can be diagnosed from the declarations alone [A] (ADR-1001). All conditions use the merged declarations after class inheritance, together with the selected variants and applicable defaults. The steps refer to [schema fields](#1017-schema-definition-and-file) such as `item`, `variants` and `default_if`.

1. **Used items.** The set $`U`$ contains `ACTIVE` items whose [result impact](00_document_guide.md#063-model-items-versions-and-variants) is not `ORACLE` and whose registry condition `used_if` holds. A [resolved input after target expansion](#1018-writing-resolved-files-in-canonical-form) also keeps an eligible item named in its original `[models]` if its condition would hold with other targets or groups, since expansion can remove the declarations that selected the item. The other parts of the condition, such as `plugin`, still apply.
2. **Active keys.** A key's own `used_if` replaces the item test. Otherwise at least one item in its `item` list must belong to $`U`$. In either case `variants` must contain `*` or the selected variant of the **first** listed item. Conditions on use inspect the whole configuration.
3. **Value.** For an active metadata, global, plug-in, target or group key, use the declaration if present. Otherwise take the first matching `default_if`, then `default` if none matches. With no value, report `E-CFG CFG_REQUIRED` if `required_if` holds, or if the key has no default, conditional default or requirement condition and is not optional. Otherwise omit it. S3 checks whether an active field applies to the particular [target kind](#1031-common-fields-and-time-origin) or [group](#1037-target-group-schema).
4. **Inactive declarations.** S2 removes each declared inactive leaf with `W-CFGINACTIVE CFG_INACTIVE_KEY`, including unused class and plug-in settings. Defaults and copies introduced by inheritance give no warning. Removed values contribute no bytes to $`H_{cfg}`$.

**Special defaults.** An omitted active `track_mgmt.p0` takes the [confirmation probability default](07_tracker_track_management.md#775-existence-probability-at-confirmation), written as `0.999999999999`. The sections on [track classes](#1025-track_classclass), [plug-in settings](#1024-models-policy-and-algs), [benchmark targets](#1032-blair-preset), [arc turns](#mdl-scn-arc-v1) and [groups](#1037-target-group-schema) give the other special cases.

**Condition language.** The registry and schema use the same grammar for `used_if`, `required_if` and `default_if`. The spaces in quotes are literal. `and` binds more tightly than `or`. `ID` is a registry item ID, restricted to an algorithm for `plugin`. `VARIANT` and `KIND` match `[A-Z][A-Z0-9]*(-[A-Z0-9]+)*`. `PATH` has one or more dot-separated components matching `[a-z][a-z0-9_]*`. `VALUE` is a nonempty printable ASCII token without spaces. `INT` consists of 1 to 18 decimal digits.

```text
cond := term (" or " term)*
term := atom (" and " atom)*
atom := "always" | "variant " ID " = " VARIANT | "variant " ID " != " VARIANT
      | "plugin " ID | "class AIRCRAFT" | "kind " KIND | "group"
      | "key " PATH " = " VALUE | "declared " PATH | "undeclared " PATH
      | "explicit >= " INT
```

- `always` is true. `variant` compares the selected name for the ID, and `plugin` tests membership in `policy.plugins`.
- `class AIRCRAFT` matches any explicit target of the four [target kinds](#1031-common-fields-and-time-origin) or a group of kind `AIRCRAFT`, even one with `count = 0`. `group` tests for at least one group declaration. `kind` and `explicit >=` test only explicit targets, respectively for at least one of that kind and for a minimum number of entries.
- `key` compares a declaration or its applicable default with the token, as text for strings, booleans and integers and numerically for reals. Arrays and tables never match.
- `declared` tests presence before filling, so a default does not count. `undeclared` reverses this test. Both are confined to `required_if` and `default_if`. Evaluate those conditions separately for each target or group. In that context an unprefixed path refers to the current element. With `target.` or `target_group.` one matching element anywhere in the named array suffices.

**Field conditions.** The tables in [10.3](#103-target-definition-schema) give the conditions for target and group fields and the [schema](../../schemas/config.schema.toml) gives the exact expressions. For example, if a group declares neither `rcs_mean_m2` nor `rcs_set_m2`, the latter takes its default. It still counts as undeclared, so `turn_g_set` also takes its default if omitted.

**Use conditions.** The table lists the `used_if` conditions that differ from `always`. Other eligible items use `always`, even with `OFF`, `NONE` or `ZERO`. Two keys have their own `used_if`. For `track_mgmt.p0` it is the condition below. For `scenario.min_elev_deg` it is `always`, even without groups. Both keys still require the variant test.

| Item or parameter | `used_if` | Notes |
|---|---|---|
| MDL-TGT-AIRSEG-v1 | `class AIRCRAFT` | Includes motion derived from an arc. |
| MDL-TGT-AIRRAND-v1 | `kind AIRCRAFT-RANDOM or key target_group.maneuver = RANDOM` | A group can select random motion. |
| MDL-TGT-BLAIR6-v1 | `kind BLAIR-PRESET` | An explicit benchmark target suffices. |
| MDL-SCN-ARC-v1 | `kind AIRCRAFT-ARC` | Only the explicit kind enters this test. |
| MDL-SCN-MIXGEN-v1 | `group` | A group of count zero suffices. |
| Parameter `track_mgmt.p0`, experimental | `variant MDL-RAD-FA-v1 = ON and variant MDL-TRK-CONFIRM-v1 = IMMEDIATE or variant MDL-RAD-FA-v1 = ON and variant MDL-TRK-CONFIRM-v1 = M-OF-N` | Both cases require false alarms. |
| ACTIVE ALG items | `plugin <alg_id>`, where `<alg_id>` is the item ID | The selected list is `policy.plugins`. |

### 10.1.7 Schema definition and file

The [configuration schema](../../schemas/config.schema.toml) is the machine-readable key index. Its `[meta]` gives the format version. Each following `[[element]]` describes one path, in ascending path byte order. [CH00 0.6.5](00_document_guide.md#065-normative-sources) identifies its sources.

| Field | Type | How to read it |
|---|---|---|
| `path` | string | [Configuration path](#1013-configuration-paths-and-selectors) with `*` in the class position. Try an exact match before a class pattern. For a [group field passed to members](#1037-target-group-schema), fall back to the target path. |
| `scope` | string | `GLOBAL` for the run, `CLASS` for a track or plug-in class, `PLUGIN` for one plug-in, `TARGET` or `GROUP` for each element, `MODELS` for choices, `META` for metadata and `CAMPAIGN` for the campaign file. |
| `type` | string | Exact type spelling of the [parameter tables](00_document_guide.md#07-parameter-tables), including the enumeration values in order. |
| `unit` | string | [Unit](00_document_guide.md#08-units-and-numeric-notation) of the value. For a record with mixed units use the individual field definitions. |
| `default` | value | Ordinary fallback of the declared type. |
| `default_if` | array of tables | Ordered `when` and `value` pairs for [conditional defaults](#1016a-used-items-and-active-keys). |
| `required_if` | string | Condition that makes a missing value an error. |
| `optional` | boolean | Allows omission in the absence of a default or a requirement. The flag defaults to `false`. |
| `range` | string | Numeric restriction, applied to individual numbers. |
| `pattern` | string | Regular expression for a full string match, also for strings in a list. |
| `len` | string | `a-b` is an inclusive count of array entries or Unicode scalar values in a string. For example, `meta.title` declares `0-200`. `=<path>` denotes the length of another array. |
| `class_values` | array of tables | Track class overrides, each naming a `class` with its `range` and, if supplied, `default`. |
| `item` | array of strings | IDs of the items that read the key, defining item first. |
| `variants` | array of strings | Applicable variants of the defining item, with `*` for all. |
| `used_if` | string | Key-specific condition for use. |
| `files` | array of strings | Allowed sources. `SCENARIO` and `PRESET` name input files, `CAMPAIGN` a campaign file field, `CAMPAIGN-SET` an assignment from a cell and `CLI` a command-line assignment. |
| `layer` | string | Role in an experiment, independent of precedence. `EXPERIMENT`, `SCENARIO`, `REFERENCE`, `USER-PREFERENCE` or `FILE-FORMAT`. |
| `class` | string or table | A class for the key or a mapping for individual values. The default is `STANDARD` for an omitted class or unlisted value. The other classes are `VALIDATION` and `EXPERIMENTAL`. |
| `hash` | boolean | Inclusion in the [filtered hashes](#1019-configuration-and-scenario-hashes-eq-10-002--eq-10-004) or, for campaign fields, the [campaign definition](#1086-execution-and-resumption). |
| `since` | string | First [file version](#10110-schema-version-metaformat_version) that permits the key. |
| `doc` | string | Chapter defining the key. |

A `models.<item_id>` entry exists for each active item with at least two variants. Its enumeration lists the variants and its default is the registry choice.

**Types and ranges.** The following grammar reads the strings in `type` and `range`. Quoted punctuation includes the indicated spaces.

```text
type     := "int64" | "float64" | "bool" | "string" | "table" | "any"
          | "enum{" NAME (", " NAME)* "}" | "array<" type ">"
          | "breakpoints" | "macro-list" | "turn-list" | "set-list"
NAME     := [A-Za-z0-9][A-Za-z0-9_-]*
range    := "" | number | interval | "{" number (", " number)* "}"
interval := ("[" | "(") (number | "-inf") ", " (number | "inf") ("]" | ")")
```

A `table` is a TOML table. `any` permits any parsed value at the type check. `breakpoints` is an array of `[int64, float64]` pairs. The other lists hold [motion macros](#1033-aircraft-segments-and-macros), [arc turns](#mdl-scn-arc-v1) or [campaign assignments](#1081-schema). An empty range imposes no numeric limit. One number fixes the value, braces list alternatives, square brackets include an endpoint and parentheses exclude it.

**S1 checks on scenario settings.** S1 checks each recognized schema leaf in the following order. The [campaign reader](#1081-schema) checks campaign fields separately.

1. Check permission in `files`, then `since`, then type, including enumeration membership and array element types. Stop at the first failure for that leaf. The respective errors are `E-CFG CFG_SECTION_NOT_ALLOWED`, `E-CFG CFG_UNKNOWN_KEY`, and `E-CFG CFG_TYPE` or `E-CFG CFG_ENUM`.
2. Check the range of each number, including those in ordinary nested arrays, using the class range where applicable. Each failure gives `E-CFG CFG_RANGE`, except that a band period in `alg.edf.*.period_us` below 100,000 µs gives `E-CFG CFG_REVISIT_MIN` regardless of the configured spacing. S2 also checks every active band against `radar.min_set_interval_us` ([X28](#1052a-cross-key-rules-cfg_cross_key-s2)).
3. Check `a-b` lengths, then patterns. For `hash = true` require all strings, including nested ones, to use only U+0020 through U+007E. Finally report each repeated entry in `meta.presets` and `radar_control.policy_may_change`. These checks can add further `E-CFG CFG_RANGE` errors on the same key. The `=<path>` length of `target_group.turn_g_set` is a [group check](#1037-target-group-schema) in S3 (`E-CFG SCN_GEN_PARAM`).

**Unknown keys.** S1 normally reports `E-CFG CFG_UNKNOWN_KEY` as an error, descending an unknown table to its leaves and counting an empty table as one leaf. With `--allow-unknown-keys` it warns (`W-CFGUNKNOWN CFG_UNKNOWN_KEY`) and drops the unknown values. A selector still has to resolve. Unknown fields in [macros and turns](#1033-aircraft-segments-and-macros) remain errors. The [model](#1016-variant-selection-exploratory-flags-and-purpose) and [test](#1021-section-table) sections follow their own rules.

**Limits outside the schema.** Even a key with an empty `range` is subject to [checks across settings](#1052-rule-list) and [run assembly](#alg-10-1). For example, the [waveform arrays](06_radar_sensor_model.md#mdl-rad-waveform-v1) must match their defaults.

### 10.1.8 Writing resolved files in canonical form

Both resolved files use the same [TOML writer](../../src/core/config/writer.cpp). These rules determine their bytes.

1. **Header.** Write UTF-8 without a byte-order mark, with LF after every line including the last. Begin with the single comment line below. The resolved-file version is `1.0.0` in both the comment and `meta.generator`. It is independent of the executable version.
2. **Tables.** Visit present sections in [section table order](#1021-section-table). Write one blank line before each header and no other blank lines. Each table starts with `[path]` followed by its direct values as `key = value` in ascending key byte order. Omit the header if all entries are subtables. Visit the subtables depth first in name byte order, even if the input used inline tables. For each component of a dotted path use a bare key if it matches `[A-Za-z0-9_-]+` and a basic string otherwise.
3. **Elements.** Write one `[[target_group]]` per group in file order and one `[[target]]` per target in ascending ID order. Within each element flatten subtables to relative dotted paths, retaining an empty table as a value. Sort by the bytes of the complete relative path.
4. **Values.** Keep arrays and inline values on one line and use the spellings in the table. The same rules apply recursively.
5. **Included settings.** Write the [filled tree](#1016a-used-items-and-active-keys), including its defaults and selected variants. The only changes for the configuration file are the metadata replacements below.
6. **Target values.** The run uses the values represented in the resolved scenario. For example, it converts the generated `segments.course_deg` to radians, so rereading the written course gives the same initial heading.

```text
# resolved by PHAROS (resolved-file version 1.0.0); do not edit
```

| Type | Canonical TOML |
|---|---|
| Integer | Decimal digits with a minus sign only for a negative value, no digit separators or leading zeros. |
| Real | Use the [decimal text of EQ-12-001](12_logs_manifest.md#eq-12-001), the shorter of fixed and scientific notation. Append `.0` if the text contains neither a decimal point nor `e`. Thus 100 becomes `100.0`, 200,000 becomes `2e+05` and both signs of zero become `0.0`. |
| Boolean | `true` or `false`. |
| String | Enclose in double quotes. Escape `"` and `\` as `\"` and `\\`. Use `\b`, `\t`, `\n`, `\f` and `\r` for backspace, tab, LF, form feed and CR. Use `\u00XX` with uppercase hexadecimal digits for the remaining U+0000 through U+001F and for U+007F. |
| Array | `[a, b]` with a comma and one space between entries, or `[]`. |
| Inline table in a value | `{ a = x, b = y }` in key byte order, or `{}`. |

**Metadata.** The writer sets `meta.generator` in both files. In `config.resolved.toml` it sets `meta.resolution = "CONFIG"` and keeps the input's `meta.resolved_from`. In `scenario.resolved.toml` it sets `meta.resolution = "FULL"` and records the cell hash $`H_{cfg}`$ in `meta.resolved_from`. For a `FULL` input it preserves the input's source hash unless the campaign cell or `--set` supplies an assignment. A seed or run index override alone preserves that hash.

**Running a resolved file.** Either file can serve as the scenario. S1 requires a nonempty `meta.generator` (`E-CFG CFG_RANGE`). PHAROS skips preset lookup because the file contains the preset values, but still applies campaign and command-line assignments. Only resolved inputs may supply `target.origin` and `target.derived` (`E-CFG CFG_SECTION_NOT_ALLOWED`).
A campaign or command-line selection of the [dwell rule](#1016-variant-selection-exploratory-flags-and-purpose) therefore takes precedence over the fallback for an old file.

- `config.resolved.toml` (`CONFIG`) supplies the settings for generating targets. A nonempty `meta.resolved_from` indicates that the targets have already been expanded.
- `scenario.resolved.toml` (`FULL`) supplies the targets and may not declare a group (`E-CFG CFG_SECTION_NOT_ALLOWED`). S3 checks each target by its written kind, including spawn and pair checks. It keeps the origin and arc diagnostics and recomputes the spawn diagnostics. A `GROUP` origin exempts the member from `E-CFG SCN_NEVER_COVERED`. A `BLAIR-PRESET` origin retains the [curved-Earth warning](#1032-blair-preset).

**After target expansion.** A `FULL` file and a `CONFIG` file with nonempty `meta.resolved_from` both retain the listed models and track classes. Expansion can remove the only use of a model, such as a random turn generator, or of a class named only by an empty group. A policy and the models that only it uses stay only while `policy.plugins` lists that policy. If all groups were empty and there were no explicit targets, both files are valid without targets or groups.

**Exploratory reasons.** A run from `config.resolved.toml` repeats the [exploratory reasons](#1016-variant-selection-exploratory-flags-and-purpose) of the first run, apart from `UNKNOWN_KEYS_ALLOWED`, which follows the option of the new command. `scenario.resolved.toml` holds the generated targets instead of the settings that generated them. A run from it therefore omits a reason that comes only from such a setting, for example from a changed speed of a target group. The manifest of the first run lists all reasons.

**Example [D].** Repeat the [two-turn run](#1034-aircraft-arc-mdl-scn-arc-v1) from each file with the same program and platform ([EQ-03-001](03_execution_semantics.md#eq-03-001)) and no overrides. Both runs reproduce the result hash. For the `FULL` input the new `config.hash_cell` equals the original `config.hash_scenario` because the expanded targets now enter the configuration.

### 10.1.9 Configuration and scenario hashes (EQ-10-002 – EQ-10-004)

To compare two completed runs, use the field in `manifest.json` that answers your question. [CH12 12.7.5](12_logs_manifest.md#1275-write-timing-and-contents-by-status) covers runs that stopped early. The exclusion set $`X`$ below includes the seed, run index, labels, selected metadata and recording settings.

| What do you want to compare? | Compare | What the hash covers |
|---|---|---|
| Results | `results.result_hash` | The [result hash](03_execution_semantics.md#inf-hash-v2) covers the five record streams independently of `logging.level`. |
| Result settings, seed and run index | `config.hash_result_keys` | The [hash of the result settings](12_logs_manifest.md#1273-manifest-digest-and-result-related-configuration-hash) $`h^{res}_{cfg}`$ excludes $`X`$ except for `run.master_seed` and `run.index`. |
| Settings across repetitions | `config.hash_cell` | The [cell hash](#eq-10-003) $`H_{cfg}`$ covers $`\mathcal C`$ without $`X`$, including generation instructions. |
| Settings and individual targets | `config.hash_scenario` | The [scenario hash](#eq-10-004) $`H_{scn}`$ covers $`\mathcal S`$ without $`X`$. |
| Entire configuration, including labels and recording settings | `config.hash` | The [full configuration hash](#eq-10-003) covers the whole `CONFIG` tree with its file metadata. |

To compare **file bytes**, use the digests of the scenario, presets and written files in [`config.files`](12_logs_manifest.md#1271-fields), or [`campaign.file_sha256`](12_logs_manifest.md#12102-campaign_manifestjson) for the campaign file. Those digests include comments and line endings. PHAROS records scenario and preset paths in the [form used in messages](#1053-message-format).

**Encoding.** The four `config` hashes use the same mapping $`J`$ from a TOML value $`v`$ to a JSON value. Apply it to the resolved tree before filtering. Keeping integers as strings preserves even a seed above $`2^{53}`$ without rounding it to binary64 [A] (ADR-0013).

<a id="eq-10-002"></a>
**EQ-10-002 TOML to JSON**

```math
J(v)=
\begin{cases}
\text{decimal string of }v & \text{integer},\\
\text{number }v\text{ with either zero written as }0 & \text{real},\\
v & \text{string or boolean},\\
\left[J(v_1),\ldots,J(v_n)\right] & \text{array},\\
\{k_i:J(v_i)\}_{i=1}^{n} & \text{table}.
\end{cases}
```

Here $`v_i`$ are the $`n`$ entries in array order or the values at table keys $`k_i`$. Integer text uses the [decimal spelling](#1018-writing-resolved-files-in-canonical-form) without TOML separators.

**Exclusions.** Form $`X`$ from every schema path with `hash = false` plus `target.origin.*` and `target.derived.*`. The table groups the schema paths by prefix. Each suffix names one excluded field.

| Prefix | Suffixes |
|---|---|
| `meta.` | `campaign.cell`, `campaign.id`, `campaign.run`, `description`, `generator`, `id`, `presets`, `resolution`, `resolved_from`, `title` |
| `run.` | `index`, `master_seed` |
| `logging.` | `detail_runs_per_cell`, `level`, `perf_probe` |
| `policy.` | `name` |
| `target.` and `target_group.` | `label` |
| Campaign file only | `arm.label` and `axis.name`, already absent from the resolved trees |

Let $`P_X`$ remove matching object members. Follow dotted member names through arrays without adding indices. A trailing `.*` matches every descendant of that path. After pruning children, remove a member whose nonempty object became empty. Keep objects that were empty on input, and keep every array element even if it becomes an empty object. For the full configuration hash, apply [EQ-10-003](#eq-10-003) to the [`CONFIG` tree](#1018-writing-resolved-files-in-canonical-form) with an empty exclusion set.

<a id="eq-10-003"></a>
**EQ-10-003 Cell hash**

```math
H_{cfg}=\mathrm{SHA256}\bigl(\mathrm{UTF8}(\mathrm{JCS}(P_X(J(\mathcal C))))\bigr).
```

<a id="eq-10-004"></a>
**EQ-10-004 Scenario hash**

```math
H_{scn}=\mathrm{SHA256}\bigl(\mathrm{UTF8}(\mathrm{JCS}(P_X(J(\mathcal S))))\bigr).
```

The JSON Canonicalization Scheme (JCS) of [Rundgren, Jordan and Erdtman (2020)](C_references.md#ietf-rfc8785), sec. 3.2 [P], sorts members by name in UTF-16 code unit order, preserves array order, omits whitespace between tokens and uses shortest round-trip numbers. [S1](#1017-schema-definition-and-file) limits strings in schema values with `hash = true` to U+0020 through U+007E.

PHAROS applies SHA-256 [B] ([NIST (2015)](C_references.md#nist-fips180-4)) to the UTF-8 bytes without a byte-order mark or trailing newline and writes 64 lowercase hexadecimal digits. TOML and JCS can spell a number differently. In [TV-SCN-002](../../tests/vectors/TV-SCN-002.toml), row 12, `1.2345678901234568e+20` gives `123456789012345683968.0` in TOML and `123456789012345680000` in JCS [D].

**Byte example.** [TV-SCN-001](../../tests/vectors/TV-SCN-001.toml), case `TV1`, tests the encoding directly. Parse `case.input.toml` as a tree and apply [EQ-10-003](#eq-10-003) without adding defaults. The seed and index disappear. The real `pfa_lin = 1e-6` and integer `end_us = 180_000_000` give these adjacent members of the top-level object.

```text
"radar_control":{"pfa_lin":0.000001},"run":{"end_us":"180000000"}
```

Compare all 565 bytes with the UTF-8 encoding of the decoded `case.expected.jcs` string. Their SHA-256 is `d7b8592f5c02e474d98880beb348a048c1bf896facc082dd6f78368ab73e993e` [D].

### 10.1.10 Schema version, `meta.format_version`

PHAROS accepts only the string `"1.0"` and writes it to both resolved files. A file declares a positive decimal major number and a nonnegative minor number separated by one dot, with no leading zeros. S1 reports `E-CFG CFG_FORMAT_VERSION` for an absent or malformed version in `[meta]`, a different major or a newer minor. Check `since` against the file version for scenarios and presets and against the program format for cell and command-line assignments. For the versions reported by the executable see [CH00 0.6.5](00_document_guide.md#065-normative-sources).

**Record of INF-CONFIG-v1** ([registry](../../registry/scn.toml))

| Field | Specification |
|---|---|
| Variants | `TOML-1-0` (default and only variant) [B]. |
| Domain and errors | [Schema](../../schemas/config.schema.toml) and [validation rules](#1052-rule-list), with `E-CFG` and the token for the failed rule. |
| Code | [Configuration](../../src/core/config/), [TOML conversion](../../src/core/serial/toml_tree.cpp), [run startup](../../src/app/run.cpp). |
| Tests | [TV-SCN-001 to TV-SCN-003, TV-SCN-012 and TV-SCN-016 to TV-SCN-018](#1091-test-vectors). [TST-SCN-002, TST-SCN-005, TST-SCN-006 and TST-SCN-008](#1092-required-tests-defined-in-ch14). |

### 10.1.11 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-scn-001"></a>REQ-SCN-001 | The resolver shall parse TOML 1.0.0 and reject a byte-order mark, forbidden values and syntax errors at S0. | Eight inputs give `E-CFG CFG_BOM` once, `E-CFG CFG_FORBIDDEN_TYPE` four times and `E-CFG CFG_TOML_SYNTAX` three times. | [test_validate.cpp](../../tests/unit/config/test_validate.cpp) `[TV-SCN-012]` |
| <a id="req-scn-002"></a>REQ-SCN-002 | The resolver shall merge settings by [EQ-10-001](#eq-10-001). | Five layers yield `radar_control.pfa_lin = 1e-12`, weight 5, two dwells and one band with period 1,000,000 µs and `k = [2]`. | [test_layers.cpp](../../tests/unit/config/test_layers.cpp) `[TV-SCN-003][TST-SCN-002]` |
| <a id="req-scn-003"></a>REQ-SCN-003 | PHAROS shall reject out-of-range values, invalid enumerations, invalid final variant choices and unknown keys except those [dropped with a warning](#1017-schema-definition-and-file). | Two unknown keys give two errors or two warnings with both values dropped. Waveform ID 7 gives `E-CFG CFG_RANGE`, `PULSE` in the permissions gives `E-CFG CFG_ENUM` and an invalid waveform selection gives `E-CFG CFG_MODEL_ID`. | [test_validate.cpp](../../tests/unit/config/test_validate.cpp) `[config][validate]` and `[TV-SCN-016]` |
| <a id="req-scn-004"></a>REQ-SCN-004 | A configuration error found through run assembly shall prevent event processing. | Each of three altered waveform arrays gives `REJECTED` and `E-CFG CFG_RANGE` with neither resolved file. An undeclared target class gives `REJECTED` and `E-CFG SCN_TRACK_CLASS` with a cell hash and the scenario hash of `{}`. | [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app]` checks rejection and outputs. |
| <a id="req-scn-005"></a>REQ-SCN-005 | PHAROS shall compute the hashes by [EQ-10-002](#eq-10-002) through [EQ-10-004](#eq-10-004). | Exact JSON bytes for TV1 and all 64 digits for four cell hash cases and five full configuration hash cases. Ten `FULL` rereads preserve the scenario hash. | [test_hash.cpp](../../tests/unit/config/test_hash.cpp) `[TV-SCN-001][TST-SCN-005]` and `[TV-ARC-001]`, and [test_resolver.cpp](../../tests/unit/scenario/test_resolver.cpp) `[scenario]` |
| <a id="req-scn-006"></a>REQ-SCN-006 | The resolved files shall use the [canonical TOML form](#1018-writing-resolved-files-in-canonical-form). | Sixteen real spellings match and reread bit for bit after zero normalization. The configuration writer preserves the specified order and spacing. | [test_hash.cpp](../../tests/unit/config/test_hash.cpp) `[TV-SCN-002]` and [test_files.cpp](../../tests/unit/config/test_files.cpp) `[writer][TST-SCN-006]` |
| <a id="req-scn-007"></a>REQ-SCN-007 | Repeating a completed run from `config.resolved.toml` with unchanged inputs under [EQ-03-001](03_execution_semantics.md#eq-03-001) shall reproduce its result hash. | All 64 digits match for the completed run. | [test_files.cpp](../../tests/unit/config/test_files.cpp) `[config][files][TST-SCN-007]` checks configuration bytes, seed, full and cell hashes for four scenarios. [test_dwell_runs.cpp](../../tests/unit/app/test_dwell_runs.cpp) `[app][dwell_runs]` repeats two arc runs from both resolved files without their dwell selection and compares the result hashes. |
| <a id="req-scn-008"></a>REQ-SCN-008 | The reader shall reject unsupported [format versions](#10110-schema-version-metaformat_version) and apply `since` to schema keys. | Six invalid versions give `E-CFG CFG_FORMAT_VERSION`. A simulated `1.1` key gives `E-CFG CFG_UNKNOWN_KEY` in a `1.0` file and in `--set`. | [test_validate.cpp](../../tests/unit/config/test_validate.cpp) and [test_resolve_rules.cpp](../../tests/unit/config/test_resolve_rules.cpp) `[TST-SCN-008]` |

## 10.2 Top-level structure

### 10.2.1 Section table

The table lists the sections a scenario can contain in the order used by both [resolved files](#1018-writing-resolved-files-in-canonical-form).

**Override** covers both a campaign assignment and `--set`. The input check (S1) reports `E-CFG CFG_SECTION_NOT_ALLOWED` for a schema key in a layer that cannot set it. A [campaign file](#1081-schema) has its own sections and shares only `[meta]` with this table. The last column says which resolved values enter the [cell hash](#eq-10-003) $`H_{cfg}`$.

| Section | Contents and key definitions | Preset | Override | In $`H_{cfg}`$ |
|---|---|---|---|---|
| `[meta]` | [File identity and purpose](#1022-meta) | Common fields only | No | `kind`, `format_version`, `purpose` |
| `[run]` | [Seed and run index](03_execution_semantics.md#362-run-indices-and-cells), [end time](#1023-run-and-scenario) | `end_us` only | `end_us` only | `end_us` only |
| `[site]` | [Radar position and antenna orientation](04_coordinates_earth.md#mdl-geo-frames-v1) | Yes | Yes | Yes |
| `[geo]` | [Line of sight](04_coordinates_earth.md#mdl-geo-los-v1) and [field of view](04_coordinates_earth.md#mdl-geo-fov-v1) | Yes | Yes | Yes |
| `[models]` | [Variant by item ID](#1016-variant-selection-exploratory-flags-and-purpose) | Yes | Yes | Yes |
| `[target_model]` | [Motion settings shared across targets](05_target_models.md#529-parameters) | Yes | Yes | Yes |
| `[radar]` | [Sensor settings](06_radar_sensor_model.md) and [`beam_switch_us`](08_resource_management.md#837-parameters) | Yes | Yes | Yes |
| `[radar_control]` | [False-alarm probability](08_resource_management.md#mdl-rrm-pfa-v1) and [policy permissions](08_resource_management.md#863-prohibited-actions-and-policy_may_change) | Yes | Yes | Yes |
| `[search]` | [Search timing, demand and weight](08_resource_management.md#884-parameters) | Yes | Yes | Yes |
| `[cue]` | [Beam spacing for the first position report](05_target_models.md#mdl-tgt-cue-v1) | Yes | Yes | Yes |
| `[tracker]` | [Estimation and measurement association](07_tracker_track_management.md) | Yes | Yes | Yes |
| `[track_mgmt]` | [Track initiation and confirmation](07_tracker_track_management.md#77-initiation-and-confirmation), [deletion](07_tracker_track_management.md#710-operational-deletion) and [host job settings](08_resource_management.md#mdl-rrm-hostjob-v1) | Yes | Yes | Yes |
| `[track_class.<class>]` | [Motion parameters, dwell count, weight and inheritance](#1025-track_classclass) | Yes | Yes | Expanded values |
| `[scenario]` | [Initial elevation and minimum separation](#1023-run-and-scenario) | Yes | Yes | Yes |
| `[policy]` | [Plug-in selection, event order, admission limit and label](#1024-models-policy-and-algs) | Yes | Yes | All except `name` |
| `[plugins]` | [Host response to plug-in errors](08_resource_management.md#86b-errors) | Yes | Yes | Yes |
| `[alg.<s>]` | [Parameters of a plug-in](#1024-models-policy-and-algs), including its class tables | Yes | Yes | Yes |
| `[evaluation]` | [Scoring and statistics](11_evaluation_metrics.md) | Yes | Yes | Yes |
| `[oracle]` | [Access to simulated target acceleration](08_resource_management.md#87-truth-barrier-and-the-oracle-exception) | Yes | Yes | Yes |
| `[logging]` | [Recording level and detailed runs per cell](12_logs_manifest.md#inf-loglevel-v1) | Yes | Yes | No |
| `[test]` | Test settings such as the [first-dwell check switch](11_evaluation_metrics.md#first-dwell-checks) | Yes | Yes | Yes |
| `[[target_group]]` | [One group of generated targets](#1037-target-group-schema) per entry | No | By name | All except `label` |
| `[[target]]` | [One explicit target](#103-target-definition-schema) per entry | No | By name | All except `label`, `origin.*` and `derived.*` |

**By name** means an assignment can set a field in one existing entry through a [selector](#1013-configuration-paths-and-selectors). A scenario needs at least one target or group (`E-CFG SCN_NO_TARGET`) unless it is a [resolved input after target expansion](#1018-writing-resolved-files-in-canonical-form).

**Test settings** lie outside the [configuration schema](../../schemas/config.schema.toml). S1 requires `test` to be a table in both files and assignments (`E-CFG CFG_TYPE`). It passes the entries through to S2, including assignments to `test.<key>`. With `meta.purpose = "TEST"`, S2 keeps the settings after recursively removing empty tables. For other purposes S2 reports `E-CFG CFG_COMBINATION` at each leaf, counting an empty table as a leaf. Arrays count as leaves in both cases.

### 10.2.2 `[meta]`

Scenarios, presets and campaigns share four fields that identify and describe the file. Only the scenario's metadata passes into the resolved configuration $`\mathcal C`$. S1 counts Unicode scalar values for the [schema limits](../../schemas/structure.toml) below and for the campaign fields `axis.name` and `arm.label`.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `meta.kind` | — | File kind | — | `enum{SCENARIO, PRESET, CAMPAIGN}` | None; required | — | Select the file's section rules (ADR-1001) | [A] | `FILE-FORMAT` |
| `meta.format_version` | — | File format, `"1.0"` | — | `string` | None; required | `^(0\|[1-9][0-9]*)\.(0\|[1-9][0-9]*)$` | Check [format compatibility](#10110-schema-version-metaformat_version) before merging (ADR-1001) | [A] | `FILE-FORMAT` |
| `meta.title` | — | Short title | — | `string` | "" | At most 200 characters | Identify the file to a reader (ADR-1001) | [A] | `USER-PREFERENCE` |
| `meta.description` | — | Free text | — | `string` | "" | At most 4000 characters | Document the setup alongside its values (ADR-1001) | [A] | `USER-PREFERENCE` |

The remaining fields belong to scenarios. The scenario ID appears in the [single-run folder](12_logs_manifest.md#1211-paths) and the manifest's `run.scenario_id`.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `meta.id` | — | Scenario ID | — | `string` | None; required if `meta.kind = SCENARIO` | `^SCN-[A-Z0-9]+(-[A-Z0-9]+)*$` | Give the scenario a path-safe name (ADR-1001) | [A] | `FILE-FORMAT` |
| `meta.presets` | — | Distinct [preset names](#1012-metadata-table-meta-and-file-locations) in application order | — | `array<string>` | [] | Length 0 to 16; `^[a-z0-9_]+$` | Reuse settings in a specified order (ADR-0013) | [A] | `FILE-FORMAT` |
| `meta.purpose` | — | Run purpose for [variant classification](#1016-variant-selection-exploratory-flags-and-purpose) and test settings | — | `enum{EXPERIMENT, DEMO, TEST, VALIDATION}` | EXPERIMENT | — | Distinguish validation and tests from experiments (ADR-1001) | [A] | `FILE-FORMAT` |
| `meta.resolution` | — | `NONE` for ordinary input, `CONFIG` for resolved settings, `FULL` after target expansion | — | `enum{NONE, CONFIG, FULL}` | NONE | — | Identify which resolution steps apply (ADR-1001) | [A] | `FILE-FORMAT` |
| `meta.resolved_from` | — | Source cell hash $`H_{cfg}`$ in a `FULL` file, retained in the `CONFIG` file of a run on that input | — | `string` | "" | `^([0-9a-f]{64})?$` | Trace an expanded scenario to its settings (ADR-1001) | [A] | `FILE-FORMAT` |
| `meta.generator` | — | Resolved-file version | — | `string` | "" | — | Identify the canonical file format (ADR-1001) | [A] | `FILE-FORMAT` |
| `meta.campaign.id` | — | Optional campaign ID | — | `string` | None | — | Retain a supplied campaign label (ADR-1005) | [A] | `FILE-FORMAT` |
| `meta.campaign.cell` | — | Optional cell index | — | `int64` | None | — | Identify a cell in that campaign (ADR-1005) | [A] | `FILE-FORMAT` |
| `meta.campaign.run` | — | Optional run index | — | `int64` | None | — | Identify a repetition in that cell (ADR-1005) | [A] | `FILE-FORMAT` |

S2 keeps supplied `meta.campaign.*` values and drops an empty `[meta.campaign]` table. The manifest records the campaign that launched the run in [`run.campaign`](12_logs_manifest.md#1271-fields), with the ID from [`campaign.id`](#1081-schema).

### 10.2.3 `[run]` and `[scenario]`

`[run]` sets the [random inputs](03_execution_semantics.md#362-run-indices-and-cells) and time horizon. The engine schedules [`SCENARIO_END`](03_execution_semantics.md#332-initial-enqueue-order) at $`T_{end}`$.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `run.end_us` | $`T_{end}`$ | Run end measured from time zero | µs | `int64` | None; required | [1, 2251799813685247] | Preserve integer times on [conversion to seconds and back](03_execution_semantics.md#eq-03-007) | [A] | `SCENARIO` |

`[scenario]` sets the elevation limit for generated targets and the separation rules for all targets. The [separation test](#eq-10-017) compares range and two angles. The mode determines how PHAROS handles a conflict.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `scenario.min_elev_deg` | $`E_{min}`$ | Minimum elevation at group member spawn, converted to radians for the [spawn test](#eq-10-015) | deg | `float64` | 0.5 | [-45, 75] | Limit low-elevation starts (ADR-1002) | [A] | `REFERENCE` |
| `scenario.minsep.mode` | — | [Action on a separation conflict](#mdl-scn-minsep-v1) | — | `enum{REDRAW, WARN, OFF}` | REDRAW | — | Allow close encounters to be retained or resampled (ADR-1002) | [A] | `SCENARIO` |
| `scenario.minsep.range_bins` | $`n_r`$ | Range threshold in multiples of the radar's range-bin spacing | — | `int64` | 2 | [1, 10] | Scale separation to the range resolution (ADR-1002) | [A] | `REFERENCE` |

The following constants have no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| $`N_{rd}`$ | 100 | Maximum [attempts per group member](#1042-acceptance-checks-and-redraws-eq-10-015), including the first draw [A] to limit generation time (ADR-1002). |
| $`\Delta_g`$ | 50,000 µs | Step between checks [A] to compare all targets at the [truth sampling times](05_target_models.md#514-truth-logging). |

**Check times.** During scenario generation and validation (S3), the grid $`\mathcal G_i`$ of target $`i`$ consists of every multiple of $`\Delta_g`$ from run time zero that falls at or after spawn and strictly before the [target's stop time](05_target_models.md#eq-05-059). Coverage over the target's lifetime, [cue time](05_target_models.md#eq-05-060), separation and the [load estimate](#eq-10-019) use this grid. The spawn check itself uses the position at spawn, even between grid points.

At spawn and on the grid, the [coverage test](04_coordinates_earth.md#eq-04-038) uses the [longest dwell](06_radar_sensor_model.md#mdl-rad-dwell-v1), zero coverage margin and the pulse duration of the waveform selected by [`radar.waveform.id`](06_radar_sensor_model.md#mdl-rad-waveform-v1).

### 10.2.4 `[models]`, `[policy]`, and `[alg.<s>]`

A policy combines the plug-ins in **`policy.plugins`**. The `[models]` table selects their variants and `[alg.<s>]` supplies their parameters. A variant or parameter alone cannot add a plug-in to a run.

**Selection.** List each plug-in once by its [algorithm ID](../../registry/alg.toml). [CH09 9.1.2](09_scheduling_algorithms.md#912-layers-and-combinations) gives the permitted combinations. The default is `ALG-EDF-v1` alone, shown as **Static+EDF**.

At S2 the [plug-in checks](08_resource_management.md#865-determinism-registration-and-versions) report an invalid selection as `E-CFG CFG_PLUGIN`. PHAROS then sorts `policy.plugins` by the lowest policy layer (L1, L2 or L3) each plug-in owns, so reordering a valid list leaves $`H_{cfg}`$ unchanged.

**Event delivery and admission.** [CH08 8.6.6](08_resource_management.md#866-parameters) defines the optional keys `policy.order` for event delivery order and `policy.admission_defer_max_us` for the maximum deferral of admission.

**Variants and parameters.** The [variant selector](#1016-variant-selection-exploratory-flags-and-purpose) in `[models]` uses the full algorithm ID. Parameter paths use the [plug-in prefix](00_document_guide.md#07-parameter-tables) `<s>`, such as `ext_classfp` for `ALG-EXT-CLASSFP-v1`.

| Schema scope | Table | How to supply the setting |
|---|---|---|
| `PLUGIN` | `[alg.<s>]` | One value per parameter for the plug-in. For example, `alg.vkb.v0` belongs to `ALG-VKB-v1`. |
| `CLASS` | `[alg.<s>.<class>]` | One value per [track class used by the run](#1025-track_classclass). A class table whose name matches a plug-in parameter at that level gives `E-CFG CFG_PATH`. |

For each class parameter of an algorithm in use, S2 takes the value declared for that class or, if omitted, the parameter default. If neither exists, S2 reports `E-CFG CFG_REQUIRED` at that class path. Parameters of unused algorithms and classes are [inactive](#1016a-used-items-and-active-keys).

**Policy label.** For a resolved run, the manifest field [`run.policy_name`](08_resource_management.md#862-policy-combinations-and-names) comes from the owners of the policy layers, even when the configuration includes a label.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `policy.name` | — | Optional label for the combination | — | `string` | "" | At most 64 characters | Annotate the selection without changing its identity (ADR-1001) | [A] | `USER-PREFERENCE` |

### 10.2.5 `[track_class.<class>]`

A track class groups tracks that share motion and scheduling settings. Each target or group names one class with `track_class`, default `aircraft`. The [cue](07_tracker_track_management.md#772-cue-handling-cue-ls) carries that class to the tracker.

Class names must match `^[a-z][a-z0-9_]{0,31}$` (`E-CFG CFG_RANGE` for an invalid class segment in a file). The standard class `aircraft` exists without a declaration. Every other class needs a `[track_class.<class>]` table. It combines [tracker motion settings](07_tracker_track_management.md#737-parameters), the [dwell count](08_resource_management.md#825-parameters) $`k_\kappa`$ used when a policy requests `k = 0` for class $`\kappa`$ and these two keys.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `track_class.<class>.inherit` | — | Parent class name | — | `string` | None | `^[a-z][a-z0-9_]{0,31}$` | Share settings across classes (ADR-1001) | [A] | `FILE-FORMAT` |
| `track_class.<class>.weight` | — | Weight for [job dispatch](09_scheduling_algorithms.md#eq-09-009) and [weighted success](11_evaluation_metrics.md#eq-11-024) | — | `float64` | 1.0 | (0, 100] | Give classes equal weight by default (ADR-0703) | [A] | `EXPERIMENT` |

**Resolution.** S1 checks each declaration against its own class range. S2 resolves the merged class tables in the following order.

1. Expand `inherit` on every declared class, even an unused one. The parent must differ from the child, be `aircraft` or a declared class, and have no `inherit` of its own. A violation gives `E-CFG CFG_RANGE`.
2. For each setting keep the child's declaration if present. Otherwise copy the parent's declaration. If the parent is `aircraft` and omits the setting, copy its class default. A child's own declaration must also fit the `aircraft` range when it inherits from `aircraft` (`E-CFG CFG_RANGE`). Remove `inherit` after expansion.
3. Take the distinct class names referenced by targets and groups in byte order, including groups with a count of zero. For a [resolved input after target expansion](#1018-writing-resolved-files-in-canonical-form), include every class declared in the file. Keep only predefined or declared classes for S2. An undeclared custom class gets no values or missing-key errors here. S3 reports `E-CFG SCN_TRACK_CLASS` on the target or group.
4. Fill remaining active settings of each retained class from its own defaults, including one dwell if still unspecified. Each retained class also needs the [class settings of the policy](#1024-models-policy-and-algs) in effect after all campaign and `--set` overrides. A custom class without inheritance needs the seven [motion settings without defaults](07_tracker_track_management.md#737-parameters). The eighth setting, `ct_sigma_basis`, defaults to `TOTAL`. Each missing active value without a default gives `E-CFG CFG_REQUIRED`.
5. Omit unused classes from $`\mathcal C`$ as [inactive declarations](#1016a-used-items-and-active-keys), including a parent that no target or group references in an ordinary scenario. A consumed `inherit` gives no warning.

**The static revisit table is separate.** Class inheritance covers only `track_class.<class>` settings. With `ALG-EDF-v1`, each used class needs its own [range bands, periods and dwell counts](09_scheduling_algorithms.md#923-parameters) in `[alg.edf.<class>]`.

For example, the [weighted load scenario](../../scenarios/scn_load_w2.toml) changes one value while keeping the same motion settings and declared dwell count for two groups.

```toml
[track_class.aircraft]
dwells = 2

[track_class.aircraft_w10]
inherit = "aircraft"
weight = 10.0
```

Group `ac1` uses `aircraft` with weight 1.0, while `ac10` uses `aircraft_w10` with weight 10.0. The child class inherits the two dwells and all eight tracker settings.

### 10.2.6 Keys aligned with other chapters

For a key in [`schemas/structure.toml`](../../schemas/structure.toml), use the tables above, the [target definitions](#103-target-definition-schema) or the [campaign schema](#1081-schema). For a registry parameter, **Explained in** below links to the chapter that describes its use.

### 10.2.7 Key index

The index lists 209 built-in registry parameters that a scenario can set. [CH00 0.7](00_document_guide.md#07-parameter-tables) explains the columns, placeholders and defaults. For `track_mgmt.p0` the index shows `None` because [resolution computes the default](#1016a-used-items-and-active-keys). [CH09 9.6.5](09_scheduling_algorithms.md#965-procedure-and-parameters) identifies the `alg.vkb.analytic` keys by name and symbol.

Paths in the index start at the root, so `target.segments.speed_mps` becomes `segments.speed_mps` inside `[[target]]`. A [group](#1037-target-group-schema) can supply some of these fields to its members. [Cross-key checks](#1052a-cross-key-rules-cfg_cross_key-s2) further restrict combinations.

`ALG-QRAM-v1` and `INF-PERF-v1` are registered as `DEFERRED` and have no implementation, so the index omits their parameters.

Keys of `[run]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `run.master_seed` | `int64` | — | None; required | [0, 9223372036854775807] | [CH03 3.5.3](03_execution_semantics.md#353-distribution-transforms) | `EXPERIMENT` |
| `run.index` | `int64` | — | 0 | [0, 4294967295] | [CH03 3.5.3](03_execution_semantics.md#353-distribution-transforms) | `EXPERIMENT` |

Keys of `[site]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `site.lat_deg` | `float64` | deg | 0.0 | [-85, 85] | [CH04 4.1](04_coordinates_earth.md#mdl-geo-frames-v1) | `REFERENCE` |
| `site.lon_deg` | `float64` | deg | 0.0 | (-180, 180] | [CH04 4.1](04_coordinates_earth.md#mdl-geo-frames-v1) | `REFERENCE` |
| `site.height_m` | `float64` | m | 0.0 | [0, 10000] | [CH04 4.1](04_coordinates_earth.md#mdl-geo-frames-v1) | `REFERENCE` |
| `site.face_azimuth_deg` | `float64` | deg | 0.0 | (-180, 180] | [CH04 4.1](04_coordinates_earth.md#mdl-geo-frames-v1) | `REFERENCE` |
| `site.face_tilt_deg` | `float64` | deg | 15.0 | 15.0 (fixed) | [CH04 4.1](04_coordinates_earth.md#mdl-geo-frames-v1) | `REFERENCE` |

Keys of `[geo]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `geo.fov.b_max_deg` | `float64` | deg | 60.0 | 60.0 (fixed) | [CH04 4.5](04_coordinates_earth.md#mdl-geo-fov-v1) | `REFERENCE` |
| `geo.fov.eb_max_deg` | `float64` | deg | 60.0 | 60.0 (fixed) | [CH04 4.5](04_coordinates_earth.md#mdl-geo-fov-v1) | `REFERENCE` |
| `geo.los.dndh_perm` | `float64` | m⁻¹ | -3.9e-8 | [-1.5e-7, 1.0e-7] | [CH04 4.3](04_coordinates_earth.md#mdl-geo-los-v1) | `REFERENCE · experimental` |

Keys of `[target_model]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `target_model.aircraft.rise_us` | `int64` | µs | 1900000 | [100000, 10000000] | [CH05 5.2.9](05_target_models.md#529-parameters) | `REFERENCE` |
| `target_model.aircraft.overshoot_us` | `int64` | µs | 1500000 | [0, 10000000] | [CH05 5.2.9](05_target_models.md#529-parameters) | `REFERENCE` |
| `target_model.aircraft.fall_us` | `int64` | µs | 3500000 | [100000, 10000000] | [CH05 5.2.9](05_target_models.md#529-parameters) | `REFERENCE` |
| `target_model.aircraft.lat_limit_mps2` | `float64` | m/s² | 68.64655 | 68.64655 (fixed) | [CH05 5.2.9](05_target_models.md#529-parameters) | `REFERENCE` |
| `target_model.aircraft.lon_limit_mps2` | `float64` | m/s² | 19.6133 | 19.6133 (fixed) | [CH05 5.2.9](05_target_models.md#529-parameters) | `REFERENCE` |

**Keys of `[radar]`.** The [dwell rule](06_radar_sensor_model.md#mdl-rad-dwell-v1) uses `dwell_time_us` as the shortest duration under `BY-RANGE` and the sole duration under `BLAIR`. Only `BY-RANGE` uses `dwell_step_us`, `dwell_max_us` and `dwell_margin_m`. With `BLAIR`, explicit values for those three follow the [inactive-key rule](#1016a-used-items-and-active-keys). Both variants are `STANDARD`. Changing an active reference value from its default makes the run [exploratory](#1016-variant-selection-exploratory-flags-and-purpose).

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `radar.dwell_time_us` | `int64` | µs | 1000 | [1, 1000000] | [CH06 6.3](06_radar_sensor_model.md#mdl-rad-dwell-v1) | `REFERENCE` |
| `radar.dwell_step_us` | `int64` | µs | 500 | [1, 1000000] | [CH06 6.3](06_radar_sensor_model.md#mdl-rad-dwell-v1) | `REFERENCE` |
| `radar.dwell_max_us` | `int64` | µs | 2000 | [1, 1000000] | [CH06 6.3](06_radar_sensor_model.md#mdl-rad-dwell-v1) | `REFERENCE` |
| `radar.dwell_margin_m` | `float64` | m | 5000.0 | [0, 100000] | [CH06 6.3](06_radar_sensor_model.md#mdl-rad-dwell-v1) | `REFERENCE` |
| `radar.max_dwells_per_look` | `int64` | — | 5 | [1, 5] | [CH06 6.3](06_radar_sensor_model.md#mdl-rad-dwell-v1) | `REFERENCE` |
| `radar.min_set_interval_us` | `int64` | µs | 100000 | [0, 2147483647] | [CH06 6.3](06_radar_sensor_model.md#mdl-rad-dwell-v1) | `REFERENCE` |
| `radar.pt_w` | `float64` | W | 1000000.0 | (0, inf) | [CH06 6.2](06_radar_sensor_model.md#mdl-rad-link-v1) | `REFERENCE` |
| `radar.gain_lin` | `float64` | — | 4752.0 | (0, inf) | [CH06 6.2](06_radar_sensor_model.md#mdl-rad-link-v1) | `REFERENCE` |
| `radar.n_elem` | `int64` | — | 55 | [1, inf) | [CH06 6.2](06_radar_sensor_model.md#mdl-rad-link-v1) | `REFERENCE` |
| `radar.wavelength_m` | `float64` | m | 0.075 | (0, inf) | [CH06 6.2](06_radar_sensor_model.md#mdl-rad-link-v1) | `REFERENCE` |
| `radar.prop_factor_lin` | `float64` | — | 1.0 | (0, inf) | [CH06 6.2](06_radar_sensor_model.md#mdl-rad-link-v1) | `REFERENCE` |
| `radar.loss_tot_lin` | `float64` | — | 144.5 | (0, inf) | [CH06 6.2](06_radar_sensor_model.md#mdl-rad-link-v1) | `REFERENCE` |
| `radar.t0_k` | `float64` | K | 290.0 | (0, inf) | [CH06 6.2](06_radar_sensor_model.md#mdl-rad-link-v1) | `REFERENCE` |
| `radar.noise_figure_lin` | `float64` | — | 2.0 | (0, inf) | [CH06 6.2](06_radar_sensor_model.md#mdl-rad-link-v1) | `REFERENCE` |
| `radar.omega0_db` | `float64` | dB | 257.6 | 257.6 (fixed) | [CH06 6.2](06_radar_sensor_model.md#mdl-rad-link-v1) | `REFERENCE` |
| `radar.monopulse.km0_prad` | `float64` | rad⁻¹ | 48.0 | (0, inf) | [CH06 6.8.4](06_radar_sensor_model.md#684-variants) | `REFERENCE` |
| `radar.monopulse.r_max_lin` | `float64` | — | 2.0 | (0, inf) | [CH06 6.8.4](06_radar_sensor_model.md#684-variants) | `REFERENCE` |
| `radar.monopulse.sigma_model` | `enum{BLAIR-249, OFFAXIS}` | — | BLAIR-249 | — | [CH06 6.8.4](06_radar_sensor_model.md#684-variants) | `REFERENCE` |
| `radar.pattern.norm_const_lin` | `float64` | — | 1.43 | (0, inf) | [CH06 6.4.7](06_radar_sensor_model.md#647-axis-arguments-for-uv-exact) | `REFERENCE` |
| `radar.pattern.squint0_deg` | `float64` | deg | 0.9 | (0, inf) | [CH06 6.4.7](06_radar_sensor_model.md#647-axis-arguments-for-uv-exact) | `REFERENCE` |
| `radar.pattern.angle_arg` | `enum{BE-SEPARABLE, UV-EXACT}` | — | BE-SEPARABLE | — | [CH06 6.4.7](06_radar_sensor_model.md#647-axis-arguments-for-uv-exact) | `REFERENCE` |
| `radar.pattern.norm` | `enum{PUBLISHED, UNIT-BORESIGHT}` | — | PUBLISHED | — | [CH06 6.4.7](06_radar_sensor_model.md#647-axis-arguments-for-uv-exact) | `REFERENCE` |
| `radar.range.track_gate_half_m` | `float64` | m | 775.0 | (0, inf) | [CH06 6.6.2](06_radar_sensor_model.md#662-parameters-variants-and-evidence) | `REFERENCE` |
| `radar.range.snr_k_lin` | `float64` | — | 1.0 | (0, 1] | [CH06 6.6.2](06_radar_sensor_model.md#662-parameters-variants-and-evidence) | `REFERENCE` |
| `radar.range.snr_fixed_frac_lin` | `float64` | — | 0.0 | [0, 0.1] | [CH06 6.6.2](06_radar_sensor_model.md#662-parameters-variants-and-evidence) | `REFERENCE` |
| `radar.stc.range_m` | `float64` | m | 30000.0 | [0, inf) | [CH06 6.2](06_radar_sensor_model.md#mdl-rad-stc-v1) | `REFERENCE` |
| `radar.stc.exponent` | `int64` | — | 3 | [0, 8] | [CH06 6.2](06_radar_sensor_model.md#mdl-rad-stc-v1) | `REFERENCE` |
| `radar.waveform.tau_e_s` | `array<float64>` | s | [1.35e-6, 2.25e-6, 4.05e-6, 5.85e-6, 1.17e-5, 2.34e-5, 4.68e-5, 9.36e-5] | Length 8 | [CH06 6.3](06_radar_sensor_model.md#mdl-rad-waveform-v1) | `REFERENCE` |
| `radar.waveform.n_sub` | `array<int64>` | — | [9, 15, 27, 39, 78, 156, 78, 156] | Length 8 | [CH06 6.3](06_radar_sensor_model.md#mdl-rad-waveform-v1) | `REFERENCE` |
| `radar.waveform.dr_m` | `array<float64>` | m | [22.5, 22.5, 22.5, 22.5, 22.5, 22.5, 90.0, 90.0] | Length 8 | [CH06 6.3](06_radar_sensor_model.md#mdl-rad-waveform-v1) | `REFERENCE` |
| `radar.waveform.id` | `int64` | — | 8 | 8 (fixed) | [CH06 6.3](06_radar_sensor_model.md#mdl-rad-waveform-v1) | `REFERENCE` |
| `radar.beam_switch_us` | `int64` | µs | 0 | [0, 10000] | [CH08 8.3.7](08_resource_management.md#837-parameters) | `REFERENCE` |

Keys of `[radar_control]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `radar_control.policy_may_change` | `array<enum{K, SHED, REJECT}>` | — | [K, SHED, REJECT] | — | [CH08 8.2.5](08_resource_management.md#825-parameters) | `EXPERIMENT` |
| `radar_control.pfa_lin` | `float64` | — | 1.0e-6 | [1.0e-12, 1.0e-2] | [CH08 8.10](08_resource_management.md#mdl-rrm-pfa-v1) | `REFERENCE` |

Keys of `[search]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `search.frame_us` | `int64` | µs | None; required if `MDL-RRM-SEARCH-v1 = SCHEDULED` | [1000, 600000000] | [CH08 8.8.4](08_resource_management.md#884-parameters) | `EXPERIMENT` |
| `search.dwells_per_frame` | `int64` | — | None; required if `MDL-RRM-SEARCH-v1 = SCHEDULED` | [1, 1000000] | [CH08 8.8.4](08_resource_management.md#884-parameters) | `EXPERIMENT` |
| `search.phase_us` | `int64` | µs | 0 | [0, 600000000] | [CH08 8.8.4](08_resource_management.md#884-parameters) | `EXPERIMENT` |
| `search.block_us` | `int64` | µs | None; required if `MDL-RRM-SEARCH-v1 = RESERVED` | (0, inf) | [CH08 8.8.4](08_resource_management.md#884-parameters) | `EXPERIMENT` |
| `search.block_period_us` | `int64` | µs | None; required if `MDL-RRM-SEARCH-v1 = RESERVED` | [2000, 600000000] | [CH08 8.8.4](08_resource_management.md#884-parameters) | `EXPERIMENT` |
| `search.weight` | `float64` | — | 1.0 | (0, 100] | [CH08 8.8.4](08_resource_management.md#884-parameters) | `EXPERIMENT` |

Keys of `[cue]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `cue.beam_spacing_mode` | `enum{BEAMWIDTH, DECLARED}` | — | BEAMWIDTH | — | [CH05 5.9.2](05_target_models.md#592-mdl-tgt-cue-v1-cue-generation-eq-05-060--eq-05-062) | `REFERENCE` |
| `cue.beam_spacing_rad` | `float64` | rad | None; required if `cue.beam_spacing_mode = DECLARED` | [1e-4, 0.2] | [CH05 5.9.2](05_target_models.md#592-mdl-tgt-cue-v1-cue-generation-eq-05-060--eq-05-062) | `REFERENCE · experimental` |

Keys of `[tracker]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `tracker.assoc.opportunistic` | `enum{ON, OFF}` | — | ON | — | [CH07 7.6.8](07_tracker_track_management.md#768-parameters) | `REFERENCE` |
| `tracker.assoc.nonassign_cost_frac` | `float64` | — | 0.5 | (0, 1] | [CH07 7.6.8](07_tracker_track_management.md#768-parameters) | `REFERENCE` |
| `tracker.assoc.cost` | `enum{MAHAL, MAHAL-LOGDET}` | — | MAHAL | — | [CH07 7.6.8](07_tracker_track_management.md#768-parameters) | `REFERENCE` |
| `tracker.gate.gamma` | `float64` | — | 16.0 | [6.25, 21.11] | [CH07 7.6](07_tracker_track_management.md#mdl-trk-gate-v1) | `REFERENCE` |
| `tracker.imm.sojourn_cv_s` | `float64` | s | 30.0 | [1, 3600] | [CH07 7.4.7](07_tracker_track_management.md#747-parameters) | `REFERENCE` |
| `tracker.imm.sojourn_ct_s` | `float64` | s | 10.0 | [1, 3600] | [CH07 7.4.7](07_tracker_track_management.md#747-parameters) | `REFERENCE` |
| `tracker.imm.sojourn_ca_s` | `float64` | s | 10.0 | [1, 3600] | [CH07 7.4.7](07_tracker_track_management.md#747-parameters) | `REFERENCE · experimental` |
| `tracker.imm.mixing` | `enum{AUGMENT-OWN, ZERO-FILL}` | — | AUGMENT-OWN | — | [CH07 7.4.7](07_tracker_track_management.md#747-parameters) | `REFERENCE` |
| `tracker.imm.zero_fill_var_omega_rad2ps2` | `float64` | rad²/s² | 0.0304617419787 | (0, 10] | [CH07 7.4.7](07_tracker_track_management.md#747-parameters) | `REFERENCE` |
| `tracker.imm.zero_fill_var_acc_m2ps4` | `float64` | m²/s⁴ | 100.0 | (0, 1e6] | [CH07 7.4.7](07_tracker_track_management.md#747-parameters) | `REFERENCE` |
| `tracker.imm.single_cv_sigma_mps2` | `float64` | m/s² | None; required if `MDL-TRK-IMM-v1 = CV` | (0, 500] | [CH07 7.4.7](07_tracker_track_management.md#747-parameters) | `REFERENCE` |
| `tracker.meas.range_per_look` | `enum{FIRST-DWELL, ALL-DWELLS}` | — | FIRST-DWELL | — | [CH07 7.2.5](07_tracker_track_management.md#725-variants-and-parameters) | `REFERENCE` |

Keys of `[track_mgmt]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `track_mgmt.p0` | `float64` | — | None | [0.5, 1] | [CH07 7.7.5](07_tracker_track_management.md#775-existence-probability-at-confirmation) | `REFERENCE · experimental` |
| `track_mgmt.confirm.m` | `int64` | — | 2 | [1, 20] | [CH07 7.7.5](07_tracker_track_management.md#775-existence-probability-at-confirmation) | `REFERENCE · experimental` |
| `track_mgmt.confirm.n` | `int64` | — | 3 | [1, 20] | [CH07 7.7.5](07_tracker_track_management.md#775-existence-probability-at-confirmation) | `REFERENCE · experimental` |
| `track_mgmt.confirm.p_confirm` | `float64` | — | 0.95 | (0.5, 1) | [CH07 7.7.5](07_tracker_track_management.md#775-existence-probability-at-confirmation) | `REFERENCE · experimental` |
| `track_mgmt.confirm.p_init` | `float64` | — | None; required if `MDL-TRK-CONFIRM-v1 = EXISTENCE` | (0, 1) | [CH07 7.7.5](07_tracker_track_management.md#775-existence-probability-at-confirmation) | `REFERENCE · experimental` |
| `track_mgmt.delete.count_k` | `int64` | — | 6 | [1, 50] | [CH07 7.10.4](07_tracker_track_management.md#7104-parameters) | `REFERENCE · experimental` |
| `track_mgmt.delete.score_dl` | `float64` | — | 5.0 | (0, 50] | [CH07 7.10.4](07_tracker_track_management.md#7104-parameters) | `REFERENCE · experimental` |
| `track_mgmt.delete.no_update_s` | `float64` | s | 100.0 | (0, 3600] | [CH07 7.10.4](07_tracker_track_management.md#7104-parameters) | `REFERENCE · experimental` |
| `track_mgmt.covguard` | `enum{ON, OFF}` | — | ON | — | [CH07 7.10.4](07_tracker_track_management.md#7104-parameters) | `REFERENCE` |
| `track_mgmt.covguard_factor` | `float64` | — | 1.0 | [0.1, 10] | [CH07 7.10.4](07_tracker_track_management.md#7104-parameters) | `REFERENCE` |
| `track_mgmt.exist.lambda_per_s` | `float64` | — | 0.0005 | [1e-6, 1e-1] | [CH07 7.8.4](07_tracker_track_management.md#784-parameters) | `REFERENCE` |
| `track_mgmt.exist.tau_del` | `float64` | — | 0.1 | (0, 0.5] | [CH07 7.8.4](07_tracker_track_management.md#784-parameters) | `REFERENCE` |
| `track_mgmt.exist.pg` | `float64` | — | 0.99 | [0.9, 1.0] | [CH07 7.8.4](07_tracker_track_management.md#784-parameters) | `REFERENCE` |
| `track_mgmt.init_dwells` | `int64` | — | 1 | [1, 5] | [CH08 8.12](08_resource_management.md#mdl-rrm-hostjob-v1) | `REFERENCE` |
| `track_mgmt.n_init` | `int64` | — | 8 | [1, 10] | [CH07 7.7.4](07_tracker_track_management.md#774-acquisition-look-outcome) | `REFERENCE` |
| `track_mgmt.init_max_looks` | `int64` | — | 12 | [1, 50] | [CH07 7.7.4](07_tracker_track_management.md#774-acquisition-look-outcome) | `REFERENCE` |
| `track_mgmt.init.vel_prior_sigma_frac` | `float64` | — | 1.0 | (0, 10] | [CH07 7.7.4](07_tracker_track_management.md#774-acquisition-look-outcome) | `REFERENCE` |
| `track_mgmt.pdest.window` | `int64` | — | 20 | [3, 200] | [CH07 7.9.7](07_tracker_track_management.md#797-parameters) | `REFERENCE` |
| `track_mgmt.pdest.pd_cap` | `float64` | — | 0.99 | (0.5, 1) | [CH07 7.9.7](07_tracker_track_management.md#797-parameters) | `REFERENCE` |
| `track_mgmt.pdest.fluct` | `enum{SW3, SW1}` | — | SW3 | — | [CH07 7.9.7](07_tracker_track_management.md#797-parameters) | `REFERENCE` |
| `track_mgmt.pd_design` | `float64` | — | None; required if `MDL-TRK-PDEST-v1 = DESIGN` | (0, 0.99] | [CH07 7.9.7](07_tracker_track_management.md#797-parameters) | `REFERENCE` |
| `track_mgmt.pdest.median_window` | `int64` | — | 5 | [3, 20] | [CH07 7.9.7](07_tracker_track_management.md#797-parameters) | `REFERENCE · experimental` |
| `track_mgmt.pdest.median_miss_offset_db` | `float64` | dB | 3.0 | [0, 10] | [CH07 7.9.7](07_tracker_track_management.md#797-parameters) | `REFERENCE · experimental` |
| `track_mgmt.acq_deadline_us` | `int64` | µs | 100000 | [1000, 10000000] | [CH08 8.12](08_resource_management.md#mdl-rrm-hostjob-v1) | `REFERENCE` |

Keys of `[track_class.<class>]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `track_class.<class>.a_lat_max_mps2` | `float64` | m/s² | aircraft: 68.64655; other classes: None; required | aircraft: (0, 200]; other classes: (0, 1000] | [CH07 7.3.7](07_tracker_track_management.md#737-parameters) | `REFERENCE` |
| `track_class.<class>.a_lon_max_mps2` | `float64` | m/s² | aircraft: 19.6133; other classes: None; required | aircraft: (0, 200]; other classes: (0, 1000] | [CH07 7.3.7](07_tracker_track_management.md#737-parameters) | `REFERENCE` |
| `track_class.<class>.v_min_mps` | `float64` | m/s | aircraft: 251.0; other classes: None; required | aircraft: (0, 2000]; other classes: (0, 8000] | [CH07 7.3.7](07_tracker_track_management.md#737-parameters) | `REFERENCE` |
| `track_class.<class>.v_max_mps` | `float64` | m/s | aircraft: 457.0; other classes: None; required | aircraft: (0, 3000]; other classes: (0, 8000] | [CH07 7.3.7](07_tracker_track_management.md#737-parameters) | `REFERENCE` |
| `track_class.<class>.cv_sigma_frac` | `float64` | — | aircraft: 0.02; other classes: None; required | aircraft: (0, 1]; other classes: (0, 1] | [CH07 7.3.7](07_tracker_track_management.md#737-parameters) | `REFERENCE` |
| `track_class.<class>.man_sigma_frac` | `float64` | — | aircraft: 0.5; other classes: None; required | aircraft: [0.5, 1]; other classes: (0, 2] | [CH07 7.3.7](07_tracker_track_management.md#737-parameters) | `REFERENCE` |
| `track_class.<class>.omega_tau_s` | `float64` | s | aircraft: 2.0; other classes: None; required | aircraft: (0, 60]; other classes: (0, 60] | [CH07 7.3.7](07_tracker_track_management.md#737-parameters) | `REFERENCE` |
| `track_class.<class>.ct_sigma_basis` | `enum{TOTAL, LON}` | — | TOTAL | — | [CH07 7.3.7](07_tracker_track_management.md#737-parameters) | `REFERENCE` |
| `track_class.<class>.dwells` | `int64` | — | 1 | [1, 5] | [CH08 8.2.5](08_resource_management.md#825-parameters) | `EXPERIMENT` |

Keys of `[policy]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `policy.plugins` | `array<string>` | — | ["ALG-EDF-v1"] | — | [CH08 8.6.6](08_resource_management.md#866-parameters) | `EXPERIMENT` |
| `policy.order` | `array<string>` | — | None | — | [CH08 8.6.6](08_resource_management.md#866-parameters) | `EXPERIMENT` |
| `policy.admission_defer_max_us` | `int64` | µs | None | [1, 3600000000] | [CH08 8.6.6](08_resource_management.md#866-parameters) | `EXPERIMENT` |

Keys of `[plugins]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `plugins.error_mode` | `enum{STRICT, LENIENT}` | — | STRICT | — | [CH08 8.6.6](08_resource_management.md#866-parameters) | `EXPERIMENT` |

Keys of `[oracle]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `oracle.enabled` | `bool` | — | false | — | [CH08 8.6.6](08_resource_management.md#866-parameters) | `EXPERIMENT · experimental` |

Keys of `[alg.<s>]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `alg.edf.<class>.band_edges_m` | `array<float64>` | m | None; required | [0, inf); Length 1 to 16 | [CH09 9.2.3](09_scheduling_algorithms.md#923-parameters) | `EXPERIMENT` |
| `alg.edf.<class>.period_us` | `array<int64>` | µs | None; required | [100000, 10000000]; Length 1 to 16 | [CH09 9.2.3](09_scheduling_algorithms.md#923-parameters) | `EXPERIMENT` |
| `alg.edf.<class>.k` | `array<int64>` | — | None; required | [1, 5]; Length 1 to 16 | [CH09 9.2.3](09_scheduling_algorithms.md#923-parameters) | `EXPERIMENT` |
| `alg.hpedf.k_permille` | `int64` | — | 800 | [0, 1000] | [CH09 9.9a.5](09_scheduling_algorithms.md#99a5-procedure-and-parameters) | `EXPERIMENT` |
| `alg.hpedf.prio_confirm` | `int64` | — | 4 | [0, 100] | [CH09 9.9a.5](09_scheduling_algorithms.md#99a5-procedure-and-parameters) | `EXPERIMENT` |
| `alg.hpedf.prio_miss` | `int64` | — | 3 | [0, 100] | [CH09 9.9a.5](09_scheduling_algorithms.md#99a5-procedure-and-parameters) | `EXPERIMENT` |
| `alg.hpedf.prio_track` | `int64` | — | 2 | [0, 100] | [CH09 9.9a.5](09_scheduling_algorithms.md#99a5-procedure-and-parameters) | `EXPERIMENT` |
| `alg.hpedf.prio_search` | `int64` | — | 1 | [0, 100] | [CH09 9.9a.5](09_scheduling_algorithms.md#99a5-procedure-and-parameters) | `EXPERIMENT` |
| `alg.hpedf.miss_stable_looks` | `int64` | — | 3 | [0, 1000] | [CH09 9.9a.5](09_scheduling_algorithms.md#99a5-procedure-and-parameters) | `EXPERIMENT` |
| `alg.mwmr.wcet_revisit_us` | `int64` | µs | None; required if `MDL-RRM-DECOVH-v1 = HOLD-DECLARED` or `MDL-RRM-DECOVH-v1 = RESERVE-ONLY` | [0, 10000000] | [CH09 9.1.6](09_scheduling_algorithms.md#916-decision-kinds-and-decision-overhead) | `EXPERIMENT · experimental` |
| `alg.mwmr.wcet_source` | `array<enum{MEASURED, PUBLISHED, DESIGN}>` | — | [MEASURED] | Length 1 | [CH09 9.1.6](09_scheduling_algorithms.md#916-decision-kinds-and-decision-overhead) | `EXPERIMENT · experimental` |
| `alg.mwmr.wcet_basis` | `array<string>` | — | [""] | Length 1 | [CH09 9.1.6](09_scheduling_algorithms.md#916-decision-kinds-and-decision-overhead) | `EXPERIMENT · experimental` |
| `alg.mwmr.revisit_man_us` | `int64` | µs | 250000 | [100000, 10000000] | [CH09 9.9.3](09_scheduling_algorithms.md#993-differences-from-the-documentation) | `EXPERIMENT · experimental` |
| `alg.mwmr.revisit_non_us` | `int64` | µs | 1250000 | [100000, 10000000] | [CH09 9.9.3](09_scheduling_algorithms.md#993-differences-from-the-documentation) | `EXPERIMENT · experimental` |
| `alg.mwmr.maneuver_prob_th` | `float64` | — | 0.6 | (0, 1) | [CH09 9.9.3](09_scheduling_algorithms.md#993-differences-from-the-documentation) | `EXPERIMENT · experimental` |
| `alg.mwmr.maneuver_mode` | `enum{CT, NON-CV}` | — | CT | — | [CH09 9.9.3](09_scheduling_algorithms.md#993-differences-from-the-documentation) | `EXPERIMENT · experimental` |
| `alg.mwmr.prio_search` | `float64` | — | 1000.0 | [0, 1e6] | [CH09 9.9.3](09_scheduling_algorithms.md#993-differences-from-the-documentation) | `EXPERIMENT · experimental` |
| `alg.mwmr.prio_confirm` | `float64` | — | 3000.0 | [0, 1e6] | [CH09 9.9.3](09_scheduling_algorithms.md#993-differences-from-the-documentation) | `EXPERIMENT · experimental` |
| `alg.mwmr.prio_track_man` | `float64` | — | 2500.0 | [0, 1e6] | [CH09 9.9.3](09_scheduling_algorithms.md#993-differences-from-the-documentation) | `EXPERIMENT · experimental` |
| `alg.mwmr.prio_track_non` | `float64` | — | 1500.0 | [0, 1e6] | [CH09 9.9.3](09_scheduling_algorithms.md#993-differences-from-the-documentation) | `EXPERIMENT · experimental` |
| `alg.mwmr.prio_search_step` | `float64` | — | 100.0 | [0, 1e6] | [CH09 9.9.3](09_scheduling_algorithms.md#993-differences-from-the-documentation) | `EXPERIMENT · experimental` |
| `alg.mwmr.search_select` | `enum{TRACK-FIRST, PRIORITY}` | — | TRACK-FIRST | — | [CH09 9.9.3](09_scheduling_algorithms.md#993-differences-from-the-documentation) | `EXPERIMENT · experimental` |
| `alg.mwmr.age_step_us` | `int64` | µs | 50000 | [1000, 1000000] | [CH09 9.9.3](09_scheduling_algorithms.md#993-differences-from-the-documentation) | `EXPERIMENT · experimental` |
| `alg.tb.level_host` | `int64` | — | 2 | [0, 9] | [CH09 9.8.2](09_scheduling_algorithms.md#982-definition) | `EXPERIMENT` |
| `alg.tb.level_track` | `int64` | — | 1 | [0, 9] | [CH09 9.8.2](09_scheduling_algorithms.md#982-definition) | `EXPERIMENT` |
| `alg.tb.level_search` | `int64` | — | 0 | [0, 9] | [CH09 9.8.2](09_scheduling_algorithms.md#982-definition) | `EXPERIMENT` |
| `alg.vkb.wcet_revisit_us` | `int64` | µs | None; required if `MDL-RRM-DECOVH-v1 = HOLD-DECLARED` or `MDL-RRM-DECOVH-v1 = RESERVE-ONLY` | [0, 10000000] | [CH09 9.1.6](09_scheduling_algorithms.md#916-decision-kinds-and-decision-overhead) | `EXPERIMENT · experimental` |
| `alg.vkb.wcet_source` | `array<enum{MEASURED, PUBLISHED, DESIGN}>` | — | [MEASURED] | Length 1 | [CH09 9.1.6](09_scheduling_algorithms.md#916-decision-kinds-and-decision-overhead) | `EXPERIMENT · experimental` |
| `alg.vkb.wcet_basis` | `array<string>` | — | [""] | Length 1 | [CH09 9.1.6](09_scheduling_algorithms.md#916-decision-kinds-and-decision-overhead) | `EXPERIMENT · experimental` |
| `alg.vkb.v0` | `float64` | — | 0.3 | (0, 2] | [CH09 9.6.5](09_scheduling_algorithms.md#965-procedure-and-parameters) | `EXPERIMENT` |
| `alg.vkb.t_min_us` | `int64` | µs | 100000 | [100000, 10000000] | [CH09 9.6.5](09_scheduling_algorithms.md#965-procedure-and-parameters) | `EXPERIMENT` |
| `alg.vkb.t_max_us` | `int64` | µs | 4000000 | [100000, 60000000] | [CH09 9.6.5](09_scheduling_algorithms.md#965-procedure-and-parameters) | `EXPERIMENT` |
| `alg.vkb.snr_control` | `enum{OFF, K-SELECT}` | — | OFF | — | [CH09 9.6.5](09_scheduling_algorithms.md#965-procedure-and-parameters) | `EXPERIMENT` |
| `alg.vkb.sn0_db` | `float64` | dB | 18.0 | [0, 40] | [CH09 9.6.5](09_scheduling_algorithms.md#965-procedure-and-parameters) | `EXPERIMENT · experimental` |
| `alg.vkb.analytic.sigma_mps2` | `float64` | m/s² | None; required if `ALG-VKB-v1 = ANALYTIC` | (0, 1000] | [CH09 9.6.3](09_scheduling_algorithms.md#963-analytic-variant) | `EXPERIMENT · experimental` |
| `alg.vkb.analytic.theta_s` | `float64` | s | None; required if `ALG-VKB-v1 = ANALYTIC` | (0, 1000] | [CH09 9.6.3](09_scheduling_algorithms.md#963-analytic-variant) | `EXPERIMENT · experimental` |
| `alg.wb.wcet_revisit_us` | `int64` | µs | None; required if `MDL-RRM-DECOVH-v1 = HOLD-DECLARED` or `MDL-RRM-DECOVH-v1 = RESERVE-ONLY` | [0, 10000000] | [CH09 9.1.6](09_scheduling_algorithms.md#916-decision-kinds-and-decision-overhead) | `EXPERIMENT · experimental` |
| `alg.wb.wcet_source` | `array<enum{MEASURED, PUBLISHED, DESIGN}>` | — | [MEASURED] | Length 1 | [CH09 9.1.6](09_scheduling_algorithms.md#916-decision-kinds-and-decision-overhead) | `EXPERIMENT · experimental` |
| `alg.wb.wcet_basis` | `array<string>` | — | [""] | Length 1 | [CH09 9.1.6](09_scheduling_algorithms.md#916-decision-kinds-and-decision-overhead) | `EXPERIMENT · experimental` |
| `alg.wb.lambda` | `float64` | — | 1.0 | (0, 100] | [CH09 9.7.4](09_scheduling_algorithms.md#974-procedure-and-parameters) | `EXPERIMENT` |
| `alg.wb.lambda_rule` | `enum{CONSTANT, CV-ADJUSTED}` | — | CONSTANT | — | [CH09 9.7.4](09_scheduling_algorithms.md#974-procedure-and-parameters) | `EXPERIMENT` |
| `alg.wb.lambda_adj` | `float64` | — | 0.5 | (0, 100] | [CH09 9.7.4](09_scheduling_algorithms.md#974-procedure-and-parameters) | `EXPERIMENT` |
| `alg.wb.cv_prob_threshold` | `float64` | — | 0.5 | (0, 1) | [CH09 9.7.4](09_scheduling_algorithms.md#974-procedure-and-parameters) | `EXPERIMENT` |
| `alg.wb.t_min_us` | `int64` | µs | 100000 | [100000, 10000000] | [CH09 9.7.4](09_scheduling_algorithms.md#974-procedure-and-parameters) | `EXPERIMENT` |
| `alg.wb.t_max_us` | `int64` | µs | 4000000 | [100000, 60000000] | [CH09 9.7.4](09_scheduling_algorithms.md#974-procedure-and-parameters) | `EXPERIMENT` |
| `alg.wedd.negative` | `enum{SIGN-AWARE, PLAIN}` | — | SIGN-AWARE | — | [CH09 9.3.6](09_scheduling_algorithms.md#936-parameters) | `EXPERIMENT` |

Keys of `[evaluation]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `evaluation.acc.sample_set` | `enum{MAINTAINED, PRE-FAILURE}` | — | MAINTAINED | — | [CH11 11.6](11_evaluation_metrics.md#mdl-evl-acc-v1) | `REFERENCE` |
| `evaluation.acc.maneuver_thr_mps2` | `array<float64>` | m/s² | [5.0, 1.0] | (0, 100]; Length 1 to 4 | [CH11 11.6](11_evaluation_metrics.md#mdl-evl-acc-v1) | `REFERENCE` |
| `evaluation.acc.maneuver_hold_us` | `int64` | µs | 0 | [0, 60000000] | [CH11 11.6](11_evaluation_metrics.md#mdl-evl-acc-v1) | `REFERENCE · experimental` |
| `evaluation.misassoc_count` | `int64` | — | 3 | [1, 100] | [CH11 11.2](11_evaluation_metrics.md#mdl-evl-assign-v1) | `REFERENCE` |
| `evaluation.assign.assign_thr` | `float64` | — | 1.0 | (0, 10] | [CH11 11.2](11_evaluation_metrics.md#mdl-evl-assign-v1) | `REFERENCE` |
| `evaluation.assign.diverge_thr` | `float64` | — | 1.0 | (0, 10] | [CH11 11.2](11_evaluation_metrics.md#mdl-evl-assign-v1) | `REFERENCE` |
| `evaluation.cap.f_max` | `float64` | — | 0.04 | (0, 1) | [CH11 11.7](11_evaluation_metrics.md#mdl-evl-cap-v1) | `REFERENCE` |
| `evaluation.cap.axis` | `string` | — | None | — | [CH11 11.7](11_evaluation_metrics.md#mdl-evl-cap-v1) | `EXPERIMENT` |
| `evaluation.cap.criterion` | `enum{POOLED, PER-CLASS-MAX}` | — | POOLED | — | [CH11 11.7](11_evaluation_metrics.md#mdl-evl-cap-v1) | `REFERENCE` |
| `evaluation.cost.c1_time_weight_w` | `float64` | W | 1000.0 | 1000.0 (fixed) | [CH11 11.8](11_evaluation_metrics.md#mdl-evl-cost-v1) | `REFERENCE` |
| `evaluation.cost.c2_time_weight_w` | `float64` | W | 100000.0 | 100000.0 (fixed) | [CH11 11.8](11_evaluation_metrics.md#mdl-evl-cost-v1) | `REFERENCE` |
| `evaluation.cost.sample_set` | `enum{MAINTAINED, ALL}` | — | MAINTAINED | — | [CH11 11.8](11_evaluation_metrics.md#mdl-evl-cost-v1) | `REFERENCE` |
| `evaluation.fail.vis_range_m` | `float64` | m | 775.0 | 775.0 (fixed) | [CH11 11.5.3](11_evaluation_metrics.md#1153-survival-and-cause-specific-cumulative-incidence) | `REFERENCE` |
| `evaluation.fail.vis_bw_frac` | `float64` | — | 0.5 | (0, 1] | [CH11 11.5.3](11_evaluation_metrics.md#1153-survival-and-cause-specific-cumulative-incidence) | `REFERENCE` |
| `evaluation.fail.covexit_grace_us` | `int64` | µs | None; required if `evaluation.fail.covexit_rule = GRACE` | [0, 60000000] | [CH11 11.5.3](11_evaluation_metrics.md#1153-survival-and-cause-specific-cumulative-incidence) | `REFERENCE · experimental` |
| `evaluation.fail.covexit_rule` | `enum{CENSOR, GRACE}` | — | CENSOR | — | [CH11 11.5.3](11_evaluation_metrics.md#1153-survival-and-cause-specific-cumulative-incidence) | `REFERENCE` |
| `evaluation.survival.report_times_s` | `array<float64>` | s | [60.0, 120.0, 180.0] | (0, 3600]; Length 1 to 10 | [CH11 11.5.3](11_evaluation_metrics.md#1153-survival-and-cause-specific-cumulative-incidence) | `EXPERIMENT · experimental` |
| `evaluation.gospa.enable` | `enum{OFF, ON}` | — | OFF | — | [CH11 11.9](11_evaluation_metrics.md#mdl-evl-gospa-v1) | `EXPERIMENT` |
| `evaluation.gospa.c_m` | `float64` | m | 2362.5 | (0, 1000000] | [CH11 11.9](11_evaluation_metrics.md#mdl-evl-gospa-v1) | `REFERENCE` |
| `evaluation.lost.bw_source` | `enum{MODEL, TEXT}` | — | MODEL | — | [CH11 11.4](11_evaluation_metrics.md#mdl-evl-lost-v1) | `REFERENCE` |
| `evaluation.lost.range_gates` | `float64` | — | 1.5 | 1.5 (fixed) | [CH11 11.4](11_evaluation_metrics.md#mdl-evl-lost-v1) | `REFERENCE` |
| `evaluation.lost.gate_len_m` | `float64` | m | 1575.0 | 1575.0 (fixed) | [CH11 11.4](11_evaluation_metrics.md#mdl-evl-lost-v1) | `REFERENCE` |
| `evaluation.rt.quantiles` | `array<float64>` | — | [0.5, 0.95, 0.99] | (0, 1] | [CH11 11.8](11_evaluation_metrics.md#mdl-evl-rt-v1) | `REFERENCE` |
| `evaluation.stat.alpha` | `float64` | — | 0.05 | [0.001, 0.2] | [CH11 11.10.12](11_evaluation_metrics.md#111012-reporting-format) | `REFERENCE` |
| `evaluation.stat.ci_level` | `float64` | — | 0.95 | [0.8, 0.999] | [CH11 11.10.12](11_evaluation_metrics.md#111012-reporting-format) | `REFERENCE` |
| `evaluation.stat.two_stage` | `enum{ON, OFF}` | — | ON | — | [CH11 11.10.12](11_evaluation_metrics.md#111012-reporting-format) | `REFERENCE` |
| `evaluation.stat.runs_stage1` | `int64` | — | 200 | [10, 100000] | [CH11 11.10.12](11_evaluation_metrics.md#111012-reporting-format) | `EXPERIMENT` |
| `evaluation.stat.runs_total_stage2` | `int64` | — | 1000 | (10, 1000000] | [CH11 11.10.12](11_evaluation_metrics.md#111012-reporting-format) | `EXPERIMENT` |
| `evaluation.stat.runs_look_metric` | `int64` | — | 50 | [10, 100000] | [CH11 11.10.12](11_evaluation_metrics.md#111012-reporting-format) | `EXPERIMENT` |

Keys of `[logging]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `logging.level` | `enum{L1, L0, L2, L3}` | — | L1 | — | [CH12 12.1a](12_logs_manifest.md#inf-loglevel-v1) | `USER-PREFERENCE` |
| `logging.detail_runs_per_cell` | `int64` | — | 2 | [0, 1000000] | [CH12 12.1a](12_logs_manifest.md#inf-loglevel-v1) | `USER-PREFERENCE` |

Keys of `[[target]]`:

| Key | Type | Unit | Default | Allowed range | Explained in | Layer |
|---|---|---|---|---|---|---|
| `target.aircraft.markov.mean_straight_s` | `float64` | s | 30.0 if `kind = AIRCRAFT-RANDOM`; otherwise none | [0.5, 3600] | [CH05 5.4.5](05_target_models.md#545-parameters) | `REFERENCE` |
| `target.aircraft.markov.turn_min_s` | `float64` | s | 5.0 if `kind = AIRCRAFT-RANDOM`; otherwise none | (0, inf) | [CH05 5.4.5](05_target_models.md#545-parameters) | `REFERENCE` |
| `target.aircraft.markov.turn_max_s` | `float64` | s | 20.0 if `kind = AIRCRAFT-RANDOM`; otherwise none | (0, inf) | [CH05 5.4.5](05_target_models.md#545-parameters) | `REFERENCE` |
| `target.aircraft.markov.accel_min_mps2` | `float64` | m/s² | 19.6133 if `kind = AIRCRAFT-RANDOM`; otherwise none | (0, inf) | [CH05 5.4.5](05_target_models.md#545-parameters) | `REFERENCE` |
| `target.aircraft.markov.accel_max_mps2` | `float64` | m/s² | 68.64655 if `kind = AIRCRAFT-RANDOM`; otherwise none | (0, inf) | [CH05 5.4.5](05_target_models.md#545-parameters) | `REFERENCE` |
| `target.aircraft.singer.sigma_mps2` | `float64` | m/s² | None; required if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = SINGER-LAT` | [0, inf) | [CH05 5.4.5](05_target_models.md#545-parameters) | `REFERENCE · experimental` |
| `target.aircraft.singer.tau_s` | `float64` | s | None; required if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = SINGER-LAT` | [0.1, 600] | [CH05 5.4.5](05_target_models.md#545-parameters) | `REFERENCE · experimental` |
| `target.aircraft.weave.amp_radps` | `float64` | rad/s | None; required if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = WEAVE` | (0, inf) | [CH05 5.4.5](05_target_models.md#545-parameters) | `REFERENCE · experimental` |
| `target.aircraft.weave.freq_radps` | `float64` | rad/s | None; required if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = WEAVE` | (0, inf) | [CH05 5.4.5](05_target_models.md#545-parameters) | `REFERENCE · experimental` |
| `target.aircraft.weave.phase_rad` | `float64` | rad | 0.0 if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = WEAVE`; otherwise none | [-3.141592653589793, 3.141592653589793] | [CH05 5.4.5](05_target_models.md#545-parameters) | `REFERENCE · experimental` |
| `target.aircraft.weave.start_us` | `int64` | µs | 0 if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = WEAVE`; otherwise none | [0, inf) | [CH05 5.4.5](05_target_models.md#545-parameters) | `SCENARIO · experimental` |
| `target.aircraft.weave.end_us` | `int64` | µs | None; required if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = WEAVE` | (0, inf) | [CH05 5.4.5](05_target_models.md#545-parameters) | `SCENARIO · experimental` |
| `target.segments.x0_m` | `float64` | m | None; required if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` | [-500000, 500000] | [CH05 5.2.9](05_target_models.md#529-parameters) | `SCENARIO` |
| `target.segments.y0_m` | `float64` | m | None; required if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` | [-500000, 500000] | [CH05 5.2.9](05_target_models.md#529-parameters) | `SCENARIO` |
| `target.segments.alt_m` | `float64` | m | None; required if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` | [0, 20000] | [CH05 5.2.9](05_target_models.md#529-parameters) | `SCENARIO` |
| `target.segments.speed_mps` | `float64` | m/s | None; required if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` | (0, 1000] | [CH05 5.2.9](05_target_models.md#529-parameters) | `SCENARIO` |
| `target.segments.course_deg` | `float64` | deg | None; required if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` | [0, 360) | [CH05 5.2.9](05_target_models.md#529-parameters) | `SCENARIO` |
| `target.segments.path_angle_deg` | `float64` | deg | 0.0 if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM`; otherwise none | [-60, 60] | [CH05 5.2.9](05_target_models.md#529-parameters) | `SCENARIO` |
| `target.segments.a_t` | `breakpoints` | µs, m/s² | [] if `kind = AIRCRAFT-SEGMENTS`; otherwise none | — | [CH05 5.2.9](05_target_models.md#529-parameters) | `SCENARIO` |
| `target.segments.a_h` | `breakpoints` | µs, m/s² | [] if `kind = AIRCRAFT-SEGMENTS`; otherwise none | — | [CH05 5.2.9](05_target_models.md#529-parameters) | `SCENARIO` |
| `target.segments.q` | `breakpoints` | µs, rad/s | [] if `kind = AIRCRAFT-SEGMENTS`; otherwise none | — | [CH05 5.2.9](05_target_models.md#529-parameters) | `SCENARIO` |
| `target.segments.macros` | `macro-list` | — | [] if `kind = AIRCRAFT-SEGMENTS`; otherwise none | — | [CH05 5.2.9](05_target_models.md#529-parameters) | `SCENARIO` |
| `target.cue_range_m` | `float64` | m | None; required if `cue_range_rule = DECLARED` | [1000, 500000] | [CH05 5.9.2](05_target_models.md#592-mdl-tgt-cue-v1-cue-generation-eq-05-060--eq-05-062) | `SCENARIO` |
| `target.rcs.tau_c_s` | `float64` | s | None; required if `MDL-TGT-RCSCORR-v1 = OU-GRID` | [0.25, 1000] | [CH05 5.8.3](05_target_models.md#583-parameters) | `REFERENCE · experimental` |
| `target.rcs_mean_m2` | `float64` | m² | None; required if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` or `kind = AIRCRAFT-ARC` | [1e-6, 1e4] | [CH05 5.7.3](05_target_models.md#573-parameters) | `SCENARIO` |

## 10.3 Target-definition schema

A `[[target]]` table describes one target. Its `kind` selects the motion input below. A `[[target_group]]` table supplies [sampling parameters](#1037-target-group-schema) for `count` targets, each with its own entry in the [resolved scenario](#1044-resolved-scenario-output).

| Kind in `[[target]]` | Use | Fields in addition to the common fields | Motion model |
|---|---|---|---|
| [`BLAIR-PRESET`](#1032-blair-preset) | Reproduce a reference trajectory | `preset` | [MDL-TGT-BLAIR6-v1](05_target_models.md#mdl-tgt-blair6-v1) |
| [`AIRCRAFT-SEGMENTS`](#1033-aircraft-segments-and-macros) | Specify the path directly | Initial state in `segments`, optional channels and maneuvers | [MDL-TGT-AIRSEG-v1](05_target_models.md#mdl-tgt-airseg-v1) |
| [`AIRCRAFT-ARC`](#1034-aircraft-arc-mdl-scn-arc-v1) | Maneuver at nearly constant range | `arc.slant_range_m`, `arc.alt_m`, `arc.speed_mps`, optional center, direction and turns | [MDL-TGT-AIRSEG-v1](05_target_models.md#mdl-tgt-airseg-v1) after expansion |
| [`AIRCRAFT-RANDOM`](#1035-aircraft-random) (experimental) | Generate maneuvers from an initial state | Initial state in `segments` and the selected variant's `aircraft` parameters | [MDL-TGT-AIRRAND-v1](05_target_models.md#mdl-tgt-airrand-v1) |

**Example [D].** To combine a specified path with a sampled population, replace the `[[target]]` entry in the opening file with the two entries below. At spawn `a1` heads south at 280 m/s. It begins a [right turn](05_target_models.md#527-maneuver-macros-eq-05-017-eq-05-019) at 20 s. Lateral acceleration reaches 3 times standard gravity at 21.9 s, holds until 40 s and returns to zero at 43.5 s. Group `ac` supplies 40 more targets, `ac-0` through `ac-39`, with spawn times from 0 to 10 s. They use the default `maneuver = "NONE"`.

```toml
[[target]]
name = "a1"
kind = "AIRCRAFT-SEGMENTS"
rcs_mean_m2 = 1.0
segments.x0_m = 0.0
segments.y0_m = 80_000.0
segments.alt_m = 5_000.0
segments.speed_mps = 280.0
segments.course_deg = 180.0
segments.macros = [{ type = "TURN", dir = "RIGHT", n_g = 3.0, t_on_us = 20_000_000, t_off_us = 40_000_000 }]

[[target_group]]
name = "ac"
kind = "AIRCRAFT"
count = 40
spawn_us = [0, 10_000_000]
slant_range_m = [20_000.0, 100_000.0]
bearing_max_deg = 60.0
course_spread_deg = 45.0
```

### 10.3.1 Common fields and time origin

All four kinds describe targets of physical class `AIRCRAFT`. A [configuration path](#1013-configuration-paths-and-selectors) selects a target by its name, which must be unique among targets (`E-CFG SCN_TARGET_NAME`). Each target also has a numeric [TargetId](#1036-assigning-targetids-eq-10-006) and a [track class](#1025-track_classclass) known to the run (`E-CFG SCN_TRACK_CLASS`). The parameter tables give full paths, so `target.name` is just `name` inside `[[target]]`.

The initial state applies at `spawn_us`. A breakpoint or maneuver time is an offset from spawn, including in a resolved file.

<a id="eq-10-005"></a>
**EQ-10-005 Time origin** [A] so that the same relative path can start at different times

```math
t_{abs}=t_{spawn}+t_{rel}
```

Here $`t_{abs}`$ is the absolute time, $`t_{spawn}`$ is `spawn_us` and $`t_{rel}`$ is the offset, all in µs. S2 requires spawn before $`T_{end}`$ (`E-CFG SCN_SPAWN_TIME`). The [stop time](05_target_models.md#eq-05-059) $`t_{stop}`$ is the earlier of run end and spawn plus `life_us`, or run end if no lifetime is set.

The following keys set the identity, timing and cue rule. A *cue* is the first position report of a target, and the *cue range* is the slant range within which the radar can receive it. The [table of kinds](#103-target-definition-schema) shows where the `preset` selector applies.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target.name` | — | Name used to select this target | — | `string` | None; required | `^[A-Za-z][A-Za-z0-9_-]{0,31}$` | — | — | `FILE-FORMAT` |
| `target.id` | — | Numeric target identifier | — | `int64` | None | [0, 4294967294] | Reserve a separate block for each group | [A] | `FILE-FORMAT` |
| `target.kind` | — | Form of the motion input | — | `enum{BLAIR-PRESET, AIRCRAFT-SEGMENTS, AIRCRAFT-RANDOM, AIRCRAFT-ARC}` | None; required | — | — | — | `SCENARIO` |
| `target.preset` | — | Number of the reference trajectory | — | `enum{T1, T2, T3, T4, T5, T6}` | None; required if `kind = BLAIR-PRESET` | — | — | — | `SCENARIO` |
| `target.track_class` | — | Name of the target's track class | — | `string` | "aircraft" | `^[a-z][a-z0-9_]{0,31}$` | Use the standard class when no other class is named | [A] | `SCENARIO` |
| `target.spawn_us` | $`t_{spawn}`$ | Absolute spawn time | µs | `int64` | 0 | [0, 2251799813685247] | Start at the beginning of the run by default | [A] | `SCENARIO` |
| `target.life_us` | $`L_{decl}`$ | Duration from spawn | µs | `int64` | None | (0, 2251799813685247] | — | — | `SCENARIO` |
| `target.label` | — | Display label | — | `string` | "" | At most 64 characters | Leave the display text optional | [A] | `USER-PREFERENCE` |
| `target.cue_range_rule` | — | How to obtain the cue range | — | `enum{DECLARED, PD-LEVEL}` | PD-LEVEL | — | Scale the range with the target's detectability | [A] | `SCENARIO` |
| `target.cue_pd` | $`p_*`$ | Requested probability of detection in one dwell | — | `float64` | 0.9 if `cue_range_rule = PD-LEVEL`; otherwise none | [0.5, 0.999] | Use a common detection probability across targets | [A] | `REFERENCE` |
| `target.spawn_outside_ok` | — | Allow a warning for a spawn outside coverage | — | `bool` | false if `kind = BLAIR-PRESET` or `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` or `kind = AIRCRAFT-ARC`; otherwise none | — | Require coverage at spawn by default | [A] | `SCENARIO` |

Three more fields depend on the choice of model or rule.

| Field | When to supply it |
|---|---|
| [`target.rcs_mean_m2`](05_target_models.md#mdl-tgt-rcsmean-v1) | The mean radar cross section (RCS) is required except for `BLAIR-PRESET`, which supplies a default. |
| [`target.rcs.tau_c_s`](05_target_models.md#mdl-tgt-rcscorr-v1) | The correlation time is required for `OU-GRID`. |
| `target.cue_range_m` | `DECLARED` requires a range from 1,000 to 500,000 m for targets and groups under either dwell rule (`E-CFG CFG_REQUIRED` if absent) and ignores `cue_pd`. [`PD-LEVEL`](#1038-cue-range-rule-pd-level-eq-10-013) computes the range and rejects a supplied value (`E-CFG SCN_TARGET_FIELD`). |

S2 removes [inactive keys](#1016a-used-items-and-active-keys) with `W-CFGINACTIVE CFG_INACTIVE_KEY` before S3 checks the remaining fields against each target's kind (`E-CFG SCN_TARGET_FIELD`). For example, `arc.alt_m` on a segment target is inactive if no target uses the arc model. With an arc target in the same file, the field stays active and S3 rejects it on the segment target.

The 500 km input limits do not establish coverage. S3 makes [two coverage checks](05_target_models.md#510-domain-and-error-rules) on an explicit target, at spawn and over its lifetime. Setting `spawn_outside_ok = true` relaxes only the first, changing `E-CFG SCN_SPAWN_COVERAGE` to `W-SPAWNOUT SCN_SPAWN_COVERAGE`.

### 10.3.2 `BLAIR-PRESET`

The `preset` value `T1` through `T6` selects a row of the [reference tables](05_target_models.md#535-recon-fig-tables). The row supplies the initial state and defaults for `rcs_mean_m2` and `life_us`. A supplied mean RCS replaces the default. A shorter life is allowed. A life beyond the row's duration gives `E-CFG CFG_RANGE`.

S3 applies the run's [`RECON-FIG` rules](05_target_models.md#534-recon-fig-reconstruction-rules) or the experimental [`RECON-TEXT` rules](05_target_models.md#536-experimental-recon-text-rules-eq-05-018). S3 writes `AIRCRAFT-SEGMENTS` with the tabulated course, zero initial flight-path angle and the expanded channels. The [T1 vector](../../tests/vectors/TV-SCN-006.toml) gives the horizontal acceleration at each breakpoint.

These paths require `site.face_azimuth_deg = 0` (`E-CFG CFG_COMBINATION`). The default Earth model `CURVED-SPHERE` gives `W-BLAIRGEO SCN_BLAIRGEO` and marks the combination experimental. The [benchmark scenarios](#1063-scn-blair-t1--scn-blair-t6-scn-blair-all) select `FLAT`.

### 10.3.3 `AIRCRAFT-SEGMENTS` and macros

The [`segments` fields](05_target_models.md#529-parameters) give the state at spawn and three channels that control subsequent motion. The required initial fields are `x0_m` and `y0_m` (east and north ground coordinates), `alt_m`, `speed_mps` and `course_deg`. The optional `path_angle_deg` defaults to zero. S2 requires a speed of at least 50 m/s and a horizontal distance $`\sqrt{x_0^2+y_0^2}`$ of at most 500,000 m (`E-CFG CFG_CROSS_KEY`).

Each channel is an array of `[time_us, value]` pairs. Times are nonnegative integers relative to spawn, in strictly increasing order. S3 [checks them](05_target_models.md#522-control-channels-eq-05-011) for every target (`E-CFG SCN_MACRO`). Values are tangential acceleration for `a_t` and horizontal lateral acceleration for `a_h`, both in m/s², or pitch rate in rad/s for `q`. The channel [ramps linearly between pairs and holds its first and last values outside them](05_target_models.md#eq-05-011). An empty channel contributes zero.

A **macro** specifies a maneuver in one inline table of `segments.macros`. [CH05 5.2.7](05_target_models.md#527-maneuver-macros-eq-05-017-eq-05-019) gives the fields, shape and timing for each `type`. For a pitch maneuver, `level = false` counts as absent.

S1 checks every field, including those the selected shape ignores. In macros and [arc turns](#mdl-scn-arc-v1), times are integers, `level` is Boolean and other values are reals or the listed strings. S1 stops at the first bad field in a list. An unknown name gives `E-CFG CFG_UNKNOWN_KEY` even with `--allow-unknown-keys`, a type mismatch gives `E-CFG CFG_TYPE` and an unlisted string gives `E-CFG CFG_ENUM`. S3 reports missing or conflicting macro fields, a turn magnitude that is not positive, invalid timing and overlapping turns as `E-CFG SCN_MACRO`.

With macros, S3 copies `a_t` unchanged. For each remaining channel $`u`$ (`q` or `a_h`), it combines the explicit and macro inputs as follows.

<a id="eq-10-007"></a>
**EQ-10-007 Breakpoint composition** [A] to give coincident inputs a reproducible addition order

```math
u(t)=\bigl(\cdots((u_{exp}(t)+u_1(t))+u_2(t))+\cdots\bigr)+u_{N_\mu}(t),
\qquad t\in\mathcal T
```

For each channel, $`\mathcal T`$ is the sorted union of explicit and macro breakpoint times, without duplicates. At each time $`t`$, start with the [interpolated explicit value](05_target_models.md#eq-05-011) $`u_{exp}(t)`$. Add the $`N_\mu`$ contributions $`u_\mu(t)`$ in file order, using zero outside each macro's span. S3 writes the resulting pairs and clears `segments.macros`.

### 10.3.4 `AIRCRAFT-ARC` (MDL-SCN-ARC-v1)

<a id="mdl-scn-arc-v1"></a>
### MDL-SCN-ARC-v1 Constant-range arc-trajectory template

The template keeps a target near a chosen slant range. The target follows a level arc, leaves it for each full turn and resumes the arc acceleration. Forward motion during the rise and fall of lateral acceleration can leave the target ahead of its starting point after a full turn. The displacement can then cause the range to drift [D].

The inputs are slant range $`R_a`$, altitude $`h_a`$, speed $`v_a`$, center bearing $`B_c`$ relative to the array face and direction $`d`$ ($`+1`$ for `CW`, $`-1`$ for `CCW`). Each entry in `arc.turns` specifies one turn.

| Turn field | Meaning |
|---|---|
| `t_on_us` | Start of the rise in integer µs from spawn. S3 reads an omitted start as zero. |
| `n_g` or `a_pl_mps2` | Exactly one. Convert `n_g` by the run's [acceleration rule](05_target_models.md#eq-05-016) or use the plateau magnitude in m/s² directly. |
| `angle_deg` | Positive course change magnitude in degrees, one through ten full revolutions. S2 supplies `360.0` if omitted. |
| `side` | `TOWARD` starts toward the radar and `AWAY` starts away from it. S2 supplies `TOWARD` if omitted. |

<a id="alg-10-3"></a>
**Algorithm 10.3 EXPAND_ARC**

**1. Find the arc.** The site height is $`h_s`$. S2 requires $`R_a>\lvert h_a-h_s\rvert`$ and $`v_a\ge 50`$ m/s (`E-CFG CFG_CROSS_KEY`). On `CURVED-SPHERE` let $`R_G`$ be the [site radius of curvature](04_coordinates_earth.md#eq-04-021). Before taking the inverse cosine, check that its argument lies strictly between −1 and 1. Otherwise expansion stops.

<a id="eq-10-008"></a>
**EQ-10-008 Ground distance and horizontal radius** [D] from the triangle formed by the site, target and sphere center

```math
\begin{aligned}
\text{CURVED-SPHERE}:\quad
a&=R_G+h_a,\quad b=R_G+h_s,\quad r_a=a,\\
\psi_a&=\arccos\!\left(\frac{(a^2+b^2)-R_a^2}{(2a)b}\right),\\
s_a&=R_G\psi_a,\qquad \rho_a=r_a\sin\psi_a,\\
\text{FLAT}:\quad
s_a&=\sqrt{R_a^2-(h_a-h_s)^2},\qquad \rho_a=s_a .
\end{aligned}
```

Here $`\psi_a`$ is the central angle and $`r_a`$ is the radius at the target's altitude. The ground distance $`s_a`$ locates the target. The horizontal radius $`\rho_a`$ determines how fast the bearing changes.

<a id="eq-10-009"></a>
**EQ-10-009 Signed lateral acceleration on the arc** [D] from the curvature of the level path

```math
a_{arc}=
\begin{cases}
d\,((v_a^2\cos\psi_a)/\rho_a) & \text{CURVED-SPHERE},\\
d\,(v_a^2/s_a) & \text{FLAT}.
\end{cases}
```

Evaluate the cosine again from $`\psi_a`$. The acceleration is positive for a clockwise path, where the radar lies to the right.

**2. Fit each turn in file order.** During a turn the lateral acceleration ramps from $`a_{arc}`$ to a signed plateau and back. The area under this profile determines the change in course, so the plateau duration accounts for both ramps.

Check the fields of a turn before using them. A turn that does not give exactly one of `n_g` and `a_pl_mps2` fails without further checks. The plateau magnitude, given directly or by [`n_g`](05_target_models.md#eq-05-016), must be positive and at most `target_model.aircraft.lat_limit_mps2`. The start must be nonnegative and the angle an allowed multiple of 360°. Report each failed check (`E-CFG SCN_TEMPLATE`) and skip the turn without changing the preceding end time or total duration.

<a id="eq-10-010"></a>
**EQ-10-010 Turn timing** [D] by integrating the two ramps and the plateau

```math
\begin{aligned}
\sigma_j&=\begin{cases}d & \text{TOWARD},\\-d & \text{AWAY},\end{cases}\\
P_j&=\mathrm{llround}\!\left(
\frac{\Theta_j v_a-(\sigma_j a_{arc}+a_{pl,j})
   \left(\mathrm{sec}(\tau_r^{us}+\tau_f^{us})/2\right)}
     {a_{pl,j}}\cdot 10^6\right),\\
t_{off,j}&=(t_{on,j}+\tau_r^{us})+P_j,\qquad
D_j=(t_{off,j}+\tau_f^{us})-t_{on,j}.
\end{aligned}
```

For turn $`j`$, $`t_{on,j}`$ is the start `t_on_us`, $`\Theta_j`$ is `angle_deg` times the [degree-to-radian factor](04_coordinates_earth.md#eq-04-012) $`K_{d2r}`$, $`a_{pl,j}`$ is the plateau magnitude and $`\sigma_j`$ its sign. The [rise and fall times](05_target_models.md#529-parameters) $`\tau_r^{us},\tau_f^{us}`$ are integer µs. Add them before [conversion to seconds](03_execution_semantics.md#eq-03-003). `llround` rounds the plateau length $`P_j`$ to the nearest µs, halfway away from zero. The fall starts at $`t_{off,j}`$, and $`D_j`$ includes the fall.

The plateau length must be positive and the turn must end within the [time range](03_execution_semantics.md#eq-03-002). A turn that fails either check is reported and skipped in the same way. Otherwise add $`D_j`$ to the total and check that the start is at or after the previous turn's end, which includes the fall. After the last turn, check that its end is at most $`L`$, the declared `life_us` or, if absent, $`T_{end}-t_{spawn}`$. If any turn was skipped, expansion stops here because the next step needs the duration of every turn.

**3. Center the sweep.** The sweep is the nominal change in bearing along the arc. Only time outside turns counts [A] because a full turn brings the target close to where it started.

<a id="eq-10-011"></a>
**EQ-10-011 Bearing sweep and initial azimuth**

```math
\Lambda_a=\frac{v_a\,\mathrm{sec}(L-\sum_j D_j)}{\rho_a},
\qquad
A_0=(\alpha_f^{deg}+B_c)K_{d2r}-d\,(\Lambda_a/2).
```

The sweep $`\Lambda_a`$ and initial azimuth $`A_0`$ are in radians. The face azimuth $`\alpha_f^{deg}`$ and $`B_c`$ are in degrees. The nominal sweep must fit the face's bearing interval, $`\lvert B_c\rvert+\Lambda_a/(2K_{d2r})\le 60`$.

**4. Start tangent to the arc.** Compute the ground coordinates first. On `FLAT` the initial course is $`\chi_0=A_0+d\,(\pi/2)`$. On `CURVED-SPHERE` recompute distance $`s`$ and azimuth $`A`$ from those coordinates before forming the local axes.

<a id="eq-10-012"></a>
**EQ-10-012 Initial coordinates and curved-Earth course** [D] by projecting the tangent onto local east and north

```math
\begin{aligned}
x_0&=s_a\sin A_0,\qquad y_0=s_a\cos A_0,\\
s&=\sqrt{x_0^2+y_0^2},\qquad A=\mathrm{atan2}(x_0,y_0),\qquad\psi=s/R_G,\\
\hat{\mathbf e}_{out}&=(\cos\psi\sin A,\ \cos\psi\cos A,\ -\sin\psi),\\
\hat{\mathbf e}_h&=d\,(\hat{\mathbf e}_{out}\times\hat{\mathbf u}_0),\\
\chi_0&=\mathrm{atan2}(\hat{\mathbf e}_h\cdot\hat{\mathbf e}_0,\,
                        \hat{\mathbf e}_h\cdot\hat{\mathbf n}_0).
\end{aligned}
```

Use the [position at height](04_coordinates_earth.md#eq-04-024) $`h_a`$ to form [up](04_coordinates_earth.md#eq-04-023) $`\hat{\mathbf u}_0`$ and [east and north](04_coordinates_earth.md#eq-04-025) $`\hat{\mathbf e}_0,\hat{\mathbf n}_0`$. Divide each component by the norm when normalizing. The outward direction $`\hat{\mathbf e}_{out}`$ and up give the heading $`\hat{\mathbf e}_h`$. Write $`\chi_0/K_{d2r}`$ using the [course folding rule](05_target_models.md#5112-aircraft-eq-05-063).

**5. Write the motion.** On successful expansion S3 replaces `arc` with `segments`, preserving speed and altitude and setting the initial flight-path angle to zero. Of the three channels, only `a_h` is nonempty. It begins at $`(0,a_{arc})`$. Append these breakpoints in order for each turn, skipping a time equal to the last one written.

| Time from spawn (µs) | Lateral acceleration (m/s²) |
|---|---|
| $`t_{on,j}`$ | $`a_{arc}`$ |
| $`t_{on,j}+\tau_r^{us}`$ | $`\sigma_j a_{pl,j}`$ |
| $`t_{off,j}`$ | $`\sigma_j a_{pl,j}`$ |
| $`t_{off,j}+\tau_f^{us}`$ | $`a_{arc}`$ |

After the target checks, S3 scans each `AWAY` interval on the target's absolute time grid, from the start of the rise through the end of the fall, including either endpoint if sampled. It reports the first sample in each interval whose slant range exceeds the [upper receive limit](04_coordinates_earth.md#eq-04-037) of the longest dwell.

**Example [D].** Two full turns leave only 78.953162 s of a 180 s flight for the sweep. To use the turns of [SCN-ARC-SINGLE](../../scenarios/scn_arc_single.toml) at the opening target's 90 km range, append these lines to its `[[target]]` entry.

```toml
arc.turns = [
  { t_on_us = 40_000_000, n_g = 3.0, side = "TOWARD" },
  { t_on_us = 110_000_000, n_g = 5.0, side = "AWAY" },
]
```

Each turn defaults to 360°. The [90 km case](../../tests/vectors/TV-SCN-011.toml) uses `CURVED-SPHERE`, latitude and face azimuth 0°, site height 0 m, `CW`, center bearing 0°, altitude 5,000 m and speed 280 m/s. The target starts at time zero and lasts until run end. With the default [meaning of `n_g`](05_target_models.md#eq-05-016) (`LATERAL`), standard gravity 9.80665 m/s², a 1.9 s rise and a 3.5 s fall, [EQ-10-010](#eq-10-010) gives these times.

| Start (µs) | Side and `n_g` | Plateau (µs) | Fall starts (µs) | Turn ends (µs) |
|---|---|---|---|---|
| 40,000,000 | `TOWARD`, 3 | 57,019,250 | 98,919,250 | 102,419,250 |
| 110,000,000 | `AWAY`, 5 | 33,227,588 | 145,127,588 | 148,627,588 |

The arc needs 0.872050313 m/s² at a ground distance of 89,826.431 m. The sweep is 0.245921444 rad, so the initial azimuth is −7.04513042° and the course is 82.95417320080809°.

The first turn ends about 733 m ahead along the tangent at its start. At [50,000 µs intervals](#1023-run-and-scenario) the range varies from about 84,677 to 93,233 m. After the second turn it stays within 170 m of 90 km. The final sample at 179.95 s has bearing 7.99°, beyond the nominal endpoint of 7.05°.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target.arc.slant_range_m` | $`R_a`$ | Nominal slant range from the site | m | `float64` | None; required if `kind = AIRCRAFT-ARC` | (0, 500000] | — | — | `SCENARIO` |
| `target.arc.alt_m` | $`h_a`$ | Altitude of the arc | m | `float64` | None; required if `kind = AIRCRAFT-ARC` | [0, 20000] | — | — | `SCENARIO` |
| `target.arc.speed_mps` | $`v_a`$ | Speed along the arc | m/s | `float64` | None; required if `kind = AIRCRAFT-ARC` | (0, 1000] | — | — | `SCENARIO` |
| `target.arc.center_bearing_deg` | $`B_c`$ | Center bearing relative to the face azimuth | deg | `float64` | 0.0 if `kind = AIRCRAFT-ARC`; otherwise none | [-60, 60] | Center the sweep on the face by default | [A] | `SCENARIO` |
| `target.arc.direction` | $`d`$ | Direction of travel | — | `enum{CW, CCW}` | CW if `kind = AIRCRAFT-ARC`; otherwise none | — | Choose increasing bearing by default | [A] | `SCENARIO` |
| `target.arc.turns` | — | Array of inline turn tables | — | `turn-list` | [] if `kind = AIRCRAFT-ARC`; otherwise none | — | Allow uninterrupted flight along the arc | [A] | `SCENARIO` |

**Record of MDL-SCN-ARC-v1** ([registry](../../registry/scn.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (default) [A] uses full turns to resume nearly the original course. |
| Domain and errors | A failed S3 geometry, turn, sweep or receive-window check gives `E-CFG SCN_TEMPLATE`. |
| Code | [Arc construction](../../src/world/scenario/arc.cpp), [expansion and receive-window check](../../src/world/scenario/resolver.cpp) |
| Tests | [TV-SCN-011](#tv-scn-011), [TST-SCN-014](#tst-scn-014) |

### 10.3.5 `AIRCRAFT-RANDOM`

An explicit `AIRCRAFT-RANDOM` target selects an experimental kind (`EXPERIMENTAL_VARIANT`). It has the [initial state](#1033-aircraft-segments-and-macros) but no explicit channels or macros. All random maneuvers in the run use the same [MDL-TGT-AIRRAND-v1](05_target_models.md#mdl-tgt-airrand-v1) variant. Its [parameter table](05_target_models.md#545-parameters) gives the defaults and the fields an explicit target must supply.

S2 checks the [relations among the maneuver parameters](05_target_models.md#510-domain-and-error-rules) (`E-CFG CFG_CROSS_KEY`). S3 also checks the speed-dependent limit and the window end for `WEAVE` (`E-CFG SCN_GEN_PARAM`).

| Variant | Input and expansion |
|---|---|
| `MARKOV-CT` (default) | `aircraft.markov` supplies turn and straight-flight parameters. S3 generates turns until the target stops and writes `AIRCRAFT-SEGMENTS` with the turns in `a_h`. |
| `SINGER-LAT` (experimental) | `aircraft.singer` supplies acceleration standard deviation and correlation time. The target retains its kind and parameters, so the motion can be regenerated from its [trajectory stream](#1041-generation-order-and-randomness-eq-10-014). |
| `WEAVE` (experimental) | `aircraft.weave` specifies an oscillation. Its amplitude in rad/s times the initial speed must not exceed `target_model.aircraft.lat_limit_mps2`. The target retains its kind and parameters. |

### 10.3.6 Assigning TargetIds (EQ-10-006)

The TargetId selects [random streams](03_execution_semantics.md#361-purpose-codes) for population sampling, motion, RCS, phase and cue errors. It also [breaks ties between simultaneous cues](03_execution_semantics.md#322-queued-events). Explicit targets either all declare `id` or all take their zero-based file positions. Each group has a separate block, so its size does not change the numbers in later groups.

<a id="eq-10-006"></a>
**EQ-10-006 TargetId** [A] to keep member numbers stable when counts change (ADR-1002)

```math
\mathrm{TargetId}=
\begin{cases}
\mathrm{id}\ \text{if declared, otherwise }i
 & \text{explicit target},\\
(g+1)B_{ID}+m & \text{group member},
\end{cases}
\qquad B_{ID}=2^{16}.
```

The explicit position $`i`$, group position $`g`$ in file order and member position $`m`$ within its group all start at zero. A group of size zero retains its position.

S2 checks the following rules in order (`E-CFG SCN_TARGET_ID`). Once all S2 checks pass, it sorts explicit targets by TargetId before hashing.

1. There may be at most 65,534 groups. With any group present, at most 65,536 explicit targets fit in the first block.
2. In a mixed declaration S2 reports each missing `id` and ends the assignment check.
3. When all IDs are declared, S2 reports each duplicate after the first occurrence and, with groups, each value of 65,536 or more.

**Example [D].** With three unnumbered explicit targets and group counts 50 and 10, the IDs are 0, 1, 2, then 65,536 through 65,585 and 131,072 through 131,081. Increasing the first count to 100 adds 65,586 through 65,635. The second group still starts at 131,072.

### 10.3.7 Target-group schema

A `[[target_group]]` table describes `count` targets. Its `kind` is their physical class, always `AIRCRAFT`. The [generator](#104-generator-and-resolved-scenario-mdl-scn-mixgen-v1) gives each member a name formed from the group name, a hyphen and the decimal member index, starting at zero. Group names must be unique among groups and member names among all targets (`E-CFG SCN_TARGET_NAME`).

| How a member gets its fields | Fields |
|---|---|
| Fixed by the group | `track_class`, `life_us` if present, `maneuver` and the mean RCS if `rcs_mean_m2` is supplied |
| Drawn from intervals | Spawn, slant range, altitude and speed use the two endpoints. Bearing and course offset use symmetric intervals about zero. |
| Drawn by type | One index selects `rcs_set_m2` and, when present, the corresponding `turn_g_set` entry. |
| Passed on from the group | `cue_range_rule`, `cue_pd`, `cue_range_m`, `rcs.tau_c_s` and, for `RANDOM`, the active `aircraft.markov`, `aircraft.singer` or `aircraft.weave` parameters |
| Set for every member | Initial flight-path angle 0°, `spawn_outside_ok = false` and an empty label. The group's `label` stays with the group. |

**Fields passed on to members.** S1 checks these fields against the type and range of the corresponding target field. S2 neither requires nor fills them, so $`\mathcal C`$ holds only those the group declares. When S3 needs a value, it uses the group's declaration or the applicable `AIRCRAFT-RANDOM` default, if any. If the maneuver needs a value that has neither, S3 names the missing field (`E-CFG SCN_GEN_PARAM`). Once the member's kind is known, S3 fills its remaining active defaults.

**Once per group.** S2 checks the upper spawn endpoint against the run end (`E-CFG SCN_SPAWN_TIME`) and applies the [cross-key rules](#1052a-cross-key-rules-cfg_cross_key-s2). S3 skips a repeated group name. For each other group, even with `count = 0`, it checks the following conditions in order and skips generation if any fail. The error is `E-CFG SCN_GEN_PARAM` unless indicated otherwise.

1. Active `aircraft` parameters require `maneuver = "RANDOM"`. The track class must exist (`E-CFG SCN_TRACK_CLASS`).
2. The two endpoints of `spawn_us`, `slant_range_m`, `alt_m` and `speed_mps` must be in nondecreasing order. The lower slant range must exceed the greatest possible height difference from the site, $`R_{lo}>\max(h_{hi}-h_s,h_s-h_{lo})`$, so that every sampled altitude admits a ground point.
3. After defaults, exactly one of a fixed mean RCS and an RCS set must remain. A turn set requires an RCS set of equal length. Declaring an RCS set, even with the default values, suppresses the default turn set.
4. For `RANDOM` with `MARKOV-CT` or `SINGER-LAT`, check the [variant parameters](05_target_models.md#510-domain-and-error-rules). For `MARKOV-CT` the acceleration from **every** turn limit must reach `aircraft.markov.accel_min_mps2`.
5. `PD-LEVEL` excludes `cue_range_m` and `DECLARED` requires it.

**For each member.** Only `MARKOV-CT` uses the [type-specific acceleration cap](05_target_models.md#5112-aircraft-eq-05-063), the smaller of `aircraft.markov.accel_max_mps2` and the acceleration from the selected turn limit when paired. S3 checks `WEAVE` with the [drawn speed and spawn time](#1035-aircraft-random) before trying positions. The speed interval admits any positive endpoint up to 1,000 m/s. The [motion check](05_target_models.md#510-domain-and-error-rules) enforces a minimum of 50 m/s on the realized path (`E-CFG SCN_AIRCRAFT_DOMAIN`). For `OU-GRID`, run assembly reports `E-CFG CFG_REQUIRED` for each member missing `rcs.tau_c_s`.

The table gives the group keys. The [common fields](#1031-common-fields-and-time-origin) and [random-motion parameters](05_target_models.md#545-parameters) supply the rows for fields passed on to members. S1 treats any other group field as an [unknown key](#1017-schema-definition-and-file) (`E-CFG CFG_UNKNOWN_KEY` by default).

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target_group.name` | — | Group name and prefix of member names | — | `string` | None; required | `^[A-Za-z][A-Za-z0-9_-]{0,23}$` | — | — | `FILE-FORMAT` |
| `target_group.kind` | — | Physical class | — | `enum{AIRCRAFT}` | None; required | — | — | — | `EXPERIMENT` |
| `target_group.count` | $`N_g`$ | Number of members | — | `int64` | None; required | [0, 65535] | — | — | `EXPERIMENT` |
| `target_group.track_class` | — | Track class for all members | — | `string` | "aircraft" | `^[a-z][a-z0-9_]{0,31}$` | Use the standard class by default | [A] | `EXPERIMENT` |
| `target_group.label` | — | Display label for the group | — | `string` | "" | At most 64 characters | Allow groups without display text | [A] | `USER-PREFERENCE` |
| `target_group.spawn_us` | $`[t_a,t_b]`$ | Interval of absolute spawn times | µs | `array<int64>` | None; required | [0, 2251799813685247]; Length 2 | — | — | `SCENARIO` |
| `target_group.life_us` | $`L_{decl}`$ | Lifetime of each member | µs | `int64` | None | (0, 2251799813685247] | — | — | `SCENARIO` |
| `target_group.slant_range_m` | $`[R_{lo},R_{hi}]`$ | Initial slant range interval | m | `array<float64>` | None; required if `kind = AIRCRAFT` | (0, 500000]; Length 2 | — | — | `SCENARIO` |
| `target_group.bearing_max_deg` | $`B_{max}`$ | Half-width of the bearing interval | deg | `float64` | None; required if `kind = AIRCRAFT` | (0, 60] | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 4-1 | [P] | `SCENARIO` |
| `target_group.alt_m` | $`[h_{lo},h_{hi}]`$ | Altitude interval | m | `array<float64>` | [790.0, 4570.0] if `kind = AIRCRAFT`; otherwise none | [0, 20000]; Length 2 | Blair and Watson, pp. 4-2, 4-6 (T4, T6) | [P] | `REFERENCE` |
| `target_group.speed_mps` | $`[v_{lo},v_{hi}]`$ | Speed interval | m/s | `array<float64>` | [251.0, 457.0] if `kind = AIRCRAFT`; otherwise none | (0, 1000]; Length 2 | Blair and Watson, p. 4-2 (T3, T4) | [P] | `REFERENCE` |
| `target_group.course_spread_deg` | $`\Delta\chi`$ | Half-width of the course offset about the approach direction, the [initial azimuth plus 180°](05_target_models.md#eq-05-063) | deg | `float64` | None; required if `kind = AIRCRAFT` | [0, 180] | — | — | `SCENARIO` |
| `target_group.rcs_set_m2` | — | Mean radar cross sections sampled with equal probability | m² | `array<float64>` | [4.0, 2.0, 1.5, 1.7, 1.2, 1.9] if `kind = AIRCRAFT` and `undeclared rcs_mean_m2`; otherwise none | [1e-6, 1e4]; Length 1 to 64 | Blair and Watson, pp. 4-1, 4-2, 4-6 | [P] | `REFERENCE` |
| `target_group.rcs_mean_m2` | $`\bar\sigma`$ | One mean radar cross section for every member | m² | `float64` | None | [1e-6, 1e4] | Hold mean RCS fixed across members | [A] | `REFERENCE` |
| `target_group.turn_g_set` | — | Turn limits in multiples of standard gravity, indexed like `rcs_set_m2` | — | `array<float64>` | [3.0, 4.0, 4.0, 6.0, 7.0, 7.0] if `kind = AIRCRAFT` and `undeclared rcs_set_m2` and `undeclared rcs_mean_m2`; otherwise none | [1, inf); Length of `target_group.rcs_set_m2` | Blair and Watson, pp. 4-1, 4-2, 4-6. The default pairs belong to targets T1 to T6 in this order. Pair by index to preserve the type association | [P] / [A] | `REFERENCE` |
| `target_group.maneuver` | — | Choice of maneuver | — | `enum{NONE, RANDOM}` | NONE if `kind = AIRCRAFT`; otherwise none | — | Allow straight flight without maneuver parameters | [A] | `SCENARIO` |

### 10.3.8 Cue-range rule `PD-LEVEL` (EQ-10-013)

`PD-LEVEL` converts a requested single-dwell probability of detection $`p_*`$ (`cue_pd`) into a slant range threshold for the [cue-time test](05_target_models.md#eq-05-060). The range depends on mean RCS and radar settings. The path and coverage determine whether and when the target qualifies for a cue.

The [one-dwell inversion](05_target_models.md#mdl-tgt-cue-v1) finds the required mean signal-to-noise ratio (SNR) $`\bar S_{req}`$ in linear units. It seeks the lowest SNR at which the [N5 detection probability](03_execution_semantics.md#3105-n5-pd-mixture-series-detection-probability) $`P_d^{N5}`$ for one dwell ($`k=1`$) reaches $`p_*`$ with `radar_control.pfa_lin` and the run's fluctuation model.

<a id="eq-10-013"></a>
**EQ-10-013 Cue range** [D] from the [link equation](06_radar_sensor_model.md#mdl-rad-link-v1) with [sensitivity time control](06_radar_sensor_model.md#eq-06-002) (STC)

```math
\begin{aligned}
\bar S_{req}&=(P_d^{N5})^{-1}(p_*\,;\,k=1),\\
K_{cue}&=(\Omega_0\tau_e(w))\bar\sigma,\qquad
R_4=(K_{cue}/\bar S_{req})^{0.25},\\
R_*&=\begin{cases}
R_4 & R_4\ge R_{stc},\\
\left(K_{cue}/(\bar S_{req}R_{stc}^{n_{stc}})\right)^{1/(4-n_{stc})}
 & R_4\lt R_{stc},\quad 0\le n_{stc}\lt4,\\
0 & R_4\lt R_{stc},\quad n_{stc}\ge4,
\end{cases}\\
R_{cue}&=\min(R_{cap},\max(1000,R_*))\quad\text{m}.
\end{aligned}
```

The upper limit $`R_{cap}`$ for this automatic calculation is 500,000 m under `BY-RANGE` and 200,000 m under `BLAIR`. The limit depends on the variant even if the two dwell limits are equal. Coverage is a separate test. A [declared range](#1031-common-fields-and-time-origin) can reach 500,000 m with either rule.

The link product $`K_{cue}`$ assumes unit pattern gain [A] to set the range independently of pointing. It uses the linear link constant $`\Omega_0`$, [pulse duration](06_radar_sensor_model.md#mdl-rad-waveform-v1) $`\tau_e`$ in seconds for waveform $`w`$ (`radar.waveform.id`) and mean RCS $`\bar\sigma`$ in m². $`R_4`$ is the range before STC. $`R_{stc}`$ and $`n_{stc}`$ are `radar.stc.range_m` and `radar.stc.exponent` (an integer from 0 to 8).

In the third branch the SNR cannot reach the requested level inside the STC region, so PHAROS sets the raw range $`R_*`$ to zero [A] to select the minimum permitted cue range. Any clamp gives `W-CUECLAMP SCN_CUECLAMP`. [CH05 5.9.2](05_target_models.md#mdl-tgt-cue-v1) gives the evaluation order.

**Example [D].** This example shows how the STC exponent affects a target with a small RCS. For [TV-SCN-008](../../tests/vectors/TV-SCN-008.toml), take Swerling 3, $`p_*=0.9`$, false-alarm probability $`10^{-6}`$, the `PUBLISHED` link constant `0x1.7ccb513534a81p+85`, waveform 8 (93.6 µs), mean RCS 0.001 m², $`R_{stc}=30{,}000`$ m and $`n_{stc}=3`$. After 37 halvings $`\bar S_{req}=53.65321220617159`$, giving $`R_4\approx17{,}800`$ m. The second branch gives 3,718.059679 m. Changing just the exponent to 4 selects the third branch and gives 1,000 m after clamping.

### 10.3.9 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-scn-009"></a>REQ-SCN-009 | S2 and the generator shall assign IDs by [EQ-10-006](#eq-10-006). | Exact set of 63 IDs for 3 explicit targets and groups of 50 and 10. The 50- and 100-member sets share exactly 50 IDs. | [test_ids.cpp](../../tests/unit/config/test_ids.cpp) `[config][ids][TV-SCN-004]` |
| <a id="req-scn-010"></a>REQ-SCN-010 | S3 shall compose channels by [EQ-10-007](#eq-10-007) and leave the resolved macro list empty. | Six horizontal breakpoints in the addition case, including 12 m/s² at 21,900,000 µs. All ten T1 times and binary64 values exact after normalizing zero. | [test_resolver.cpp](../../tests/unit/scenario/test_resolver.cpp) `[scenario]` and `[scenario][tv]` |
| <a id="req-scn-011"></a>REQ-SCN-011 | S3 shall expand `AIRCRAFT-ARC` into `AIRCRAFT-SEGMENTS` by [Algorithm 10.3](#alg-10-3). | At 90 km, exact breakpoint times and course, with relative error at most $`10^{-12}`$ for the acceleration values. At 90 and 125 km the maximum sampled range error before the first turn is at most 1 mm. At 125 km the maximum sampled range is 128,228.6 m within 1 m and strictly below the 1 ms receive limit of 135,865.9 m. | [test_cue_arc.cpp](../../tests/unit/scenario/test_cue_arc.cpp) `[scenario][tv][TST-SCN-014]` |
| <a id="req-scn-012"></a>REQ-SCN-012 | S3 shall write [EQ-10-013](#eq-10-013) to `cue_range_m` for `PD-LEVEL`. | Ten ranges within $`10^{-9}`$ relative. At 1 m² the resolved value is 100,096.76229735876 m within the same tolerance, with `DECLARED` and the original probability recorded. | [test_cue_arc.cpp](../../tests/unit/scenario/test_cue_arc.cpp) `[scenario][tv]` |

## 10.4 Generator and resolved scenario (MDL-SCN-MIXGEN-v1)

<a id="mdl-scn-mixgen-v1"></a>
### MDL-SCN-MIXGEN-v1 Target-group generator

Before the run, S3 turns each [group declaration](#1037-target-group-schema) into individual targets. It fixes a member's spawn time, speed, mean RCS and maneuver, then looks for an acceptable placement. A failed spawn check leads to a new position. A separation conflict in `REDRAW` also leads to a new course offset.

### 10.4.1 Generation order and randomness (EQ-10-014)

Explicit targets come first in ascending [TargetId](#eq-10-006), followed by groups in file order and members in ascending index within each group. Each accepted target joins the set against which later placements are checked.

Each sampled parameter $`j`$ of a member has a [`SCENARIO` stream](03_execution_semantics.md#361-purpose-codes) keyed by $`(M,r,1,\mathrm{TargetId},j)`$. A draw advances just that stream by one `uniform01`, even when the endpoints coincide. The last column gives the rejection causes that advance each stream.

| $`j`$ | First draw, in order | Draw again after |
|---|---|---|
| 0 | Spawn time in `spawn_us` | Never |
| 1 | Slant range in `slant_range_m` | Spawn or separation |
| 2 | Bearing between $`-B_{max}`$ and $`B_{max}`$ relative to the face | Spawn or separation |
| 3 | Altitude in `alt_m` | Spawn or separation |
| 4 | Speed in `speed_mps` | Never |
| 5 | Course offset between $`-\Delta\chi`$ and $`\Delta\chi`$ | Separation only |
| 6 | Index in `rcs_set_m2`, even for a single entry. No draw for fixed `rcs_mean_m2`. | Never |

<a id="eq-10-014"></a>
**EQ-10-014 Parameter sampling** [A] to sample intervals and set entries independently

```math
\begin{aligned}
x_j &=x_{lo}+(x_{hi}-x_{lo})u_{j,n_j},\\
i_j &=\min(\lfloor u_{j,n_j}K\rfloor,K-1),\\
t_{spawn}&=\mathrm{llround}\!\left(t_a+(t_b-t_a)u_{0,n_0}\right).
\end{aligned}
```

Here $`u_{j,n_j}`$ is draw $`n_j`$ of stream $`j`$, counting from one. The first line maps interval endpoints $`x_{lo},x_{hi}`$ to a sample $`x_j`$. The second selects a zero-based index $`i_j`$ among $`K`$ entries. The last converts the two spawn endpoints $`t_a,t_b`$ to binary64 before subtraction and rounds the sampled time to the nearest µs, halfway away from zero.

**Position and course.** The sampled range, bearing, altitude and course offset determine the [ground point and course](05_target_models.md#5112-aircraft-eq-05-063). A new bearing can therefore change the course even when the offset stays fixed.

**Maneuver draws.** A random maneuver uses the member's [`TRAJECTORY` stream](03_execution_semantics.md#361-purpose-codes). [Algorithm 10.2](#alg-10-2) counts the draws at each step and [CH05 5.4](05_target_models.md#mdl-tgt-airrand-v1) defines the motion they produce.

### 10.4.2 Acceptance checks and redraws (EQ-10-015)

Every generated placement must pass the spawn check $`S`$. PHAROS reconstructs the [initial position](05_target_models.md#eq-05-012) $`\mathbf p_0`$ from the fields it would write. It checks [coverage](04_coordinates_earth.md#eq-04-038) at that instant. Only then does it compare [geometric elevation](04_coordinates_earth.md#eq-04-009) with `scenario.min_elev_deg`.
Use the longest dwell for spawn and separation checks. A different receive window can change which attempts pass, including attempts rejected before the first accepted target. The same seed can therefore produce different placements. For a policy comparison keep the radar settings fixed and check that the [truth streams](12_logs_manifest.md#1281-streams-and-versions) agree.

A passing placement gets a trajectory check and positions on the [scenario grid](#1023-run-and-scenario). If no covered sample meets the [cue-range test](05_target_models.md#eq-05-060), `W-NOCUE SCN_NOCUE` does not trigger a redraw.

For a [separation conflict](#mdl-scn-minsep-v1), the default `REDRAW` rejects the placement and `WARN` keeps it with one warning. The experimental `OFF` skips the test.

<a id="eq-10-015"></a>
**EQ-10-015 Placement acceptance** [A] to enforce separation only in the mode that resamples conflicts

```math
\begin{aligned}
S&=C(\mathbf p_0;\tau_e(w),0)\ \land\ E(\mathbf p_0)\ge E_{min},\\
\mathrm{acc}_{ac}&=S\ \land
 \begin{cases}
 \displaystyle\bigwedge_{\ell\in\mathcal A}\mathrm{MS}(i,\ell)
       & \text{REDRAW},\\
 \mathrm{true} & \text{WARN or OFF}.
 \end{cases}
\end{aligned}
```

Here $`C`$ denotes coverage, $`E`$ elevation and $`E_{min}`$ the configured minimum converted to radians. For candidate $`i`$, $`\mathrm{MS}(i,\ell)`$ means no violation with target $`\ell`$ in the accepted set $`\mathcal A`$. Acceptance concerns the placement. A motion error on an accepted path still fails validation.

If all $`N_{rd}=100`$ [attempts](#1023-run-and-scenario) fail, the member gives `E-CFG SCN_REDRAW_LIMIT` at its spawn time and generation continues with the next member.

### 10.4.3 Pseudocode

The algorithm distinguishes errors that end work on a member from failures that cost one attempt. Its inputs are the resolved configuration $`\mathcal C`$, master seed $`M`$ and run index $`r`$. Each draw count is the number of uniforms consumed. Separation follows the [conflict order](#mdl-scn-minsep-v1), while the [load estimate](#1054-load-estimate-eq-10-018-eq-10-019) uses the base scenario's static tables.

<a id="alg-10-2"></a>
**Algorithm 10.2 GENERATE**

```text
Start with an empty accepted set A and empty sets of target and group names.
If C has neither targets nor groups, report E-CFG SCN_NO_TARGET unless the input is FULL
    or CONFIG with nonempty meta.resolved_from.
For each explicit target in increasing TargetId:
    Reserve its name. On a duplicate, report E-CFG SCN_TARGET_NAME and continue.
    Check fields, expand the target and resolve its cue range. Stop at the first failed step.
        MARKOV-CT uses 4 draws per cycle.
    On failure continue to the next target.
    Check the target and build its grid. Keep the diagnostics.
        SINGER-LAT uses 2 draws per normal sample.
    If no grid was built, continue to the next target.
    Check AWAY intervals, write spawn values and add the target to A.
Unless separation is OFF:
    Visit explicit pairs by increasing larger ID, then increasing smaller ID.
    Warn once per violating pair (W-MINSEP SCN_MINSEP) at its first violation.

For each group g in file order:
    Reserve its group name. On a duplicate, report E-CFG SCN_TARGET_NAME and skip it.
    Check the group. On failure skip its members.
    For m from 0 through count - 1:
        Form the ID and name. Draw spawn (1 draw, stream 0).
        Reserve the target name. On a duplicate, report E-CFG SCN_TARGET_NAME
            at spawn and continue to the next member.
        Draw streams 1 through 5 in order (5 draws).
        If sampling a type, draw stream 6 (1 draw).
        Set mean RCS and stop time.
        For MARKOV-CT, cap and expand turns (4 draws per cycle).
        For WEAVE, check the maneuver at the drawn speed.
        Form the member and apply target defaults.
        If the maneuver passed, resolve cue range once, holding its messages.
        On failure retain the diagnostics and continue to the next member.

        For attempt from 1 through N_rd:
            Compute the ground point. On a curved-Earth cosine outside
                [-1, 1], report E-CFG SCN_GEN_PARAM and leave the attempt loop.
            Set the initial state including the folded course.
            If S fails:
                Count a spawn rejection. Draw 1, 2, 3 (3 draws).
                Continue to the next attempt.
            Check the target and build its grid, holding this attempt's messages.
                SINGER-LAT restarts with 2 draws per normal sample.
            If no grid was built:
                Retain the target check messages and leave the attempt loop.
            Unless OFF, find the first conflict with A in the specified order.
            If a conflict exists in REDRAW:
                Discard this attempt's messages. Count a separation rejection.
                Draw 1, 2, 3, 5 (4 draws). Continue to the next attempt.
            Write origin and spawn values.
            Retain the cue-range messages, then this attempt's messages.
            If a conflict exists in WARN, append W-MINSEP SCN_MINSEP.
            Count the accepted attempt number and add the member to A.
            Leave the attempt loop.
        If N_rd placements were rejected, report E-CFG SCN_REDRAW_LIMIT.
    Compute the group's attempt mean.
If the base scenario has a usable alg.edf table for the class of every target in A, estimate load.
Form the FULL scenario in TargetId order, compute its hash and sort messages.
```

An empty sampling interval yields a valid grid with no samples.

### 10.4.4 Resolved scenario output

After validation and run assembly succeed, `scenario.resolved.toml` contains the resolved scenario $`\mathcal S`$. It records each target with its `name`, `id` and `track_class` in [canonical form](#1018-writing-resolved-files-in-canonical-form). S3 removes `target_group`, orders `target` by TargetId and sets `meta.resolution = "FULL"`. If there are no members or explicit targets, it omits both arrays. The file still contains the classes of empty groups and the policy settings for those classes, so it can be [run again](#1018-writing-resolved-files-in-canonical-form).

The target's `kind` selects the motion model for the written path. Presets, arcs, `NONE` members and Markov paths use `AIRCRAFT-SEGMENTS` with empty `segments.macros`. Singer and weave paths use `AIRCRAFT-RANDOM` with their active parameters. For a computed cue range the operational fields become `cue_range_rule = "DECLARED"` and `cue_range_m`, with `cue_pd` moved into `origin`.

The following fields identify how each target was generated and where it starts. S1 passes them through on resolved input without schema checks. They are excluded from the [scenario hash](#eq-10-004).

| Field within `[[target]]` | Meaning and presence |
|---|---|
| `origin.kind` | Original explicit kind or `GROUP` for a generated member |
| `origin.group`, `origin.member`, `origin.attempts` | Members only. Group name, zero-based index and one-based accepted attempt number |
| `origin.maneuver` | Members only. `NONE` or the selected random-motion variant name |
| `origin.type_index`, `origin.turn_g` | A sampled set gives a zero-based index. Only a paired turn set gives the corresponding limit, even if the maneuver does not use it. |
| `origin.preset`, `origin.variant` | Preset number and reconstruction variant for `BLAIR-PRESET` |
| `origin.cue_range_rule`, `origin.cue_pd` | Added only by `PD-LEVEL` conversion. They retain the original rule and requested probability. |
| `derived.spawn_range_m`, `derived.spawn_bearing_deg`, `derived.spawn_elev_deg` | Slant range, bearing and elevation recomputed from the initial state for every target. All three are zero below 1 m. |
| `derived.arc_s_m`, `derived.arc_a_mps2`, `derived.arc_a0_deg` | Expanded arcs only. Ground distance $`s_a`$, signed acceleration $`a_{arc}`$ and initial azimuth $`A_0`$ in degrees |

**Example [D].** The first member of the [three-member curved-Earth case](../../tests/vectors/TV-SCN-009.toml) shows how the [resolved target](../../tests/unit/scenario/test_generator.cpp) records both the computed cue range and the probability that selected it.

```toml
cue_range_m = 110775.27705502776
cue_range_rule = "DECLARED"
origin.cue_pd = 0.9
origin.cue_range_rule = "PD-LEVEL"
```

### 10.4.5 Properties

With the same build, $`M`$, $`r`$ and other settings, changing the `count` of one group preserves all earlier targets and the members common to both sizes of that group. Their IDs, draws and predecessors are identical.

Later groups retain their IDs and initial draws. In `REDRAW` a new target can displace a later member, whose replacement can in turn displace another member. In `WARN` the placements stay fixed but the warnings can change. In `OFF` there is no separation dependency. With [common random numbers](03_execution_semantics.md#363-what-crn-does-and-does-not-guarantee), different coverage, separation or radar settings can still change which placements pass or what cue ranges they receive.

The generator draws range, bearing and altitude uniformly over their respective intervals. The distribution of accepted positions is conditioned on passing the checks. For example, a distant, low target is more likely to fail the minimum elevation check than a nearer target at the same altitude. Under `REDRAW` each later member also has more targets to avoid. The [manifest](12_logs_manifest.md#1271-fields) counts rejections by group and cause in `scenario.groups`.

**Record of MDL-SCN-MIXGEN-v1** ([registry](../../registry/scn.toml))

| Field | Specification |
|---|---|
| Variants | `BLAIR-SPEC` (default) [A] draws members individually so each placement can be checked against those already accepted (ADR-1002). |
| Domain and errors | [Group checks](#1037-target-group-schema) and [placement failures](#1042-acceptance-checks-and-redraws-eq-10-015) |
| Random draws | [Parameter streams and motion draws](#1041-generation-order-and-randomness-eq-10-014) and [consumption by step](#alg-10-2) |
| Numerical method | [Coverage at spawn](04_coordinates_earth.md#eq-04-038) and [grid separation](#eq-10-017) |
| Deviations | PRM-101 specifies the beamwidth used for separation. PRM-518 omits the [18 dB mean-SNR condition](05_target_models.md#5112-aircraft-eq-05-063). |
| Code | [Generator](../../src/world/scenario/generator.cpp), [member defaults](../../src/world/scenario/target_defaults.cpp), [target checks](../../src/world/scenario/s3_checks.cpp), [resolver](../../src/world/scenario/resolver.cpp) |
| Tests | [TV-SCN-009](#tv-scn-009), [TV-SCN-010](#tv-scn-010), [TV-SCN-015](#tv-scn-015), [TST-SCN-011](#tst-scn-011) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), sec. 4, pp. 4-1 and 7-1 |

### 10.4.6 Test vectors

[TV-SCN-009](#tv-scn-009) and [TV-SCN-015](#tv-scn-015) give the [test cases](#1091-test-vectors) for sampling and redraws.

### 10.4.7 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-scn-013"></a>REQ-SCN-013 | The generator shall draw each parameter from its own stream by [EQ-10-014](#eq-10-014) and advance only the streams specified for each redraw. | The first eight target tables match in canonical JSON at counts 8 and 20 without redraws. The six output values for each redrawn member in [TV-SCN-015](#tv-scn-015) match exactly. | [test_generator.cpp](../../tests/unit/scenario/test_generator.cpp) `[scenario][tv][TST-SCN-011]` |
| <a id="req-scn-014"></a>REQ-SCN-014 | The generator shall require a valid spawn in all modes, require separation in `REDRAW` and reject the run on [attempt exhaustion](#1042-acceptance-checks-and-redraws-eq-10-015). | All spawns covered at elevation ≥ 0.5° in `SCN-LOAD-BASE` runs 0–4. Both the out-of-coverage case and the conflicting pair in `REDRAW` give `E-CFG SCN_REDRAW_LIMIT` after 100 attempts. The conflicting pair passes in `WARN` and `OFF`. | [test_generator.cpp](../../tests/unit/scenario/test_generator.cpp) and [test_minsep.cpp](../../tests/unit/scenario/test_minsep.cpp) `[scenario]` |
| <a id="req-scn-015"></a>REQ-SCN-015 | Resolving the [FULL output](#1044-resolved-scenario-output) of the listed scenarios with the same build and no overrides shall reproduce its bytes and $`H_{scn}`$. | Exact byte and hash equality for the six Blair cases, `SCN-ARC-SINGLE`, `SCN-LOAD-BASE`, `SCN-LOAD-W2-BASE` and `SCN-OVERLOAD-DEMO`, plus the two group cases using `SINGER-LAT` and `WEAVE`. | [test_resolver.cpp](../../tests/unit/scenario/test_resolver.cpp) and [test_rules.cpp](../../tests/unit/scenario/test_rules.cpp) `[scenario]` |

## 10.5 Validation rules and minimum separation (MDL-SCN-MINSEP-v1)

<a id="mdl-scn-minsep-v1"></a>
### MDL-SCN-MINSEP-v1 Pairwise minimum-separation test

Two targets that the [sensor](06_radar_sensor_model.md#mdl-rad-multitgt-v1) cannot resolve can give a single detection. Before a run, PHAROS checks how close the targets come in **range and direction**. For a generated group, a conflict can cause PHAROS to redraw a member's initial position and course.

[Blair and Watson (1996)](C_references.md#blair1996tr), p. 7-1, describe interference at unresolved ranges and angular separations below a beamwidth [P].

The test uses the targets' true positions, independently of the jobs the policy requests. It compares the explicit targets in pairs, then each candidate group member with all targets already accepted.

For targets $`i,j`$, take the common times $`\mathcal G_{ij}=\mathcal G_i\cap\mathcal G_j`$ on the [scenario grid](#1023-run-and-scenario). These are multiples of $`\Delta_g=50{,}000`$ µs from time zero, at or after both spawns and strictly before either [lifetime](05_target_models.md#eq-05-059) ends. Retain only times when **both** targets are [covered](04_coordinates_earth.md#eq-04-038) with the longest dwell, the run's waveform and zero margin. A violation confined to the interval between two samples goes undetected.

<a id="eq-10-017"></a>
**EQ-10-017 Minimum separation** [A] to test range, bearing and elevation separately (ADR-1002)

```math
\begin{aligned}
\theta_b &= \max\{\theta(B_i),\theta(B_j)\},\\
\theta_e &= \max\{\theta(E_i-e_b),\theta(E_j-e_b)\},\\
\mathrm{violation}(i,j,t) \iff {}&
\lvert R_i-R_j\rvert \lt n_r\Delta r\\
&{}\land \lvert\mathrm{wrap}(B_i-B_j)\rvert \lt \theta_b\\
&{}\land \lvert E_i-E_j\rvert \lt \theta_e .
\end{aligned}
```

At a retained time $`t`$, $`R_i,B_i,E_i`$ are the [slant range, bearing and elevation](04_coordinates_earth.md#eq-04-009) of target $`i`$, and likewise for $`j`$. The range threshold is $`n_r`$ [bin widths](06_radar_sensor_model.md#mdl-rad-waveform-v1) $`\Delta r`$. $`\mathrm{wrap}`$ denotes [azimuth wrapping](04_coordinates_earth.md#eq-04-011). **Equality at any threshold suffices for separation.** The pair passes, written $`\mathrm{MS}(i,j)`$, if no retained time satisfies all three inequalities.

The function $`\theta`$ gives the [3 dB beamwidth](06_radar_sensor_model.md#eq-06-027) in radians at the indicated angle from the face normal. The model uses either the one-way or the two-way pattern for both axes. For elevation the angle is relative to the face tilt $`e_b`$. Taking the larger width on each axis covers pointing at either target [A].

**Example.** The range test can separate targets even in the same direction. At one covered grid time let both bearings be zero and both elevations equal the 15° face tilt. With the default one-way width, waveform 8 and $`n_r=2`$, the threshold is $`2\times90=180`$ m. At 50,000 and 50,181 m the targets pass at this time. Moving the second to 50,179 m gives 179 m and both angle differences are zero, so all three tests indicate a violation [D].

**Grid spacing.** With the default threshold, a complete crossing from a range difference of −180 m to +180 m takes more than 50 ms at a constant relative range rate below 7,200 m/s [D]. The angular and coverage conditions can hold for a shorter time.

The [scenario settings](#1023-run-and-scenario) `scenario.minsep.range_bins` and `scenario.minsep.mode` specify $`n_r`$ and the action on a violation. The mode applies independently of the beamwidth variant.

| Mode | Two explicit targets | Candidate group member |
|---|---|---|
| `REDRAW` (default) | Warn for each violating pair. | Reject this placement and [redraw](#1042-acceptance-checks-and-redraws-eq-10-015). The discarded placement produces no separation warning. |
| `WARN` | Warn for each violating pair. | Keep the placement and warn once for this member. |
| `OFF` (experimental) | Skip the test. | Skip the test. |

For explicit pairs the warning names the larger ID as its source and the smaller ID in its text. PHAROS visits pairs in increasing order of the larger ID, then of the smaller ID. This fixes the order of warnings that tie on all [sort fields](#1051-validation-stages-and-ordering).

For a member in `WARN` mode, choose the **smallest ID** among all conflicting earlier targets, then the first violation time for that pair. For example, if target 5 conflicts at 50,000 µs and target 2 first conflicts at 150,000 µs, with no other conflicts, the member's warning identifies 2 at 150,000 µs [D].

**Record of MDL-SCN-MINSEP-v1** ([registry](../../registry/scn.toml))

| Field | Specification |
|---|---|
| Variants | `ONE-WAY` (default) uses the one-way width to screen a wider region [A]. `TWO-WAY` (experimental) uses the two-way width to test the narrower combined transmit and receive response [A]. |
| Domain and errors | `W-MINSEP SCN_MINSEP` reports the first violating sample of the selected pair. Exhausting the [attempt limit](#1042-acceptance-checks-and-redraws-eq-10-015) gives `E-CFG SCN_REDRAW_LIMIT`. |
| Numerical method | Linear interpolation in the selected width table at 0.1° spacing. |
| Deviations | PRM-101 fixes the beamwidth convention and range margin for the pair test. |
| Code | [Separation test](../../src/world/scenario/minsep.cpp) |
| Tests | [TV-SCN-010](#tv-scn-010), [TST-SCN-016](#tst-scn-016) |

### 10.5.1 Validation stages and ordering

A validation error (`E-CFG`) blocks the run, while warnings allow it to proceed. Within a stage, PHAROS continues where it can, so one pass can report several faults. For example, an [EDF table](09_scheduling_algorithms.md#923-parameters) can have both unequal array lengths and decreasing band edges. [Algorithm 10.1](#alg-10-1) gives the checks and stopping points.

For a run that starts, each validation warning produces a `CFG_WARNING` event at time zero if PHAROS records `events.csv`. The [validation output](#reading-validate) shows the findings without starting a run.

**Order within a list.** PHAROS sorts each list by the following fields in increasing order, comparing text by bytes. A complete tie preserves generation order [A] so plug-in messages keep their return order.

1. Stage, S0 through S3 followed by campaign-wide comparisons. Although run assembly comes last, its findings sort as S2 for a setting and S3 for a target.
2. Source kind in the order below, then source number, line and column.
3. Rule token, target ID, time in µs and configuration path. Missing line, column, target ID and time each compare as −1. Neither severity nor message text breaks a tie.

| Source kind, first to last | Source number |
|---|---|
| Preset | Zero-based position in `meta.presets` |
| Scenario, campaign file | 0 for each, scenario first |
| Campaign cell | Zero-based cell number |
| `--set` | Occurrence, starting at 1 |
| Registry, target | 0 for each, registry first |

### 10.5.2 Rule list

The first two fields of a [message](#1053-message-format) give its class and rule token. The tables list them by stage, with the condition and the text or a representative detail. Angle brackets mark substitutions. The `E-CFG CFG_COMBINATION` rows of S2 carry check numbers. The [arc scenario](../../scenarios/scn_arc_single.toml) cites check 11 and the [registry](../../registry/alg.toml) cites check 19.

**S0 · Reading TOML**

| Class and rule | Condition | Message text |
|---|---|---|
| `E-CFG CFG_TOML_SYNTAX` | Cannot read the scenario or campaign file | `the file cannot be read` |
| `E-CFG CFG_TOML_SYNTAX` | Parse failure, including integer overflow or real underflow rejected by the parser | Parser explanation |
| `E-CFG CFG_BOM` | UTF-8 byte order mark at the start | `file starts with a UTF-8 byte order mark` |
| `E-CFG CFG_FORBIDDEN_TYPE` | Nonfinite real, real overflow or date/time literal, respectively | `inf and nan are not allowed`, `real value is outside the binary64 range` or `date and time values are not allowed` |

**S1 · File and value checks**

| Class and rule | Condition | Message text |
|---|---|---|
| `E-CFG CFG_FILE_KIND` | Missing `[meta]`, missing kind or wrong kind | `the file has no [meta] table`, `meta.kind is not declared` or `the file is read as a <kind> file` |
| `E-CFG CFG_FORMAT_VERSION` | Missing or malformed [version](#10110-schema-version-metaformat_version) | `meta.format_version is not declared` or `format version is not MAJOR.MINOR` |
| `E-CFG CFG_FORMAT_VERSION` | Wrong major or higher minor | `MAJOR differs from the program format 1.0` or `the file is newer than the program format 1.0`. For campaigns, `the file format differs from the program format 1.0`. |
| `E-CFG CFG_SECTION_NOT_ALLOWED` | A known key or section is forbidden in this [file or layer](#1021-section-table). | `this file kind or layer cannot hold the key (CH10 10.2.1)` or the specific section restriction |
| `E-CFG CFG_PRESET_NOT_FOUND` | Neither [preset location](#1012-metadata-table-meta-and-file-locations) supplies the named file. | `no presets/<name>.toml next to the scenario or in the deploy root` |
| `E-CFG CFG_PRESET_AMBIGUOUS` | The two copies differ in bytes. | `presets/<name>.toml differs between the scenario folder and the deploy root` |
| `E-CFG CFG_UNKNOWN_KEY` or `W-CFGUNKNOWN CFG_UNKNOWN_KEY` | Unknown key. `--allow-unknown-keys` drops eligible keys with a warning. | `key is not in the schema` |
| `E-CFG CFG_UNKNOWN_KEY` | Unknown campaign structure key or unknown field within a macro, turn or campaign set entry, even with that option | `key is not in the schema`, `element <i> has the unknown field <field>` or `a set-list element has only key and value` |
| `E-CFG CFG_TYPE` | Wrong type or shape, including an array in place of a table or an integer beyond the [exact input limit](00_document_guide.md#07-parameter-tables) for a real | `<type> key holds a <kind> value` (use `an` before `integer` or `array`), `<path> is a table ([<path>]), not an array`, `float64 key holds an integer beyond 2^53` or the required structure |
| `E-CFG CFG_ENUM` | String outside the declared enumeration. Model choices get a string type check here and a variant check in S2. | `value is not in the enumeration` |
| `E-CFG CFG_RANGE` | Numeric bounds, except the short EDF period below | `value outside <range>`, prefixed by `element <i> ` for arrays |
| `E-CFG CFG_RANGE` | Array length or string length in Unicode scalar values for an ordinary schema key | `array length <n> outside <lo>-<hi>` or `string length <n> outside <lo>-<hi> characters` |
| `E-CFG CFG_RANGE` | Pattern mismatch, including a malformed target name, or a nonprintable or non-ASCII character in a hashed string | `value does not match <pattern>`, `class name does not match ^[a-z][a-z0-9_]{0,31}$` or `a hashed string holds characters outside U+0020 - U+007E (CH10 10.1.9)` |
| `E-CFG CFG_RANGE` | Missing, empty or nonstring generator in a resolved scenario | `a resolved file needs a non-empty meta.generator (CH10 10.1.8)` |
| `E-CFG CFG_RANGE` | Repeated preset or permission | `preset <name> is named twice (CH10 10.2.2)` or `<permission> is listed twice (CH08 8.6.3)` |
| `E-CFG CFG_REVISIT_MIN` | An EDF band period falls below the [minimum](#1017-schema-definition-and-file). | `band period <i> below the table minimum of 100000 us` |
| `E-CFG CFG_REQUIRED` | Required [campaign field](#1081-schema) missing | `key must be declared` |
| `E-CFG CFG_RANGE` | Duplicate arm name or repeated entry in `pair.arms` or `pair.metrics` | `arm name <name> is used twice`, `arm <name> is listed twice in pair.arms` or `metric <number> is listed twice in pair.metrics` |
| `E-CFG CFG_CAMPAIGN` | `campaign.base` does not resolve to a regular file. | `the base scenario file does not exist` |
| `E-CFG CFG_CAMPAIGN` | Malformed axis, variation of a campaign-wide key by axis or arm, invalid exclusion or [pair](#1081-schema) | Identifies the offending field, value or reference |
| `E-CFG CFG_CAMPAIGN_CONFLICT` | Two [assignments](#1081-schema) in one cell's campaign layer use the same path or set the same key. | `the path is set by <first> and by <later> of one cell` |
| `E-CFG CFG_CAMPAIGN_CONFLICT` | One [assignment](#1081-schema) in a cell's campaign layer renames a target or target group, and another sets a key of the same element by its old or new name. | `<place> renames <element>, and <other place> sets <path> of the same element in one cell. Remove <path of the name> from the campaign and name the element in the base scenario.` |
| `E-CFG CFG_CAMPAIGN_CONFLICT` | A `--set` changes a key of an axis or an [arm](#1081-schema), or the name of an element in such a key. | `the path is set by <axis or arm> of this campaign. --set would give every cell the same value. Change the campaign file instead.` For a name it begins with `the element is named by <axis or arm>`. The text gives the name, for example `axis Load` or `arm EDF`. |
| `E-CFG CFG_CAMPAIGN` | [Cell count](#eq-10-020) exceeds 1,000,000. | `the campaign has more than 1000000 cells` |

**S2 · Resolved settings**

| Class and rule | Condition | Message text |
|---|---|---|
| `E-CFG CFG_PATH` | Missing `=`, invalid [path or selector](#1013-configuration-paths-and-selectors), traversal through a value or a plug-in class name that collides with a plug-in key | `--set needs <path>=<value>` or the path failure, including the number of matches for an ambiguous selector |
| `E-CFG CFG_MODEL_ID` | Unknown or inactive item selected in `[models]`, unknown variant or unavailable implementation | Identifies the item or variant and the failed [selection condition](#1016-variant-selection-exploratory-flags-and-purpose) |
| `E-CFG CFG_REQUIRED` | Active key lacks a required value | `key must be declared`. For `run.master_seed` append ` (or the seed given by --seed or the campaign)`. For a plug-in class key, a class referenced by a target or group gives `class <class> can create tracks; <id> needs this class key`. A class retained only by its declaration gives `the resolved file declares class <class>; <id> needs this class key`. |
| `W-CFGINACTIVE CFG_INACTIVE_KEY` | A declared setting is omitted under the [activation rules](#1016a-used-items-and-active-keys). | Names the unused variant, condition, item, class or plug-in |
| `E-CFG CFG_RANGE` | Self-inheritance, unknown parent, a parent that inherits or an override outside the [parent's range](#1025-track_classclass) | Identifies the inheritance error or `value outside <range> of the parent class <class>` |
| `E-CFG CFG_RANGE` | Lifetime exceeds the chosen [benchmark trajectory](#1032-blair-preset). | `life of preset <preset> is at most <limit> us (CH10 10.3.2)` |
| `E-CFG CFG_RANGE` | First differing element of each fixed [waveform array](06_radar_sensor_model.md#mdl-rad-waveform-v1) | `element <i> differs from the fixed value <default> (CH06 6.3)` |
| `E-CFG SCN_TARGET_ID` | Failure of an [ID check](#1036-assigning-targetids-eq-10-006), listed here in check order | `more than 65534 target groups: member TargetIds would leave uint32 (CH10 10.3.6, EQ-10-006)`, `more than 65536 explicit targets in a file with groups`, `explicit targets declare id all or none`, `id is declared twice` or `id must be below 65536 when the file has groups`. The last four end with ` (CH10 10.3.6)`. |
| `E-CFG SCN_SPAWN_TIME` | Explicit spawn or upper endpoint of a two-element group interval at or after $`T_{end}`$ | `spawn time at or after run.end_us = <end>` or `spawn interval ends at or after run.end_us = <end>` |
| `E-CFG CFG_COMBINATION` | **2** · `OU-GRID` with `SW2` or `SW4` [fluctuation](05_target_models.md#mdl-tgt-rcscorr-v1) | `OU-GRID cannot be combined with pulse-to-pulse fluctuation` |
| `E-CFG CFG_COMBINATION` | **4** · `FLAT` with blockage or `CURVED-SPHERE` with `NONE` | `<earth> cannot be combined with MDL-GEO-LOS-v1:<los>` |
| `E-CFG CFG_COMBINATION` | **25** · A `BLAIR-PRESET` target and nonzero [face azimuth](04_coordinates_earth.md#eq-04-020), once per configuration | `BLAIR-PRESET targets need site.face_azimuth_deg = 0 (CH04 EQ-04-020)` |
| `E-CFG CFG_COMBINATION` | **5, 17, 24** · Independent checks on `IPDA-PDA` with opportunistic updates, `BLAIR-OR` when the [maximum dwell count for this check](06_radar_sensor_model.md#mdl-rad-fa-v1) is at least two, or false alarms off, respectively | `IPDA-PDA cannot be combined with ` followed by `tracker.assoc.opportunistic = ON`, `BLAIR-OR when the maximum dwell count for this check is at least two (here <count>). Set radar.max_dwells_per_look = 1, or omit K from radar_control.policy_may_change and keep all dwell counts at one.` or `MDL-RAD-FA-v1:OFF` |
| `E-CFG CFG_COMBINATION` | **6** · `GAUSS` with `BLAIR-SIGNAL` or a pattern other than `BLAIR-PI` with `BLAIR-CAL` | `GAUSS has no difference channel.` or `<pattern> has no calibrated difference channel.` followed by `Select models.MDL-RAD-MONOPULSE-v1 = "GAUSS-249".` |
| `E-CFG CFG_COMBINATION` | **6** · `BLAIR-CAL` with `radar.n_elem` or `radar.pattern.squint0_deg` different from the [reference value](06_radar_sensor_model.md#mdl-rad-monopulse-v1), once per key | `BLAIR-CAL needs <key> = <default>. With BLAIR-PI, select models.MDL-RAD-MONOPULSE-v1 = "BLAIR-SIGNAL" for a different array shape.` |
| `E-CFG CFG_COMBINATION` | **16** · `tracker.meas.range_per_look` is `ALL-DWELLS` without the [compatible range model](06_radar_sensor_model.md#mdl-rad-range-v1). | `ALL-DWELLS needs MDL-RAD-RANGE-v1:SNR-GAUSS` |
| `E-CFG CFG_COMBINATION` | **8** · `oracle.enabled` is true for a demonstration. | `oracle.enabled = true cannot be used with meta.purpose = DEMO` |
| `E-CFG CFG_COMBINATION` | **20** · Test settings outside purpose `TEST`, once per leaf or empty table | `test. keys need meta.purpose = TEST (CH11 11.3)` |
| `E-CFG CFG_COMBINATION` | **19** · The tracker lacks the mode needed by [MWMR](09_scheduling_algorithms.md#alg-mwmr-v1). | `maneuver_mode <choice> needs a <mode> mode in MDL-TRK-IMM-v1:<variant> (CH09 9.9)` |
| `E-CFG CFG_CROSS_KEY` | A [relation between settings](#1052a-cross-key-rules-cfg_cross_key-s2) fails. | `X<n>: <relation>` |
| `E-CFG CFG_SEARCH_GRID` | Invalid scheduled spacing (`t_d` is the shortest dwell) under the [search checks](08_resource_management.md#8163-e-cfg-combinations) | `T_f / n_s is not an integer (n_s = <count>, CH08 8.8.1)` or `T_s = T_f / n_s = <spacing> us is not longer than C_s = t_d + t_sw = <cost> us (CH08 8.8.1)` |
| `E-CFG CFG_SEARCH_GRID` | Invalid [reserved block](08_resource_management.md#8163-e-cfg-combinations) (`t_d` is the shortest dwell) | `RESERVED: <B_s or P_s> is not a multiple of t_d = <duration> us (CH08 8.3.2)` or `RESERVED: B_s is not shorter than P_s (CH08 8.3.2)` |
| `E-CFG CFG_BIN_COUNT` | [Track gate](06_radar_sensor_model.md#662-parameters-variants-and-evidence) can span at least 65,536 bins for the selected waveform. | `a track dwell gate has <count> range bins with dr = <spacing> m of waveform <id>; a dwell holds fewer than 65536 (CH03 3.6.1)`. For a count beyond the calculation limit, `<count>` is `too many`. |
| `W-LAMBDA CFG_LAMBDA` | With `track_mgmt.exist.lambda_per_s` and `track_mgmt.exist.tau_del` present, $`\lvert T_{end}/180{,}000{,}000-1\rvert>0.2`$ in binary64. | `run.end_us = <end> us is not within 20 % of 180 s; the false-deletion bound lambda (T_end / 1e6) tau_del / (1 - tau_del) of this length is <bound> (CH07 EQ-07-046)`. See the [bound](07_tracker_track_management.md#eq-07-046). |
| `E-CFG CFG_PLUGIN` | Plug-in selection, `policy.order` or static call fails a [host check](08_resource_management.md#865-determinism-registration-and-versions). | [Plug-in messages](#plugin-messages) |
| `E-CFG CFG_COMBINATION` | **11** · The scenario withholds a [permission](08_resource_management.md#863-prohibited-actions-and-policy_may_change) the plug-in declares as required. | [Missing permissions](#plugin-messages) |
| `E-CFG CFG_PLUGIN_RULE` or `W-PLGRULE CFG_PLUGIN_RULE` | A plug-in returns an error or warning in a valid result. | [Returned messages](#plugin-messages) |
| `E-CFG CFG_CAMPAIGN` | Last [run index](#eq-10-021) $`r_0+R_2-1`$ exceeds 4,294,967,295. | `the last run number r0 + N2 - 1 = <last> exceeds 4294967295` |
| `E-CFG CFG_CAMPAIGN` | `evaluation.cap.axis` names no axis key or the selected key takes a value other than an integer or an integral real of magnitude below $`9\times10^{15}`$. | `evaluation.cap.axis is not an axis key of this campaign` or `the capacity axis needs integers, or reals without a fraction and of magnitude below 9e15` |

`W-QRAMK CFG_QRAMK` belongs to `ALG-QRAM-v1`, registered as `DEFERRED` and unimplemented.

**S3 · Scenario and target checks**

| Class and rule | Condition | Message text |
|---|---|---|
| `E-CFG CFG_COMBINATION` | A [beamwidth table](06_radar_sensor_model.md#mdl-rad-pattern-v1) has a node with no bracketed half-power point. | `no beamwidth can be computed from radar.n_elem = <n>, radar.pattern.squint0_deg = <angle> and radar.pattern.norm_const_lin = <scale>` |
| `E-CFG SCN_NO_TARGET` | Both input lists empty, except in [resolved inputs after target expansion](#1018-writing-resolved-files-in-canonical-form) | `the scenario declares no target and no target group (CH10 10.2.1)` |
| `E-CFG SCN_TARGET_NAME` | Duplicate target or group name, including a generated name already used by a target | For explicit targets, `target name <name> is used by more than one target (CH10 10.3.1)`. For groups, `group name <name> is used by more than one target group (CH10 10.3.7)`. For members, `the member name is also the name of another target (CH10 10.3.7)`. |
| `E-CFG SCN_TARGET_FIELD` | [Target field](#1031-common-fields-and-time-origin) incompatible with kind or cue rule | `field <field> is not allowed for kind <kind> (CH10 10.3.1)` or `cue_range_m cannot be declared with cue_range_rule = PD-LEVEL (CH10 10.3.1)` |
| `E-CFG SCN_TRACK_CLASS` | Target or group uses an undeclared class. | `track class <class> is not declared (CH10 10.2.5)` |
| `E-CFG SCN_MACRO` | Invalid [breakpoint times or macro](#1033-aircraft-segments-and-macros) | Identifies the offending control or timing condition |
| `E-CFG SCN_TEMPLATE` | Invalid [arc](#mdl-scn-arc-v1) or first grid sample above the receive window in each `AWAY` turn | Arc or turn failure, or `the AWAY turn takes the slant range to <range> m, beyond the receive window upper limit <limit> m (CH10 10.3.4)` |
| `E-CFG SCN_GEN_PARAM` | Invalid [group](#1037-target-group-schema), placement geometry or [random maneuver](05_target_models.md#510-domain-and-error-rules) | Identifies the field, interval, type, cue or maneuver condition |
| `E-CFG SCN_ALT_NEG` | [Altitude](05_target_models.md#51a4-altitude-check) more than $`10^{-6}`$ m below zero | `aircraft altitude below 0 m (minimum <altitude> m), first found at <time> us (CH05 5.10)` |
| `E-CFG SCN_AIRCRAFT_DOMAIN` | Speed below the [minimum of 50 m/s](05_target_models.md#523-motion-law-eq-05-009-eq-05-015), absolute path angle above 80° or a nonfinite motion state | `aircraft speed below v_min = 50 m/s or \|path angle\| above 80 deg (minimum speed <v> m/s, maximum \|gamma\| <angle> rad), first at <time> us (CH05 5.2.3)` or `the position, velocity or acceleration of the aircraft is not finite from <time> us on (CH05 5.2.3)`. If both apply, a semicolon joins them. |
| `W-AIRLIM SCN_AIRLIM` | A [class acceleration limit](05_target_models.md#eq-05-021) is exceeded. | `class limit exceeded first at <time> us; maximum a_n <normal> m/s^2, maximum \|a_t\| <tangential> m/s^2 (CH05 EQ-05-021)` |
| `E-CFG SCN_SPAWN_COVERAGE` or `W-SPAWNOUT SCN_SPAWN_COVERAGE` | An explicit target starts outside [coverage](05_target_models.md#510-domain-and-error-rules). `spawn_outside_ok = true` makes this a warning. | `the target is outside the coverage at spawn (<reason>)` with a [coverage reason](04_coordinates_earth.md#453-coverage-test-and-callers) |
| `E-CFG SCN_NEVER_COVERED` | No covered grid sample for an explicit target without `GROUP` origin, even if allowed to spawn outside | `the target is never inside the coverage on its check grid (CH10 10.2.3)` |
| `W-NOCUE SCN_NOCUE` | Positive cue range but no [covered sample within cue range](05_target_models.md#eq-05-060) | `the target is never inside the coverage within cue_range_m = <range> m; it gets no cue (CH05 EQ-05-060)` |
| `W-CUECLAMP SCN_CUECLAMP` | The [computed cue range](#eq-10-013) is clamped. | `PD-LEVEL cue range <raw> m clamped to <used> m` |
| `W-BLAIRGEO SCN_BLAIRGEO` | A benchmark target, including an expanded segment target of `BLAIR-PRESET` origin, uses curved Earth. | `BLAIR-PRESET on an earth other than FLAT (CH10 10.3.2)` |
| `E-CFG SCN_REDRAW_LIMIT` | All 100 [placement attempts](#1042-acceptance-checks-and-redraws-eq-10-015) for one member fail. | `member <m> of group <name> was not accepted in 100 attempts (CH10 10.4.2)` |
| `W-MINSEP SCN_MINSEP` | A [pair or accepted member](#mdl-scn-minsep-v1) warrants a warning. | `minimum separation (<variant>) violated with target id <id>` |
| `W-HIGHLOAD SCN_HIGHLOAD` | Peak [estimated load](#eq-10-019) reaches or exceeds 1. | `the nominal utilization estimate reaches <max> at <time> us (CH10 EQ-10-019)` |
| `E-CFG CFG_REQUIRED` | Run assembly lacks the per-target [correlation time](05_target_models.md#mdl-tgt-rcscorr-v1) for `OU-GRID`. | `run assembly: MDL-TGT-RCSCORR-v1:OU-GRID needs this key for every target (CH05 5.8.3)` |

**Campaign-wide comparisons**

| Class and rule | Condition | Message text |
|---|---|---|
| `W-CAMPDUP CFG_CAMPDUP` | [Duplicate cell](#1086-execution-and-resumption) | `cell <later> has the same configuration hash <first 16 digits>` |
| `E-CFG CFG_FAIRNESS` | [Fairness comparison](#1086-execution-and-resumption) fails for two policy arms. | `differs from cell <later> (<other value>) outside the policy keys` |

**Output locks.** These messages appear when starting a [single run](12_logs_manifest.md#1211-paths) or [campaign](#1086-execution-and-resumption). Adding a [model card](12_logs_manifest.md#1291-generation-rules) to a finished run gives the first message if another writer holds the lock. The command line prints the run path or campaign ID before the reason. `--validate` takes no lock.

| Class and rule | Condition | Message text |
|---|---|---|
| `E-IO OUTPUT_CREATE` | Another writer holds the lock. | `Another PHAROS program is writing this <run or campaign>. Wait for it to finish or choose another output folder.` |
| `E-IO OUTPUT_CREATE` | PHAROS cannot create or use the lock file, for example because it contains data. | `PHAROS could not lock this <run or campaign>. Check the output folder permissions and the .lock file.` |

### 10.5.2a Cross-key rules (`CFG_CROSS_KEY`, S2)

An `E-CFG CFG_CROSS_KEY` message identifies a relation that fails after defaults and overrides. Its text begins with the label in the first column followed by `:`. The last column gives the key reported within the indicated scope.

| Rule | Scope | Required relation | Key reported within the scope |
|---|---|---|---|
| `X1` | Each used `track_class.<class>` | `dwells` ≤ `radar.max_dwells_per_look` | `dwells` |
| `X4` | Same class | `v_min_mps` ≤ `v_max_mps` | `v_min_mps` |
| `X2` | Each active `alg.edf.<class>` | Every element of `k` ≤ `radar.max_dwells_per_look` | `k`, once per class |
| `X3` | Same table | `band_edges_m`, `period_us` and `k` have equal lengths. | `band_edges_m` |
| `X25` | Same table | A nonempty `band_edges_m` starts at zero and strictly increases. | `band_edges_m` |
| `X28` | Same table | Every element of `period_us` ≥ `radar.min_set_interval_us` | `period_us`, once per class |
| `X27` | `track_mgmt` | `init_dwells` ≤ `radar.max_dwells_per_look` for every confirmation variant | `init_dwells` |
| `X29` | `radar` | `dwell_time_us` ≥ 188 µs to receive a whole echo of the 93.6 µs pulse of waveform 8 | `dwell_time_us` |
| `X30` | `radar` under [`BY-RANGE`](06_radar_sensor_model.md#mdl-rad-dwell-v1) | `dwell_time_us` ≤ `dwell_max_us` | `dwell_time_us` |
| `X7` | `alg.vkb` and `alg.wb` | `t_min_us` ≤ `t_max_us` | `t_min_us` |
| `X9` | `track_mgmt` | `exist.tau_del` < `confirm.p_init` < `confirm.p_confirm` when all three are present | `confirm.p_init` |
| `X6` | Target or group `aircraft.markov` | `turn_min_s` ≤ `turn_max_s` and `accel_min_mps2` ≤ `accel_max_mps2` | Respective minimum |
| `X13` | Same settings | `accel_max_mps2` ≤ `target_model.aircraft.lat_limit_mps2` | `accel_max_mps2` |
| `X13` | Target or group `aircraft.singer` | `sigma_mps2` ≤ `target_model.aircraft.lat_limit_mps2` | `sigma_mps2` |
| `X14` | Target or group `aircraft.markov` | `turn_min_s` ≥ `target_model.aircraft.rise_us` [converted to seconds](03_execution_semantics.md#eq-03-003) | `turn_min_s` |
| `X15` | Target or group `aircraft.weave` | `end_us` > `start_us` and `amp_radps` < `freq_radps` × $`(\pi/2)`$ | `end_us` and `amp_radps` respectively |
| `X10` | Explicit [motion input](05_target_models.md#510-domain-and-error-rules) | `segments.speed_mps` or `arc.speed_mps` ≥ 50 m/s | Corresponding speed |
| `X11` | Explicit `segments` | For `x0_m` and `y0_m`, $`\sqrt{x_0^2+y_0^2}\le 500{,}000`$ m | `x0_m` |
| `X12` | Explicit `arc` | `slant_range_m` strictly exceeds the absolute difference between `alt_m` and `site.height_m`. | `slant_range_m` |
| `X18` | `track_mgmt` | `init_max_looks` ≥ `n_init` | `init_max_looks` |
| `X19` | `track_mgmt.confirm` | `m` ≤ `n` | `m` |
| `X20` | `track_mgmt` | Under the [probability clamp](07_tracker_track_management.md#eq-07-045), `p0` and `confirm.p_confirm` must each be ≤ $`1-10^{-12}`$, and `exist.tau_del` must be > $`10^{-12}`$. | Each failing key |
| `X22` | `evaluation.assign` | `diverge_thr` ≥ `assign_thr` | `diverge_thr` |
| `X23` | `evaluation.stat` with `two_stage = "ON"` | `runs_total_stage2` > `runs_stage1` | `runs_total_stage2` |
| `X25` | `evaluation.survival.report_times_s` and `evaluation.rt.quantiles` | Nondecreasing within each array. Ties are allowed. | Once per decreasing array |
| `X26` | Each used `alg.<s>` | Each nonempty `wcet_basis` entry must match the [full text pattern](08_resource_management.md#8132-wcet-provenance-keys) of the source at the same position. A missing or empty `wcet_source` entry counts as `DESIGN`. | `wcet_basis`, once per failing entry |

**Dwell limits.** To resolve an X30 error, raise `radar.dwell_max_us` or select `MDL-RAD-DWELL-v1 = "BLAIR"` for one length. With `BLAIR`, X29 still applies and the single duration can exceed 2,000 µs.

The class, band and initialization dwell counts must each meet the limit, even if no look uses that count. If the scenario withholds [`K`](09_scheduling_algorithms.md#alg-edf-v1), every band must also match the class count. For a `MARKOV-CT` group with a partial `aircraft.markov` table, use the corresponding member defaults for missing operands. [Group interval endpoints](#1037-target-group-schema) are checked in S3.

### 10.5.3 Message format

Each validation finding has the following UTF-8 line form. The [run manifest](12_logs_manifest.md#1271-fields) keeps the line in `validation[].message`.

```text
<class> <rule> <source> <path> = <value>: <text>
```

For example, validating [the arc scenario](../../scenarios/scn_arc_single.toml) with `--set "policy.plugins=['ALG-EDF-v1','ALG-WB-v1']"` reports two owners of L1. Validating [the base load scenario](../../scenarios/scn_load_base.toml) without overrides gives a warning for member `ac-7` at 145.55 s. These are the respective lines.

```text
E-CFG CFG_PLUGIN --set#1 policy.plugins = ["ALG-EDF-v1", "ALG-WB-v1"]: layer L1 is taken by ALG-EDF-v1 and ALG-WB-v1. Keep one of these two IDs in policy.plugins.
W-MINSEP SCN_MINSEP target[ac-7]#65543@145550000 target[ac-7] = -: minimum separation (ONE-WAY) violated with target id 65536
```

The [rule list](#1052-rule-list) gives the possible classes and texts for each rule. The `<path>` field gives the [configuration path](#1013-configuration-paths-and-selectors). In target and group paths, a name that cannot form a selector falls back to the zero-based file index. The `<value>` uses [canonical TOML](#1018-writing-resolved-files-in-canonical-form), except for the [fairness comparison](#1086-execution-and-resumption) in JSON. A missing path or value is `-`. Within a scenario message, numbers in `<text>` use decimal integers and the shortest round-trip representation for reals.

**Where the value came from.** For a merged key, `<source>` identifies the last assignment to that key. For example, an inherited value copied from a declared parent key keeps the parent's source. A default without an assignment and an S2 finding from run assembly use `registry`.

| Source | Spelling and location |
|---|---|
| File | `<path>:<line>:<column>` where a position is available. Use forward slashes and a path relative to the package folder if inside it, otherwise relative to the scenario folder if inside that folder, otherwise the file name. A campaign file uses its own folder as the second base. An unsaved scenario uses `<unsaved>`. |
| File position | Line and UTF-8 byte column both start at 1. A key uses the first byte of its last component, including inside an inline table. Array items with their own findings can instead use the item position. |
| S0 | Syntax errors use the parser position. Forbidden values use the key or array element with its indexed path when available. The value field is `-`. A malformed option value uses its option source and path, with `--set value: ` before the explanation. |
| Command argument | Command-line errors ([CH02 2.5.3](02_system_architecture.md#253-grammar-and-validation)) use `argv#<n>` for the argument position and `-` for path and value. |
| Assignment | `--set#<q>` for the option occurrence or `campaign:c<cell>` for a cell assignment, with no zero padding. |
| Missing field | For a target or group use its element. For a class or plug-in class use its table, otherwise `registry`. For a conditional metadata field use the metadata table. Missing campaign fields use the enclosing table, or the campaign file without a position if the table is absent. Other missing global keys use `registry`. |
| S3 scenario or group | The whole scenario uses the scenario file at `1:1` with path `-`. A group uses the position of its `[[target_group]]` header and path `target_group[<name>]`. Both use `-` as the value. |
| S3 target | `target[<name>]#<id>@<time>`, with time in µs and path `target[<name>]`. A timed macro error keeps its spawn-relative time. A finding with no specific time uses spawn. A target check during assembly appends the field to the path. |

**Array indices in messages** start at zero. For a type or enumeration failure in an array, the detail starts with `element <i>: `, for a macro or turn field with `field <field> of element <i>: ` and for a breakpoint component with `breakpoint <i>: `. The numeric range form in [S1](#1052-rule-list) keeps the whole array as its value.

<a id="plugin-messages"></a>
**Plug-in messages.** [CH08 8.6.5](08_resource_management.md#865-determinism-registration-and-versions) gives the checks in order. In the table, `<id>` is the full algorithm ID, `<s>` its [plug-in prefix](00_document_guide.md#07-parameter-tables) and `<call>` either `requires_may_change_of` or `validate_of`. `<text>` is the text of the exception. `<key>` is the first key that the call could not read, relative to `alg.<s>` for a parameter and the full path otherwise. Both are cut to 120 characters, with `?` in place of each byte outside printable ASCII. A `<text>` or `<key>` that was cut ends with `...`, which counts toward the 120 characters. For an exception without a text the message ends at `threw`.

| Finding | Message text |
|---|---|
| Unknown registration | `<id>: not registered. Check --list plugins. If this is a local policy, register it and rebuild.` |
| Required API minor too high | `<id>: requires plugin API <major>.<minor>, host is 1.1` |
| Additional layer owner | `layer <layer> is taken by <first> and <other>. Keep one of these two IDs in policy.plugins.` |
| No L1 owner | `no plugin takes layer L1. Add one L1 owner, for example ALG-EDF-v1.` |
| Invalid delivery order | `policy.order must name every ALG ID of policy.plugins exactly once` |
| Static call failure | `<id>: <call> threw: <text>`, `<id>: <call> changed MXCSR` or `<id>: <call> access: <key> is absent, not readable or has another type` |
| Invalid returned text | `<id>: validate_of message is longer than 200 bytes` or `<id>: validate_of message has a character outside printable ASCII` |
| Missing permissions | `<id> requires <list>, which radar_control.policy_may_change does not allow` |
| Valid returned warning or error | `<id>: <message>` |

The first four findings use the source, path and entire value of `policy.plugins`. The finding for a missing L1 owner appears only if every listed ID is registered, because an unregistered plug-in may own L1. An order error uses `policy.order` and its supplied array. A permission error uses `radar_control.policy_may_change` and the resolved list. The message names only the required permissions missing from that list, in [host order](08_resource_management.md#865-determinism-registration-and-versions) separated by a comma and a space. The other findings use the source of `policy.plugins`, path `alg.<s>` and value `-`.

The [stable sort](#1051-validation-stages-and-ordering) preserves the [order of returned messages](08_resource_management.md#864-types-and-c-declarations) for equal keys.

### 10.5.4 Load estimate (EQ-10-018, EQ-10-019)

Before a run, PHAROS estimates the fraction of beam time that search and tracking would require under a common static tracking policy. The command `--validate` prints the peak as `load_max`. A peak of at least 1 gives `W-HIGHLOAD SCN_HIGHLOAD` without blocking the run. The estimate cannot establish schedulability. During a run, [live nominal utilization](08_resource_management.md#eq-08-039) follows the current requests and [beam occupancy](11_evaluation_metrics.md#eq-11-031) measures the time actually used.

**Which table applies.** To compare policies against the same baseline [A], S3 takes the static tracking tables from the base scenario, even when the selected policy does not use EDF. For a campaign this is the file at `campaign.base`. Campaign and `--set` overrides of the tables have no effect on the estimate. The targets, search settings and beam times still come from the particular run.

For each `alg.edf.<class>`, PHAROS reads the [presets](#1012-metadata-table-meta-and-file-locations) in declaration order, then the scenario. A later assignment replaces `band_edges_m`, `period_us` or `k` as a whole array, leaving the other arrays unchanged.

A table is usable when the three [arrays](09_scheduling_algorithms.md#923-parameters) meet their schema limits, have equal lengths and the edges increase strictly from zero. If any target's class lacks a usable table, `scenario.load` is `null` and there is no load warning. An unused class has no effect. The [active policy's requirements](#1024-models-policy-and-algs) apply independently.

A resolved file supplies only the tables it contains. For example, a run without `ALG-EDF-v1` omits `alg.edf.*` from `config.resolved.toml`. A run from that file has no estimate if it has any target.

<a id="eq-10-018"></a>
**EQ-10-018 Static period and dwell count** [D]

```math
T_i(t)=T^{(\kappa(i))}_{j(R_i(t))},\qquad
k_i(t)=k^{(\kappa(i))}_{j(R_i(t))}.
```

For target $`i`$ of class $`\kappa(i)`$, select the [band](09_scheduling_algorithms.md#eq-09-004) $`j`$ whose lower edge is the largest one at or below the **true** slant range $`R_i(t)`$ in meters. Read the period $`T^{(\kappa)}_j`$ in µs and dwell count $`k^{(\kappa)}_j`$ at that same index.

<a id="eq-10-019"></a>
**EQ-10-019 Estimated nominal utilization** [D]

```math
\hat U_{scn}(t)=\rho_s+\sum_{i\in\mathcal V(t)}
\frac{k_i(t)\,t_d(R_i(t))+t_{sw}}{T_i(t)},\qquad
t=\ell\Delta_g,\quad \ell=0,1,\ldots,\quad t\lt T_{end}.
```

At each grid time before the run ends, $`\ell`$ is the zero-based grid index and $`\mathcal V(t)`$ contains every live target covered with the longest dwell and the run's waveform, whether or not it has a cue. The [cost of one job](08_resource_management.md#eq-08-001) uses the [duration](06_radar_sensor_model.md#eq-06-092) $`t_d(R_i(t))`$ for the **true** slant range at this grid time and switching time $`t_{sw}`$ (`radar.beam_switch_us`). PHAROS assumes zero beam switching time by default.

Start each sum with the [nominal search occupancy](08_resource_management.md#eq-08-025) $`\rho_s`$ (shortest dwell for scheduled search, block length divided by period for reserved search) and add the tracking terms in increasing target ID order. Each division uses an integer numerator and denominator in µs, converted separately to binary64 before dividing once.

**Summary.** For an accepted run the [manifest](../../schemas/manifest.schema.json) stores the following values under `scenario.load`. The middle column gives their names in `--validate` output.

| Field | `--validate` | Calculation |
|---|---|---|
| `mean` | `load_estimate` | Sum the samples in increasing time order and divide once by the sample count converted to binary64. |
| `max` | `load_max` | Largest sample, including the search share. |
| `t_max_us` | — | Earliest time in µs at which the maximum occurs. |
| `q10`, `q50`, `q90` | `load_q10`, `load_q50`, `load_q90` | [Nearest ranks](11_evaluation_metrics.md#eq-11-041) of all samples at probabilities 0.1, 0.5 and 0.9, without interpolation. |
| `n_cov` | `n_cov` | Counts of live covered targets at 60 s, 120 s and the earlier of 180 s and the last grid time. The first two entries are `null` for times at or beyond the run end. |

**Example.** Even constant samples can give a mean slightly different from the peak. In [SCN-ARC-SINGLE](#1064-scn-arc-single) with the file's seed 1,101, run 0 and no overrides, the single target stays covered on the 50,000 µs grid for 180 s. Search contributes zero. All sampled ranges select 1,000 µs dwells. The one band gives $`(2\times1{,}000+0)/1{,}000{,}000=0.002`$ at all 3,600 samples. The first maximum is at zero and the last count is at 179.95 s. Adding the samples in binary64 gives the following part of the cell line [D].

```text
load_estimate=0.0019999999999998413 load_max=0.002 load_q10=0.002 load_q50=0.002 load_q90=0.002 n_cov=1,1,1 exploratory=-
```

**Summation order.** Take 300 covered targets, each using two 1,000 µs dwells per second and no switch time. With $`\rho_s=600{,}000/999{,}600`$, adding 0.002 per target to the search share gives 1.2002400960384159. Adding $`300\times0.002`$ in one step would give 1.2002400960384154 [D].

<a id="reading-validate"></a>
**Reading `--validate`.** The command checks the inputs without writing run files. When the file parses with `meta.kind = "CAMPAIGN"`, PHAROS applies the [campaign file and cell checks](#1086-execution-and-resumption), then runs S3 at `campaign.run_index_base` for every included cell that passed S2, even after a campaign-wide error. For any other input it checks a single scenario at run index zero. Run assembly follows only if S3 succeeds.

For a campaign, PHAROS prints the file findings first, then each cell line in increasing cell order with that cell's [sorted findings](#1051-validation-stages-and-ordering), then the campaign-wide list. This last list can include S1 or S2 findings about the campaign. A single scenario has one cell line followed by its findings.

If S3 throws an exception, PHAROS retains the findings collected so far and adds one `E-CFG` finding for that cell. The rule identifies the failure and the text gives its original error class and its message, if it has one. Validation continues with the remaining cells.

A cell line starts with `cell=<number> config_hash=<hash>`, with `cell=-` for a single scenario. The hash is the cell hash $`H_{cfg}`$, or `-` if the configuration is absent or S0, S1 or S2 reported an error. The six load fields follow in the order of the example. Each is `-` if the hash is absent, S3 was skipped or failed, or there is no estimate. Otherwise the [real numbers](12_logs_manifest.md#eq-12-001) precede three comma-separated counts, with `-` for each null.

The final field, `exploratory`, lists the [reasons](#1016-variant-selection-exploratory-flags-and-purpose) separated by commas in the order of `flags.exploratory_reasons` in the manifest. A valid cell shows its reasons even without a load estimate. `exploratory=-` means the cell has no reasons, has errors or was skipped.

The last line, `summary cells=<n> errors=<n> warnings=<n>`, counts all expanded cells including exclusions, or one for a single scenario. Completed validation returns 2 with errors and 0 otherwise.

### 10.5.5 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-scn-016"></a>REQ-SCN-016 | PHAROS shall test pairs by [EQ-10-017](#eq-10-017). | For the [two crossing targets](../../tests/vectors/TV-SCN-010.toml) of [TV-SCN-010](#tv-scn-010), first and last violations are exactly 15,350,000 and 24,650,000 µs with `ONE-WAY`, 16,700,000 and 23,300,000 µs with `TWO-WAY`. | [test_minsep.cpp](../../tests/unit/scenario/test_minsep.cpp) `[scenario][tv][TST-SCN-016]` |
| <a id="req-scn-017"></a>REQ-SCN-017 | PHAROS shall apply each [rule](#1052-rule-list) at its stage and order its [messages](#1053-message-format) deterministically. | Two out-of-range dwell settings in [TV-SCN-012](#tv-scn-012) give two S1 errors and no S2 check. With the test registrations, the eight [TV-SCN-017](#tv-scn-017) lists give zero plug-in errors each for the first four and one each for the last four. Two resolutions of SCN-LOAD-W2-BASE give identical message bytes. | [test_validate.cpp](../../tests/unit/config/test_validate.cpp) `[config][validate][TV-SCN-012]`, [test_plugins.cpp](../../tests/unit/config/test_plugins.cpp) `[config][plugins][TV-SCN-017]`, [test_resolver.cpp](../../tests/unit/scenario/test_resolver.cpp) `[scenario]` |
| <a id="req-scn-018"></a>REQ-SCN-018 | For an accepted run with usable base tables PHAROS shall record the [estimate](#eq-10-019) in the manifest and issue `W-HIGHLOAD SCN_HIGHLOAD` exactly when its maximum reaches or exceeds 1. | The two load bases and the overload demo match independently computed peaks and first peak times exactly. Only the demo gives the warning, once. A policy change or a period override in the T1 test leaves the recorded peak at $`1{,}000/980{,}000`$. | [test_load.cpp](../../tests/unit/scenario/test_load.cpp) `[scenario]`, [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app]` |

## 10.6 Standard scenarios

### 10.6.1 Catalog

The [scenario directory](../../scenarios/) contains eleven starting configurations. The table gives `meta.id`, the target count before overrides and the duration from `run.end_us`. The [load families](#1066-scn-load-n) name configurations derived from these files.

| Scenario | Purpose | Targets | Duration (s) |
|---|---|---:|---:|
| `SCN-BLAIR-T1` to `SCN-BLAIR-T6` ([files](../../scenarios/)) | Validate [benchmark trajectories T1 to T6](#1063-scn-blair-t1--scn-blair-t6-scn-blair-all) | 1 each | 165, 150, 145, 185, 182, 188 |
| [`SCN-ARC-SINGLE`](../../scenarios/scn_arc_single.toml) | Check [arc motion and two turns](#1064-scn-arc-single) | 1 | 180 |
| [`SCN-DEMO-50AC`](../../scenarios/scn_demo_50ac.toml) | Demonstrate [gradual arrivals](#1065-shared-aircraft-group-distribution) and scheduled search | 50 | 180 |
| [`SCN-LOAD-BASE`](../../scenarios/scn_load_base.toml) | Vary [target count and search load](#1066-scn-load-n) | 100 | 180 |
| [`SCN-LOAD-W2-BASE`](../../scenarios/scn_load_w2.toml) | Vary the load with [two class weights](#1066a-scn-load-w2-n) | 50 + 50 | 180 |
| [`SCN-OVERLOAD-DEMO`](../../scenarios/scn_overload_demo.toml) | Demonstrate the [high-load warning](#1067-scn-overload-demo) | 300 | 180 |

### 10.6.2 Standard presets

The [presets](../../presets/) supply geometry, radar rules or a static tracking table. Each tracking preset sets only `alg.edf.aircraft`, with bands starting at 0, 20, 40, 60, 80, 100 and 120 km. The [calibration](09_scheduling_algorithms.md#921-class-and-range-band-tables) ends at the shortest dwell's upper receive limit (about 135.9 km). The last band applies beyond that limit too. The [validation report](../validation.md#static-revisit-tables) identifies the calibration inputs and checks.

| Preset | Values supplied | Use |
|---|---|---|
| [`blair96_geometry`](../../presets/blair96_geometry.toml) | Site latitude, longitude and height zero, `FLAT` Earth and `NONE` for Earth blockage | T1–T6 |
| [`blair96_radar`](../../presets/blair96_radar.toml) | `BLAIR` gives every dwell the same length and `BLAIR-OR` combines per-dwell decisions | T1–T6 |
| [`std_edf_cal_blair6`](../../presets/std_edf_cal_blair6.toml) | One dwell, periods 1,000, 1,000, 1,000, 980, 910, 730 and 530 ms | T1–T6 |
| [`std_edf_cal_ladder`](../../presets/std_edf_cal_ladder.toml) | Two dwells, periods 1,000, 1,000, 1,000, 990, 970, 880 and 760 ms | Both load bases and the overload demo |
| [`std_edf_cal_ladder_t05`](../../presets/std_edf_cal_ladder_t05.toml) | Two dwells, periods 500, 500, 500, 500, 480, 440 and 380 ms | Shorter periods |
| [`std_edf_cal_ladder_t2`](../../presets/std_edf_cal_ladder_t2.toml) | Two dwells, periods 2,000, 2,000, 2,000, 1,990, 1,930, 1,770 and 1,520 ms | Longer periods |

The [key index](#1027-key-index) lists the class and track initialization defaults. The [group scenarios](#1065-shared-aircraft-group-distribution) use the default [altitude and speed ranges, mean radar cross sections and turn limits](#1037-target-group-schema) and the default maneuver distribution. [`SCN-ARC-SINGLE`](#1064-scn-arc-single) and `SCN-DEMO-50AC` name no preset and supply a static table with one band.

**Campaigns.** The [five campaign files](../../campaigns/) expand into the following [cells](#eq-10-020). `DECISION` uses the [two-stage rule](#1084-two-stage-seed-expansion-eq-10-022). `LOOK` uses a fixed number of runs per cell. All four load campaigns start from `SCN-LOAD-BASE`.

| Campaign | What varies | Cells | Run plan |
|---|---|---:|---|
| [`SCN-BLAIR-ALL`](../../campaigns/blair96_all.toml) | Six paired choices of trajectory and duration | 6 | `DECISION` |
| [`LOAD-LADDER`](../../campaigns/exp_load_ladder.toml) | `Static-EDF`, `Static-WMDD` and `VKB-EDF` at three search loads and ten counts | 90 | `DECISION` |
| [`PERF-REFERENCE`](../../campaigns/perf_reference.toml) | Same grid with `Static-EDF`, `Static-WMDD` and `Static-TB` | 90 | `LOOK`, 10 |
| [`EXP-ALG-LADDER-PAPER`](../../campaigns/exp_alg_ladder_paper.toml) | Six policies at 100, 200, 300, 400 and 500 targets without search | 30 | `LOOK`, 30 |
| [`EXP-ALG-SCHED-PAPER`](../../campaigns/exp_alg_sched_paper.toml) | Same policies and counts with 300 search dwells per frame | 30 | `LOOK`, 30 |

`PERF-REFERENCE` uses master seed 20,270,501 and the other three load campaigns use 20,270,601. The last two compare the policies `Static-EDF`, `Static-WMDD`, `Static-TB`, `Static-HPEDF`, `VKB-EDF` and `WB-EDF`. They select the dwell rule [`BLAIR`](06_radar_sensor_model.md#mdl-rad-dwell-v1), so every dwell lasts 1 ms as in the paper.

### 10.6.3 SCN-BLAIR-T1 – SCN-BLAIR-T6, SCN-BLAIR-ALL

Each benchmark run follows one [reconstructed trajectory](05_target_models.md#mdl-tgt-blair6-v1) with `RECON-FIG`. The [catalog](#1061-catalog) gives the durations from [Blair and Watson (1996)](C_references.md#blair1996tr), table 6.1 [P]. For the six files, the only changes in the declarations are `meta.id`, `meta.title`, `target[t].preset` and `run.end_us`.

All six use `VALIDATION`, master seed 1,996 and the first three [presets](#1062-standard-presets) in table order. The resulting model choices are [standard for validation](#1016-variant-selection-exploratory-flags-and-purpose). Target `t` spawns at zero with a declared cue range of 200 km, which exceeds the starting ranges of all six targets. The [Static+EDF](09_scheduling_algorithms.md#912-layers-and-combinations) policy tracks it with one dwell per job and no search. The [trajectory checks](05_target_models.md#537-acceptance-criteria-and-recorded-results-eq-05-023) cover motion, while the validation report uses a [separate two-dwell campaign](../validation.md#single-target-closed-loop) to check tracking in closed loop.

T1 receives its cue at time zero and stays covered throughout the run. Its shortest static period is 980 ms [D].

`SCN-BLAIR-ALL` starts from the T1 file. Cells 0 through 5 set the preset and duration together for T1 through T6, respectively. To compare the six cell values with the published cost average, [count T1 twice](11_evaluation_metrics.md#mdl-evl-cost-v1) when taking their mean. The scenarios omit the benchmark's false alarms and countermeasures ([CH00 0.2](00_document_guide.md#02-scope)).

### 10.6.4 SCN-ARC-SINGLE

This [arc](#mdl-scn-arc-v1) gives a constant-range segment followed by two full turns. Target `t1` starts at time zero on a clockwise arc centered at bearing 0°, with slant range 90 km, altitude 5,000 m, speed 280 m/s and mean radar cross section (RCS) 1 m². The declared cue range is 200 km.

At 40 s the target starts a 360° turn toward the radar at 3 g. At 110 s it starts a 360° turn away at 5 g. During the turns the [range](#req-scn-020) varies from about 84.7 to 93.2 km [D]. The file's local one-second, two-dwell table and disabled search give the [constant load example](#1054-load-estimate-eq-10-018-eq-10-019).

### 10.6.5 Shared aircraft-group distribution

Both load bases and both demonstrations generate `AIRCRAFT` groups with `RANDOM` maneuvers under `MARKOV-CT`. They differ in count and arrival times. The intervals describe the draws before the [generator](#eq-10-015) checks coverage at spawn. All four files set `scenario.min_elev_deg` to 0.5° and `scenario.minsep.mode` to `WARN`.

PHAROS samples the initial intervals uniformly to give equal weight to equal portions of each range [A]. The [group defaults](#1037-target-group-schema) supply altitude, speed and paired target types, while the files supply range, bearing and course spread.

| Quantity | Distribution or value | Source |
|---|---|---|
| Spawn time | Uniform draw rounded to µs, 0–60 s in `SCN-DEMO-50AC` and 0–10 s in the other three | [A] Spread arrivals over the demonstration or concentrate them at the start of a load test. |
| Initial slant range | Uniform, 20–100 km | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 1-4 [P]. |
| Initial bearing relative to the face | Uniform, −60° to 60° | Bearing limits in [Blair and Watson (1996)](C_references.md#blair1996tr), p. 4-1 [P]. |
| Course offset from the direction toward the site ([initial azimuth plus 180°](05_target_models.md#eq-05-063)) | Uniform, −45° to 45° | [A] Keep initial motion inbound while varying approach direction. |
| Initial altitude | Uniform, 790–4,570 m | [Group keys](#1037-target-group-schema) |
| Initial speed | Uniform, 251–457 m/s | [Group keys](#1037-target-group-schema) |
| Mean RCS (m²) and turn limit (g) | One uniform choice among (4, 3), (2, 4), (1.5, 4), (1.7, 6), (1.2, 7), (1.9, 7) | [Group keys](#1037-target-group-schema) |
| Straight interval | Exponential, mean 30 s | [Markov keys](05_target_models.md#545-parameters) |
| Turn duration | Uniform, 5–20 s | [Markov keys](05_target_models.md#545-parameters) |
| Lateral acceleration magnitude | Uniform between 2 g and the selected type's limit, at most 7 g with `LATERAL` | [Markov keys](05_target_models.md#545-parameters) and [type cap](05_target_models.md#eq-05-024) |

**First cue.** Each group specifies [`PD-LEVEL`](#eq-10-013) with requested detection probability $`p_*=0.9`$. With waveform 8 the six mean RCS values give cue ranges of about 104.8–141.6 km [D], all beyond the initial range. The [cue test](05_target_models.md#eq-05-060) still requires coverage at a grid time. A target can leave coverage between spawn and the first such time.

**SCN-DEMO-50AC.** This file uses master seed 20,270,101 and `logging.level = "L3"`. Group `ac` uses a local table of two dwells every second at all ranges. Its 100 scheduled search dwells of 1,000 µs per one-second frame give $`\rho_s=0.1`$ [D].

### 10.6.6 SCN-LOAD-$`n`$

The load ladder varies the number of targets and the beam time requested for search. `SCN-LOAD-` followed by $`n`$ denotes `SCN-LOAD-BASE` with `target_group[ac].count` set to $`n`$. `LOAD-LADDER` and `PERF-REFERENCE` vary $`n`$ from 50 to 500 in steps of 50. The base uses master seed 20,270,202 and 300 search dwells per frame.

**Search load.** A [grouped axis](#1081-schema) sets `models.MDL-RRM-SEARCH-v1` and `search.dwells_per_frame` together. With the shortest dwell of 1,000 µs, a frame of 999,600 µs divides into [integer search intervals](08_resource_management.md#eq-08-024) for both scheduled counts. A one-second frame would fail `E-CFG CFG_SEARCH_GRID` for either count. The fractions below are the [search shares](08_resource_management.md#eq-08-025) rounded to seven decimal places [D].

| Nominal share | Variant | Dwells per frame setting | Interval (µs) | $`\rho_s`$ |
|---:|---|---:|---:|---:|
| 0 | `NONE` | 300 (unused) | — | 0 |
| 0.3 | `SCHEDULED` | 300 | 3,332 | 0.3001200 |
| 0.6 | `SCHEDULED` | 600 | 1,666 | 0.6002401 |

**Tracking load.** Each live covered target contributes two dwells per period from [`std_edf_cal_ladder`](#1062-standard-presets) to the estimate. For example, at 90 km the band starts at 80 km and the contribution is $`2{,}000/970{,}000`$ [D]. The count $`n`$ alone cannot determine the peak. The number in coverage, the period and the duration per dwell can change after the last arrival. The [load summary](#1054-load-estimate-eq-10-018-eq-10-019) records the peak, its time and three coverage counts.

**Which targets enter the sample.** The load files use [`WARN`](#mdl-scn-minsep-v1) to keep the sample independent of the separation check [A]. A close encounter leaves the placement intact, while an invalid spawn can still cause a redraw. In dense groups `REDRAW` can exhaust the attempt limit, as in `SCN-LOAD-BASE` with 500 targets, seed 1 and run index 0 (`E-CFG SCN_REDRAW_LIMIT`) [D]. The [sensor](06_radar_sensor_model.md#mdl-rad-multitgt-v1) determines which echoes actually share a bin during a look.

### 10.6.6a SCN-LOAD-W2-$`n`$

The weighted ladder changes the relative priority of the two classes for policies that use weights. In `SCN-LOAD-W2-BASE`, `ac1` uses class `aircraft` with weight 1. Class `aircraft_w10` for `ac10` inherits from `aircraft` and sets weight 10. The [two static tables](#1079a-scn-load-w2-base-scenariosscn_load_w2toml) have identical bands.

For even $`n`$, `SCN-LOAD-W2-` followed by $`n`$ sets **both** `target_group[ac1].count` and `target_group[ac10].count` to $`n/2`$. For example, [TV-SCN-018](../../tests/vectors/TV-SCN-018.toml) sets each to 25 for 50 targets. Both groups follow the [same distribution](#1065-shared-aircraft-group-distribution). The file keeps the unweighted base's seed and search settings. Weights do not enter [EQ-10-019](#eq-10-019), but the second group has its own target IDs and random streams. The two ladders need not give equal estimates at equal counts.

### 10.6.7 SCN-OVERLOAD-DEMO

This demonstration combines 300 targets with the [600-dwell search setting](#1066-scn-load-n). It uses master seed 20,270,303, `logging.level = "L3"` and the same static periods as `SCN-LOAD-BASE`. At run index zero, [`--validate`](#1054-load-estimate-eq-10-018-eq-10-019) reports a peak of about 1.2022 at 9.95 s and issues `W-HIGHLOAD SCN_HIGHLOAD` [D].

### 10.6.9 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-scn-019"></a>REQ-SCN-019 | The distribution shall include the [scenarios](#1061-catalog), [presets and campaigns](#1062-standard-presets). Each scenario and campaign shall validate with its supplied settings. | `--validate` returns 0 for each of 11 scenarios and 5 campaigns. The bundle test checks the T1 exit code. The staging test checks zero errors through S3 for all scenarios, through S2 for 246 campaign cells and through S3 for 66 of them. | [test_staging_runs.cpp](../../tests/unit/registry/test_staging_runs.cpp) `[registry][staging]` (resolver), [bundle_check.ps1](../../tools/build/bundle_check.ps1) `--validate` (T1) |
| <a id="req-scn-020"></a>REQ-SCN-020 | For the supplied cases PHAROS shall reproduce the resolved cue times, [arc motion](#1064-scn-arc-single) and [overload peak](#1067-scn-overload-demo). | In `SCN-LOAD-BASE` cue presence and time agree exactly between S3 and the target simulation, with more than 90 cues. In [TV-SCN-011](#tv-scn-011) the 90 km arc deviates by at most 0.001 m before the first turn and has range extrema of 84,677.0 and 93,232.7 m within 1 m. The demo peak lies in $`[1.1,600{,}000/999{,}600+300(2{,}000/760{,}000)]`$ with zero separation redraws. | [test_resolver.cpp](../../tests/unit/scenario/test_resolver.cpp) `[scenario]`, [test_cue_arc.cpp](../../tests/unit/scenario/test_cue_arc.cpp) `[scenario][tv][TST-SCN-014]`, [test_load.cpp](../../tests/unit/scenario/test_load.cpp) `[scenario]` |

## 10.7 Example files

### 10.7.1 `presets/blair96_geometry.toml`

The [geometry preset](../../presets/blair96_geometry.toml) removes Earth blockage from the coverage test by pairing a flat Earth with `NONE` for [line of sight](04_coordinates_earth.md#431-variants).

### 10.7.1a `presets/blair96_radar.toml`

The [radar preset](../../presets/blair96_radar.toml) selects the two rules of the published benchmark: one [dwell length](06_radar_sensor_model.md#mdl-rad-dwell-v1) for every range (`BLAIR`) and a separate [detection decision](06_radar_sensor_model.md#eq-06-057) in each dwell (`BLAIR-OR`).

### 10.7.5 SCN-BLAIR-T1 `scenarios/scn_blair_t1.toml`

In the [T1 scenario](../../scenarios/scn_blair_t1.toml), `presets` in `[meta]` lists the [settings files](#1062-standard-presets) to load in order. The singular `preset` in `[[target]]` selects the [benchmark trajectory](#1032-blair-preset) for target `t`.

```toml
[meta]
presets = ["blair96_geometry", "blair96_radar", "std_edf_cal_blair6"]

[[target]]
name = "t"
kind = "BLAIR-PRESET"
preset = "T1"
```

### 10.7.6 SCN-ARC-SINGLE `scenarios/scn_arc_single.toml`

The [arc scenario](../../scenarios/scn_arc_single.toml) supplies its [static revisit table](09_scheduling_algorithms.md#923-parameters) directly, without a preset. The band and class `aircraft` both specify two dwells, so this table also works when the scenario withholds [`K`](09_scheduling_algorithms.md#913-shared-world-rules).

### 10.7.9 SCN-LOAD-BASE `scenarios/scn_load_base.toml`

The [load scenario](../../scenarios/scn_load_base.toml) sets `search.frame_us` to 999,600 to give [integer spacing](#1066-scn-load-n) between initial search releases.

### 10.7.9a SCN-LOAD-W2-BASE `scenarios/scn_load_w2.toml`

The [weighted scenario](../../scenarios/scn_load_w2.toml) repeats the [preset's](../../presets/std_edf_cal_ladder.toml) three arrays under `[alg.edf.aircraft_w10]` because [class inheritance](#1025-track_classclass) does not cover plug-in tables.

### 10.7.11 SCN-BLAIR-ALL `campaigns/blair96_all.toml`

Each row of `values` in the [benchmark campaign](../../campaigns/blair96_all.toml) supplies both keys in order. This [grouped axis](#1081-schema) gives the six cells of [10.6.3](#1063-scn-blair-t1--scn-blair-t6-scn-blair-all).

```toml
[[axis]]
name = "target"
keys = ["target[t].preset", "run.end_us"]
values = [ ["T1", 165_000_000], ["T2", 150_000_000], ["T3", 145_000_000],
           ["T4", 185_000_000], ["T5", 182_000_000], ["T6", 188_000_000] ]
```

### 10.7.12 Load ladder `campaigns/exp_load_ladder.toml`

The [load ladder](../../campaigns/exp_load_ladder.toml) combines a grouped search axis with a target-count axis. [Cell expansion](#1082-cell-expansion-eq-10-020) shows how to recover the policy and both settings from a cell number.

## 10.8 Campaign files (INF-CAMPAIGN-v1)

<a id="inf-campaign-v1"></a>
### INF-CAMPAIGN-v1 Campaign files, cell expansion, run numbering, and two-stage seed expansion

A **campaign** repeats the same experiment for each combination of policy and settings. An **arm** names an alternative, such as a policy. An **axis** lists the values to try for a setting such as target count. Each combination of an arm and axis choices is a numbered **cell**, and the **run index** distinguishes its repetitions.

**Example.** This file compares two policies at each of two target counts. Save it in the `campaigns/` folder so the relative path reaches [the load scenario](../../scenarios/scn_load_base.toml). The example shortens each run to 20 s.

```toml
[meta]
kind = "CAMPAIGN"
format_version = "1.0"

[campaign]
id = "SMALL-LADDER"
arm_role = "POLICY"
base = "../scenarios/scn_load_base.toml"
master_seed = 1
cell_kind = "DECISION"
set = [
  { key = "evaluation.cap.axis", value = "target_group[ac].count" },
  { key = "run.end_us", value = 20_000_000 },
  { key = "evaluation.stat.runs_stage1", value = 10 },
  { key = "evaluation.stat.runs_total_stage2", value = 14 }
]

[[arm]]
name = "Static-EDF"
set = [{ key = "policy.plugins", value = ["ALG-EDF-v1"] }]

[[arm]]
name = "Static-WMDD"
set = [{ key = "policy.plugins", value = ["ALG-EDF-v1", "ALG-WMDD-v1"] }]

[[axis]]
name = "n"
key = "target_group[ac].count"
values = [20, 60]

[[pair]]
hypothesis = "H-SAMPLE"
base = "Static-EDF"
metrics = [1, 19, 83]
```

For each target count, `H-SAMPLE` compares `Static-WMDD` with the baseline `Static-EDF` on three [metrics](11_evaluation_metrics.md#110-overview): the share of targets that failed (1), the root mean square velocity error outside maneuvers (19, with the 1 m/s² threshold) and the share of tracking jobs that missed the requested deadline (83). The [numbering rule](#1082-cell-expansion-eq-10-020) gives the following cells [D].

| Cell $`c`$ | Arm | `target_group[ac].count` | Role in `H-SAMPLE` |
|---|---|---|---|
| 0 | `Static-EDF` | 20 | Baseline for cell 2 |
| 1 | `Static-EDF` | 60 | Baseline for cell 3 |
| 2 | `Static-WMDD` | 20 | Candidate against cell 0 |
| 3 | `Static-WMDD` | 60 | Candidate against cell 1 |

**Runs.** The four cells each start with run indices 0 through 9. With the supplied settings and seed, all four meet the failure limit at the first decision (`PASS`), so the campaign ends after 40 runs [D]. A cell still `UNDECIDED` would receive [runs 10 through 13](#1084-two-stage-seed-expansion-eq-10-022). For a fixed thirty runs per cell, choose `cell_kind = "LOOK"` and set `evaluation.stat.runs_look_metric` to 30 in `campaign.set`.

### 10.8.1 schema

The [configuration schema](../../schemas/config.schema.toml) declares the types and limits for the six sections of a campaign file.

| Section | Occurrences | Purpose |
|---|---|---|
| `[meta]` | One | `kind = "CAMPAIGN"` and [format version 1.0](#10110-schema-version-metaformat_version) are required. The only other [metadata](#1022-meta) are `title` and `description`. |
| `[campaign]` | One | Base scenario, sampling rule and shared settings |
| `[[arm]]` | Zero or more | One named alternative per table |
| `[[axis]]` | Zero or more | One independently varied dimension per table |
| `[[exclude]]` | Zero or more | One condition for skipping cells per table |
| `[[pair]]` | Zero or more | Comparisons against one baseline arm per table |

A `set-list` is an array of tables of the form `{ key = "path", value = ... }`. Assignments use [configuration paths](#1013-configuration-paths-and-selectors) and the type of the setting at that path.

**Shared settings.** All cells start from the [base scenario](#1012-metadata-table-meta-and-file-locations) and share the following campaign settings.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `campaign.id` | — | Campaign folder name and run ID prefix | — | `string` | None; required | `^[A-Za-z0-9][A-Za-z0-9-]{0,63}$` | Keep runs under one directory (ADR-1005) | [A] | `FILE-FORMAT` |
| `campaign.base` | — | Scenario file path | — | `string` | None; required | — | Share one starting scenario (ADR-1005) | [A] | `EXPERIMENT` |
| `campaign.arm_role` | — | `POLICY` enables the [fairness check](#1086-execution-and-resumption). `GENERAL` skips it. | — | `enum{GENERAL, POLICY}` | GENERAL | — | Allow comparisons of other settings too (ADR-1005) | [A] | `EXPERIMENT` |
| `campaign.master_seed` | $`M`$ | Master seed for every cell | — | `int64` | None; required | [0, 9223372036854775807] | Align random inputs across cells (ADR-1005) | [A] | `EXPERIMENT` |
| `campaign.cell_kind` | — | `LOOK` uses a fixed sample. `DECISION` tests a failure limit. See [run counts](#1084-two-stage-seed-expansion-eq-10-022). | — | `enum{DECISION, LOOK}` | None; required | — | Select one sampling rule for all cells (ADR-1005) | [A] | `EXPERIMENT` |
| `campaign.run_index_base` | $`r_0`$ | [First run index](#eq-10-021) in each cell | — | `int64` | 0 | [0, 4294967295] | Start a series at a chosen index (ADR-1007) | [A] | `EXPERIMENT` |
| `campaign.set` | — | Assignments for all cells | — | `set-list` | `[]` | — | Override the base once for the campaign (ADR-1005) | [A] | `EXPERIMENT` |

**Arms and axes.** A single path takes one complete value per entry of `axis.values`, even when that value is itself an array. For a grouped axis (*zipped axis* in messages), each entry must be an array with one value per path in `axis.keys`, in the same order. For example, [the benchmark axis](#10711-scn-blair-all-campaignsblair96_alltoml) varies a preset and its end time together.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `arm.name` | — | Unique arm identifier | — | `string` | None; required | `^[A-Za-z0-9][A-Za-z0-9_-]{0,31}$` | Identify the alternative in each comparison (ADR-1005) | [A] | `FILE-FORMAT` |
| `arm.set` | — | Assignments for this arm | — | `set-list` | `[]` | — | Reuse the alternative across settings (ADR-1005) | [A] | `EXPERIMENT` |
| `arm.label` | — | Display text | — | `string` | "" | At most 64 characters | Label an arm independently of its name (ADR-1005) | [A] | `USER-PREFERENCE` |
| `axis.key` | — | Path for a single setting | — | `string` | None | — | Vary one setting at a time (ADR-1005) | [A] | `EXPERIMENT` |
| `axis.keys` | — | Paths for a grouped axis | — | `array<string>` | None | Length 2 to 16 | Keep related values together (ADR-1005) | [A] | `EXPERIMENT` |
| `axis.values` | — | Ordered choices for this axis | — | `array<any>` | None; required | Length 1 to 10000 | Specify which points to sample (ADR-1005) | [A] | `EXPERIMENT` |
| `axis.name` | — | Display name, otherwise the path or the paths joined by `+` | — | `string` | None | At most 64 characters | Give a group a short name (ADR-1005) | [A] | `USER-PREFERENCE` |

**Exclusions and pairs.** An exclusion selects [cells to skip](#1082-cell-expansion-eq-10-020). A pair selects comparisons for `batch_pairs.csv` without changing the runs. [Aggregation](11_evaluation_metrics.md#11107-paired-comparisons) matches included cells at the same axis positions and subtracts the baseline from the candidate.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `exclude.match` | — | List of tests on the arm name or axis values | — | `set-list` | None; required | — | Skip combinations without renumbering cells (ADR-1005) | [A] | `EXPERIMENT` |
| `pair.hypothesis` | — | Comparison label, which may recur across tables | — | `string` | None; required | `^[A-Za-z0-9][A-Za-z0-9_.:+-]{0,63}$` | Identify related comparisons (ADR-1005) | [A] | `EXPERIMENT` |
| `pair.base` | — | Baseline arm name. Its cell is `cell_b` in `batch_pairs.csv`. | — | `string` | None; required | — | Fix the reference for subtraction (ADR-1005) | [A] | `EXPERIMENT` |
| `pair.arms` | — | Candidate arm names. Their cells are `cell_a`. An omitted or empty list selects all other arms in file order. | — | `array<string>` | `[]` | — | Compare several alternatives to one baseline (ADR-1005) | [A] | `EXPERIMENT` |
| `pair.metrics` | — | Metric numbers in comparison order | — | `array<int64>` | None; required | Length 1 to 1000 | Select the reported differences (ADR-1005) | [A] | `EXPERIMENT` |

**File checks.** After [syntax checking](#1011-syntax) at S0, PHAROS checks the campaign file at S1 before resolving any cells. The [S1 rules](#1052-rule-list) cover the header and unknown or forbidden fields. The following checks apply to the campaign sections.

| Part | Rule | Error |
| --- | --- | --- |
| Sections | `[campaign]` is a table. Each repeated section is an array of tables. | `E-CFG CFG_TYPE` |
| Required fields | Each entry needs its required fields, including `match` in `[[exclude]]`. An absent `[campaign]` gives a finding on `campaign.id`. | `E-CFG CFG_REQUIRED` |
| Field type | The value has the declared type. Each `set-list` entry needs a string `key` and a `value`. | `E-CFG CFG_TYPE` |
| Enumeration | The string is a listed choice. | `E-CFG CFG_ENUM` |
| Bounds | Numbers, string and array lengths and patterns meet the schema limits, with the exceptions below. | `E-CFG CFG_RANGE` |
| `campaign.base` | The [path](#1012-metadata-table-meta-and-file-locations) names a regular file. | `E-CFG CFG_CAMPAIGN` |
| `arm.name` | Each name occurs only once. | `E-CFG CFG_RANGE` |
| `[[axis]]` | Exactly one of `key` and `keys` is present. `values` is nonempty and each grouped row supplies one value per path. | `E-CFG CFG_CAMPAIGN` |
| Arm and axis paths | `logging`, `evaluation.stat` and `evaluation.cap` and their subkeys are shared. An axis or arm cannot set them, even inside a table assigned to `evaluation`. Set them in the base, its presets, `campaign.set` or `--set` where permitted. | `E-CFG CFG_CAMPAIGN` |
| Assignments | Within a cell, each path may occur only once and different paths must set disjoint keys. A table counts as all the keys it contains across its possible values. For example, `radar` can appear alongside `radar.dwell_time_us` only if no `radar` value sets `dwell_time_us`. If an assignment renames a target or target group, for example with `target_group[ac].name`, no other assignment of the cell can set a key of that element under its old or new name. PHAROS checks `campaign.set`, the axes and then each arm separately. | `E-CFG CFG_CAMPAIGN_CONFLICT` |
| `--set` with a campaign | No `--set` sets a key of an axis or an arm, directly or inside a table. It would give every cell the same value, while the tables name each cell by its axis entry and arm. Nor does it rename an element that such a key selects by name, for example `target_group[ac]`. If an axis or an arm renames an element, both rules hold for each of its names. A key from the base, its presets or `campaign.set` can be overridden. The rule applies once every cell accepts the `--set` options. | `E-CFG CFG_CAMPAIGN_CONFLICT` |
| `exclude.match` | Each key is an axis path, including a column of a grouped axis, or `"arm"` with a string value. An unknown arm name matches no cell. | `E-CFG CFG_CAMPAIGN` |
| `pair.hypothesis` | The string matches its pattern. | `E-CFG CFG_CAMPAIGN` |
| `pair.arms` | Each candidate name occurs at most once per list. | `E-CFG CFG_RANGE` |
| `pair.metrics` | The value is an array of integers. A type error ends the checks on this array. | `E-CFG CFG_TYPE` |
| `pair.metrics` | The array has 1 to 1,000 elements. Even after a length error, PHAROS checks each integer for duplication and then eligibility. | `E-CFG CFG_CAMPAIGN` |
| `pair.metrics` | Each number occurs at most once per list. | `E-CFG CFG_RANGE` |
| `pair.metrics` | Each number has a [metric row](11_evaluation_metrics.md#111010-metric-ordinals-and-aggregation-forms) in `summary.csv` and differs from 81 and 88. | `E-CFG CFG_CAMPAIGN` |
| Arm references | For a pair that passed its field checks, `base` names a declared arm and each candidate names another declared arm. | `E-CFG CFG_CAMPAIGN` |

When resolving a cell, PHAROS checks `CAMPAIGN-SET` permission for each assignment. Assigning `meta.*`, `run.master_seed` or `run.index` gives `E-CFG CFG_SECTION_NOT_ALLOWED`.

### 10.8.2 Cell expansion (EQ-10-020)

The arm varies slowest and the last axis fastest. PHAROS numbers the entire grid before skipping any cell, so adding an exclusion leaves every cell number unchanged.

<a id="eq-10-020"></a>
**EQ-10-020 Cell count and zero-based cell index** [D]

```math
N_c=N_a\prod_{\ell} n_\ell,\qquad
c\gets j_a,\qquad
c\gets c n_\ell+i_\ell\quad\text{for each axis in file order}.
```

The grid has $`N_c`$ cells, with $`N_a`$ arms and $`n_\ell`$ choices on axis $`\ell`$. The arm index $`j_a`$ and choice indices $`i_\ell`$ start at zero in file order. Each grouped row counts as one choice. Without arms, use $`N_a=1`$ and $`j_a=0`$. Without axes, the product is 1 and the index stays at $`j_a`$. To recover the choices, divide $`c`$ successively by the axis sizes in reverse order. Each remainder gives that axis's index. The final quotient gives the arm index.

The grid limit has no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| Maximum $`N_c`$ | 1,000,000 | Bound the grid before expansion (`E-CFG CFG_CAMPAIGN`) |

**Example.** In [the load ladder](../../campaigns/exp_load_ladder.toml), three arms, three rows of search settings and ten target counts give 90 cells. To decode cell 47, divide 47 by 10, then the quotient 4 by 3. The remainders 7 and 1 select the eighth count and second search row. The final quotient 1 selects the second arm [D].

| Cell | Arm | Search model and dwells per frame | Target count |
|---|---|---|---|
| 0 | `Static-EDF` | `NONE`, 300 | 50 |
| 1 | `Static-EDF` | `NONE`, 300 | 100 |
| 47 | `Static-WMDD` | `SCHEDULED`, 300 | 400 |
| 89 | `VKB-EDF` | `SCHEDULED`, 600 | 500 |

The table shows declared values. With `NONE` there is no search, so the count of 300 has no effect. The resolved configuration omits it (`W-CFGINACTIVE CFG_INACTIVE_KEY`).

**Exclusions.** A cell is excluded if at least one `match` list is nonempty and every test in that list succeeds. A test with key `"arm"` requires an arm of the given name. Any other key compares the specified value with the selected axis entry before overrides. A test on one column leaves the rest of a grouped row unrestricted.

PHAROS compares the [canonical JSON](#eq-10-002) of the two values after applying any schema conversion for that path. For example, a test for integer `2` matches `2.0` on the `float64` path `track_class.aircraft.weight` [D]. A test value that matches no entry excludes nothing and produces no message.

**Assignment order.** Each cell follows the [layer order](#eq-10-001), with `campaign.set` and `arm.set` each in list order. Every `--set` option applies to every cell, so it cannot change a [key of an axis or an arm](#1081-schema).

### 10.8.3 Run indices, run IDs, and common random numbers (EQ-10-021)

Every included cell starts at the same index $`r_0`$ (`campaign.run_index_base`) and uses the campaign seed $`M`$. These take precedence over `run.index` and `run.master_seed` in the base scenario, which may omit both. The [sampling rule](#1084-two-stage-seed-expansion-eq-10-022) gives the initial count $`R_1`$ and largest possible total $`R_2`$ per cell.

<a id="eq-10-021"></a>
**EQ-10-021 Run index and run ID** [D]

```math
\begin{aligned}
r_j&=\begin{cases}
r_0+j & 0\le j\lt R_1 \quad\text{in stage 1},\\
r_0+R_1+j & 0\le j\lt R_2-R_1 \quad\text{in stage 2},
\end{cases}\\
\mathrm{runID}&=\mathrm{campaign.id}\ \Vert\ \texttt{/c}\ \Vert\
\langle c\rangle_5\ \Vert\ \texttt{/r}\ \Vert\ \langle r_j\rangle_5 .
\end{aligned}
```

The counter $`j`$ starts at zero **within each stage**. The stage and index also determine which [recording level](12_logs_manifest.md#121a2-effective-level) the run uses.

In the ID, $`\Vert`$ joins strings and $`\langle x\rangle_5`$ pads a decimal integer on the left with zeros to at least five digits, keeping all digits. The ID is the [run folder path](12_logs_manifest.md#1211-paths) below `--out`. For example, the first run of cell 2 in [the opening campaign](#inf-campaign-v1) is `SMALL-LADDER/c00002/r00000`. PHAROS checks $`r_0+R_2-1\le 2^{32}-1`$ at S2 (`E-CFG CFG_CAMPAIGN`).

**Common random numbers.** For a given $`r`$, completed runs that differ only in policy have the same target states and generated cues under the [conditions of CH03 3.6.3](03_execution_semantics.md#363-what-crn-does-and-does-not-guarantee). [Section 10.4.5](#1045-properties) covers changes in group size.

### 10.8.4 Two-stage seed expansion (EQ-10-022)

A `DECISION` campaign tests whether each included cell's failure fraction is at most the configured limit. With two stages enabled, an undecided cell gets more runs with the **same seed** and the next run indices. A `LOOK` campaign uses a fixed count. All cells share the [sampling settings](11_evaluation_metrics.md#111011-sample-size-rules) shown below, with defaults in parentheses.

| `campaign.cell_kind` | `evaluation.stat.two_stage` | Stage one $`R_1`$ | Maximum total $`R_2`$ |
|---|---|---|---|
| `LOOK` | Either value | `evaluation.stat.runs_look_metric` (50) | $`R_1`$ |
| `DECISION` | `OFF` ([experimental](#1016-variant-selection-exploratory-flags-and-purpose)) | `evaluation.stat.runs_stage1` (200) | $`R_1`$ |
| `DECISION` | `ON` (default) | `evaluation.stat.runs_stage1` (200) | `evaluation.stat.runs_total_stage2` (1,000) |

[Metric 1](11_evaluation_metrics.md#eq-11-024) is the fraction of evaluated targets that failed for any cause. Only the [stage-one decision on this metric](11_evaluation_metrics.md#11106-two-stage-sampling) under `evaluation.cap.criterion` selects cells for extension.

<a id="eq-10-022"></a>
**EQ-10-022 Cells to extend in a two-stage decision campaign** [D]

```math
\mathcal E_2 =
\{c\ \text{included}:\mathrm{decision}^{(1)}_c=\texttt{UNDECIDED}\}.
```

Here $`\mathrm{decision}^{(1)}_c`$ is the selected stage-one decision for cell $`c`$. For each cell in $`\mathcal E_2`$, PHAROS adds $`R_2-R_1`$ runs with indices $`r_0+R_1`$ through $`r_0+R_2-1`$, then uses both stages together for its final decision. No cell extends twice.

### 10.8.5 Campaign labels passed to the evaluator

The optional `evaluation.cap.axis` identifies the loads for [tracking capacity](11_evaluation_metrics.md#eq-11-027). The manifest label `campaign.t1_double` identifies the six-target benchmark and changes no result.

**Capacity.** Only a `DECISION` campaign with `evaluation.cap.axis` supplies a capacity grid. The key names an axis **path**, which can be one column of a grouped axis. Every value in that column must pass the [S2 numeric check](#1052-rule-list).

**Benchmark costs.** PHAROS sets `campaign.t1_double` to `ON` for [six-target reporting](11_evaluation_metrics.md#mdl-evl-cost-v1) exactly when both conditions hold and to `OFF` otherwise.

1. The base scenario file declares exactly one target, of kind `BLAIR-PRESET`, and no target groups.
2. Exactly one axis path selects that target's `preset`. Its column contains `T1` through `T6` once each, in any order, with no other values. No cell is excluded.

[`blair96_all.toml`](../../campaigns/blair96_all.toml) meets these conditions.

### 10.8.6 Execution and resumption

The command `--campaign <file> --out <root>` prepares the whole grid before any run starts. A configuration error during preparation stops the campaign.

**Preparation.** After creating the output root, PHAROS checks the [campaign file](#1081-schema) and the [cell count](#eq-10-020). A failure at either check stops expansion.

1. PHAROS resolves the base and overrides through [S0–S2](#1015-resolution-stages) for every cell in order, including excluded cells. All cells use the same copy of each input file, master seed $`M`$ and first run index $`r_0`$.
2. The first cell that resolves supplies the run counts for the [run index check](#eq-10-021) and the [capacity axis](#1085-campaign-labels-passed-to-the-evaluator) if present. PHAROS then compares cells as described below. If no cell resolves, it skips these checks.
3. On error, PHAROS prints the [sorted findings](#1051-validation-stages-and-ordering) for the file, for each refused cell in order below a line `cell=<number>` and for the campaign as a whole. Otherwise it takes an exclusive [lock](12_logs_manifest.md#1211-paths) on `<root>/<campaign.id>.lock`, or beside the folder that this name links to, before checking, creating or reusing `<root>/<campaign.id>/`. Failure to lock or create the folder gives `E-IO OUTPUT_CREATE` (exit code 1).

The lock covers resume, all workers and [aggregation](12_logs_manifest.md#12104-aggregation-rules). A second command with the same output root and campaign ID stops before it can change any campaign file. `--model-card` and the results view take the same lock before they add a [model card](12_logs_manifest.md#1291-generation-rules) to a run of the campaign.

The command does not print warnings on success or for a valid cell of a refused campaign. Each [run manifest](12_logs_manifest.md#1271-fields) includes the validation warnings for its cell. [`--validate`](#reading-validate) displays the findings of every cell without creating campaign output.

**Campaign definition.** To compute the campaign definition hash $`H_{cdef}`$, apply [EQ-10-002](#eq-10-002) to the parsed campaign file, remove `meta.title`, `meta.description`, `axis.name` and `arm.label` from the result, then write the SHA-256 digest of the canonical JSON bytes as 64 lowercase hexadecimal digits. The hash covers `[[pair]]` declarations and the base path. The base file contents have a separate digest.

**Cross-cell checks.** Both checks skip excluded cells and cells without a resolved configuration. Findings use `campaign:c` followed by the unpadded cell number. An excluded cell keeps its number and [cell hash](#eq-10-003) in the manifest.

- **Duplicates.** When two cells have the same cell hash $`H_{cfg}`$, both stay in the plan. For each repeat, the [`W-CAMPDUP CFG_CAMPDUP`](#1052-rule-list) message points to the first cell with that hash and names the later one. The [campaign manifest](12_logs_manifest.md#12102-campaign_manifestjson) records the warning at the later cell and names the first.
- **Fairness.** For `campaign.arm_role = "POLICY"`, PHAROS compares every pair of arms at the same axis **indices**, leaf by leaf in [canonical JSON](#eq-10-002), treating arrays as whole values. The policy keys `policy.*`, `alg.*`, `track_class.<class>.dwells`, `models.ALG-*` and `models.MDL-RRM-DECOVH-v1` may differ. PHAROS compares every other class key and the entire `radar_control.policy_may_change` list. A leaf may be missing if `W-CFGINACTIVE CFG_INACTIVE_KEY` reports that path or a dotted ancestor on the missing side. Each other difference gives `E-CFG CFG_FAIRNESS` at the lower cell number, with the path and both values (`-` for an absent value).

**Execution of one stage.** PHAROS plans runs in increasing cell order, then increasing run index. The [resume check](12_logs_manifest.md#1214-resume) selects the runs still needed. A mismatch (`E-CFG RESUME_MISMATCH`) or an I/O error ends the command before the stage starts.

Each run uses its cell's prepared settings, validation findings and [load tables](#1054-load-estimate-eq-10-018-eq-10-019), the campaign seed and its own index and stage. An error in S3 or [run assembly](#alg-10-1) gives `REJECTED` before the first event. A run that ends as `REJECTED` or `ABORT_*` leaves the other runs scheduled.

With [several workers](03_execution_semantics.md#392-campaign-threading-model), runs can finish in a different order. After Ctrl+C or Ctrl+Break, workers finish runs already claimed and stop taking new ones as they observe the interrupt. A second signal ends the process immediately with exit code 5.

After all workers finish, PHAROS checks the following conditions in order. The first that applies ends the stage **without aggregation**.

1. A worker failed to start or failed during execution (`E-RES INTERNAL`).
2. A [run has no folder of its own](12_logs_manifest.md#12104-aggregation-rules). PHAROS reports `E-IO AGGREGATE_DONE` for each such run in cell and run order.
3. An interrupt left runs unstarted.

**Aggregation.** When the stage completes, PHAROS [checks the run folders and writes the campaign results](12_logs_manifest.md#12104-aggregation-rules), including reused runs. Only after publishing stage one does it start the runs added by [EQ-10-022](#eq-10-022). An interrupt already observed before a nonempty extension leaves all its runs unstarted. If the extension runs, the next aggregation combines both stages and replaces the stage-one results.

**Exit code.** The first applicable row wins. The run statuses used here are those collected from the planned run folders during aggregation. A cell decision of `FAIL` alone leaves the command successful.

| Order | Condition | Exit code |
|---|---|---|
| 1 | Process error, including output creation, worker failure or an aggregation error | 1 |
| 2 | Command or configuration error, including a resume mismatch | 2 |
| 3 | Interruption with runs left unstarted | 5 |
| 4 | Any collected `REJECTED` | 2 |
| 5 | Any collected `ABORT_*` | 3 |
| 6 | Otherwise | 0 |

### 10.8.6a Manifest fields

The [campaign manifest](12_logs_manifest.md#12102-campaign_manifestjson) links each cell to its settings, stage decisions and run counts, while the [run manifest](12_logs_manifest.md#1271-fields) records validation findings, load and target groups.

**Record of INF-CAMPAIGN-v1** ([registry](../../registry/scn.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (default, only variant) [A] uses a common grid so comparisons can match cells by axis position (ADR-1005). |
| Code | [Campaign file](../../src/app/campaign_file.cpp), [Execution](../../src/app/campaign.cpp), [Aggregation](../../src/app/aggregate.cpp) |
| Tests | [TV-SCN-005](#tv-scn-005), [TST-SCN-021](#tst-scn-021), [TST-SCN-022](#tst-scn-022), [TST-SCN-023](#tst-scn-023), [TST-SCN-024](#tst-scn-024), [TST-SCN-025](#tst-scn-025) |

### 10.8.7 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-scn-021"></a>REQ-SCN-021 | PHAROS shall assign cell indices and run IDs by [EQ-10-020](#eq-10-020) and [EQ-10-021](#eq-10-021). | All 90 indices round-trip. Four selected cells and two run IDs match exactly. Excluding cell 10 of 12 preserves cells 9 and 11. | [test_campaign_file.cpp](../../tests/unit/campaign/test_campaign_file.cpp) `[campaign][TST-SCN-021]` |
| <a id="req-scn-022"></a>REQ-SCN-022 | Completed campaign runs that differ only in policy shall meet the truth digest condition of [REQ-EXE-018](03_execution_semantics.md#req-exe-018). | Zero differing digest bytes. | [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-EXE-014]` compares three policies in single runs. Campaign runs are not compared. |
| <a id="req-scn-023"></a>REQ-SCN-023 | PHAROS shall select cells by [EQ-10-022](#eq-10-022) after stage one, continue the run indices and record the decisions in the manifest. | In six cells starting with ten runs each, only `UNDECIDED` cells receive two more runs and have folder `r00011`. With first index 100 and 200 initial runs, the first added index is 300. | [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` and [test_campaign_file.cpp](../../tests/unit/campaign/test_campaign_file.cpp) `[campaign][TST-LOG-004]` |
| <a id="req-scn-024"></a>REQ-SCN-024 | PHAROS shall start no run until every cell passes S0–S2 and the campaign checks pass. | One invalid end time in three `LOOK` cells gives `E-CFG CFG_RANGE` at cell 1, exit 2 and no campaign directory. | [test_campaign_rules.cpp](../../tests/unit/campaign/test_campaign_rules.cpp) `[campaign][rules]` |
| <a id="req-scn-025"></a>REQ-SCN-025 | PHAROS shall set `campaign.t1_double` by [10.8.5](#1085-campaign-labels-passed-to-the-evaluator). | `ON` for the six benchmark presets. `OFF` when T6 is missing, T1 repeats, a cell is excluded or the load ladder is used. | [test_campaign_file.cpp](../../tests/unit/campaign/test_campaign_file.cpp) `[campaign]` and [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` |

## 10.9 Test vectors and test summary

### 10.9.1 Test vectors

The [vector tests](../../tests/unit/tv/test_tv_vectors.cpp) read the linked TOML files. `--verify vectors` runs the `engine` cases. [TV-SCN-009](#tv-scn-009) uses [test hooks](../../tests/unit/tv/test_tv_hooks.cpp) and [TV-SCN-017](#tv-scn-017) uses test plug-ins. [TV-SCN-007](#tv-scn-007) is a unit test with its inputs in the test file. The TV-ARC rows cover related checks from [CH02 2.12](02_system_architecture.md#212-test-vectors-and-test-index).

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-scn-001"></a>TV-SCN-001 | Canonical JSON and $`H_{cfg}`$ after exclusions, for equivalent spellings, an adjacent real and a change of numeric type | Exact | [TV-SCN-001.toml](../../tests/vectors/TV-SCN-001.toml) `[TV][SCN][engine]` |
| <a id="tv-scn-002"></a>TV-SCN-002 | Integer and real representations, formatted numbers and resolved TOML round trips | Exact, with zero normalized before bit comparison | [TV-SCN-002.toml](../../tests/vectors/TV-SCN-002.toml) `[TV][SCN][engine]` |
| <a id="tv-scn-003"></a>TV-SCN-003 | Precedence across all five layers for the false alarm probability, class weight, dwell count and scheduling tables | Exact | [TV-SCN-003.toml](../../tests/vectors/TV-SCN-003.toml) `[TV][SCN][engine]` |
| <a id="tv-scn-004"></a>TV-SCN-004 | Target ID blocks and the IDs shared by two group sizes | Exact | [TV-SCN-004.toml](../../tests/vectors/TV-SCN-004.toml) `[TV][SCN][engine]` |
| <a id="tv-scn-005"></a>TV-SCN-005 | The load ladder's cell count, selected arms and axis values, and run IDs with short and long numbers | Exact | [TV-SCN-005.toml](../../tests/vectors/TV-SCN-005.toml) `[TV][SCN][engine]` |
| <a id="tv-scn-006"></a>TV-SCN-006 | Times and lateral accelerations for T1 with `RECON-FIG` | Exact | [TV-SCN-006.toml](../../tests/vectors/TV-SCN-006.toml) `[TV][SCN][engine]` |
| <a id="tv-scn-007"></a>TV-SCN-007 | Load for one range band with all targets in coverage, and the first tested count reaching unit load for each of three search shares | Relative $`10^{-12}`$ for the grid, $`10^{-15}`$ for one search share. Counts and selected values exact. | [test_load.cpp](../../tests/unit/scenario/test_load.cpp) `[scenario][tv]` |
| <a id="tv-scn-008"></a>TV-SCN-008 | `PD-LEVEL` threshold, bisection count, required signal-to-noise ratio, detection probability and cue ranges | Relative $`10^{-9}`$, count exact | [TV-SCN-008.toml](../../tests/vectors/TV-SCN-008.toml) `[TV][SCN][engine]` |
| <a id="tv-scn-009"></a>TV-SCN-009 | Sampled group members, positions on both Earth models, the first resolved target, redraw outcomes, attempt limit and shared prefix | Relative $`10^{-12}`$ for vector reals, otherwise exact. The unit test also requires exact mean RCS and first target text. | [TV-SCN-009.toml](../../tests/vectors/TV-SCN-009.toml) `[TV][SCN][hooks]` and [test_generator.cpp](../../tests/unit/scenario/test_generator.cpp) `[scenario][tv][TST-SCN-011]` |
| <a id="tv-scn-010"></a>TV-SCN-010 | First and last times a crossing pair violates minimum separation | Exact | [TV-SCN-010.toml](../../tests/vectors/TV-SCN-010.toml) `[TV][SCN][engine]` |
| <a id="tv-scn-011"></a>TV-SCN-011 | Arc expansion, range deviations before and after turns, and the upper range test | Relative $`10^{-12}`$ for expansion reals. Absolute 1 mm before turns and 1 m after. Times and range verdict exact. | [TV-SCN-011.toml](../../tests/vectors/TV-SCN-011.toml) `[TV][SCN][engine]` |
| <a id="tv-scn-012"></a>TV-SCN-012 | Sorted rule tokens from S0 to S3, with stages, severities and resolved values where requested | Exact | [TV-SCN-012.toml](../../tests/vectors/TV-SCN-012.toml) `[TV][SCN][engine]` |
| <a id="tv-scn-015"></a>TV-SCN-015 | Group class, attempt counts and six values after a redraw (east, north, altitude, course, speed and elevation). Member 11 fails the spawn check and member 17 conflicts with target ID 65,546 at 121,850,000 µs. Both pass on their second attempt. | Exact | [TV-SCN-015.toml](../../tests/vectors/TV-SCN-015.toml) `[TV][SCN][engine]` and [test_generator.cpp](../../tests/unit/scenario/test_generator.cpp) `[scenario][tv][TST-SCN-011]` |
| <a id="tv-scn-016"></a>TV-SCN-016 | Default and benchmark look combination, waveform restrictions, permissions and model selection | Exact | [TV-SCN-016.toml](../../tests/vectors/TV-SCN-016.toml) `[TV][SCN][engine]` |
| <a id="tv-scn-017"></a>TV-SCN-017 | Policy lists with test plug-ins, including a missing L1 owner and overlapping layers. The unit test adds case 5 with a test registry. | Exact | [TV-SCN-017.toml](../../tests/vectors/TV-SCN-017.toml) `[TV][SCN][tests]` and [test_plugins.cpp](../../tests/unit/config/test_plugins.cpp) `[config][plugins][TV-SCN-017]` |
| <a id="tv-scn-018"></a>TV-SCN-018 | The load ladder settings on both load scenarios and the overload example give no exploratory reason | Exact | [TV-SCN-018.toml](../../tests/vectors/TV-SCN-018.toml) `[TV][SCN][engine]` |
| <a id="tv-arc-001"></a>TV-ARC-001 | Full configuration hash under changes in spelling, adjacent large seeds and integer versus real types | Exact | [TV-ARC-001.toml](../../tests/vectors/TV-ARC-001.toml) `[TV][ARC][engine]` and [test_hash.cpp](../../tests/unit/config/test_hash.cpp) `[config][hash][TV-ARC-001]` |
| <a id="tv-arc-003"></a>TV-ARC-003 | Exit code precedence for 13 combinations of command outcomes and for individual run statuses | Exact | [TV-ARC-003.toml](../../tests/vectors/TV-ARC-003.toml) `[TV][ARC][engine]` and [test_exit_codes.cpp](../../tests/unit/cli/test_exit_codes.cpp) `[cli][tv][TV-ARC-003]` |
| <a id="tv-arc-006"></a>TV-ARC-006 | Unregistered, duplicate or malformed algorithm IDs and incompatible API major versions | Required diagnostic text or build failure | [test_regtool_fields.cpp](../../tests/unit/registry/test_regtool_fields.cpp) `[registry][regtool][TV-ARC-006]`, [gen_table_check.cmake](../../tests/unit/plugin_route/gen_table_check.cmake) `pu_plugin_table_duplicate`, [bad_alg_id.cpp](../../tests/unit/plugin_route/bad_alg_id.cpp) `pu_plugin_table_bad_alg_id` and [bad_api_major.cpp](../../tests/unit/plugin_route/bad_api_major.cpp) `pu_plugin_table_bad_api_major` |
| <a id="tv-arc-011"></a>TV-ARC-011 | Eight `used_if` conditions on four merged configurations | Exact | [test_cond.cpp](../../tests/unit/config/test_cond.cpp) `[config][cond][TV-ARC-011]` |

### 10.9.2 Required tests, defined in CH14

The tags identify the public tests that check each property. [TST-SCN-007](#tst-scn-007) and [TST-SCN-013](#tst-scn-013) stop at re-reading the files, and [TST-SCN-022](#tst-scn-022) stops at target generation. They do not compare result hashes across replays or truth digests across policies. Tests of whole runs do so for [two arcs](../../tests/unit/app/test_dwell_runs.cpp) and [three policies](../../tests/unit/app/test_integration.cpp).

The [campaign start test](../../tests/unit/campaign/test_campaign_run.cpp) tagged `[campaign][run][lock]` checks that a second writer cannot create the campaign folder or remove work in progress during resume.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-scn-001"></a>TST-SCN-001 | S0 diagnostics for a byte order mark, date, nonfinite numbers, overflow, duplicate key and conflicting tables | Exact | [test_toml.cpp](../../tests/unit/serial/test_toml.cpp) `[serial][TV-SCN-012]` |
| <a id="tst-scn-002"></a>TST-SCN-002 | Precedence of registry defaults, presets, scenario, cell and command-line assignments | Exact | [test_layers.cpp](../../tests/unit/config/test_layers.cpp) `[config][layers][TV-SCN-003][TST-SCN-002]` |
| <a id="tst-scn-003"></a>TST-SCN-003 | Unknown keys with and without `--allow-unknown-keys`, disallowed waveform settings, permissions and model choices | Exact | [test_validate.cpp](../../tests/unit/config/test_validate.cpp) `[config][validate]` |
| <a id="tst-scn-004"></a>TST-SCN-004 | An invalid dwell limit gives `REJECTED`, no looks, no event file and only the summary header | Exact | [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][status]` |
| <a id="tst-scn-005"></a>TST-SCN-005 | Canonical bytes and $`H_{cfg}`$ for equivalent spellings, adjacent reals and a change of numeric type. [TST-SCN-013](#tst-scn-013) checks $`H_{scn}`$. | Exact | [test_hash.cpp](../../tests/unit/config/test_hash.cpp) `[config][hash][TV-SCN-001][TST-SCN-005]` |
| <a id="tst-scn-006"></a>TST-SCN-006 | Section order, line breaks, repeated output and binary64 values after writing and reading TOML | Exact bytes and bits after zero normalization | [test_files.cpp](../../tests/unit/config/test_files.cpp) `[config][files][writer][TST-SCN-006]` and [test_hash.cpp](../../tests/unit/config/test_hash.cpp) `[config][hash][writer][TV-SCN-002][TST-SCN-006]` |
| <a id="tst-scn-007"></a>TST-SCN-007 | Re-reading `config.resolved.toml` for the arc example, T1, T6 and `scn_load_w2` preserves the seed, both configuration hashes and file bytes without loading presets | Exact | [test_files.cpp](../../tests/unit/config/test_files.cpp) `[config][files][TST-SCN-007]` |
| <a id="tst-scn-008"></a>TST-SCN-008 | Malformed and unsupported versions, plus a key introduced in a simulated newer schema, in a file and on the command line | Exact | [test_validate.cpp](../../tests/unit/config/test_validate.cpp) `[config][validate][TST-SCN-008]` and [test_resolve_rules.cpp](../../tests/unit/config/test_resolve_rules.cpp) `[config][s1][TST-SCN-008]` |
| <a id="tst-scn-009"></a>TST-SCN-009 | Assignment of 63 explicit and group member IDs, the common 50 IDs after a count change and invalid explicit IDs | Exact | [test_ids.cpp](../../tests/unit/config/test_ids.cpp) `[config][ids]` |
| <a id="tst-scn-010"></a>TST-SCN-010 | T1 breakpoint times and acceleration bits, and selected breakpoints of a `TURN` added to a 2 m/s² baseline | Exact | [test_resolver.cpp](../../tests/unit/scenario/test_resolver.cpp) `[scenario]` |
| <a id="tst-scn-011"></a>TST-SCN-011 | Samples in both geometries, redraws for spawn and separation, and identical first eight members for counts 8 and 20 | Relative $`10^{-12}`$ for sampled coordinates and motion. IDs, times, outcomes, selected redrawn values in [TV-SCN-015](#tv-scn-015) and canonical prefix bytes exact. | [test_generator.cpp](../../tests/unit/scenario/test_generator.cpp) `[scenario][tv][TST-SCN-011]` |
| <a id="tst-scn-012"></a>TST-SCN-012 | Spawn in coverage at elevation ≥ 0.5° for `SCN-LOAD-BASE` runs 0–4, and `E-CFG SCN_REDRAW_LIMIT` after 100 failed attempts for an impossible group | Exact counts and comparisons | [test_generator.cpp](../../tests/unit/scenario/test_generator.cpp) `[scenario]` |
| <a id="tst-scn-013"></a>TST-SCN-013 | Re-reading `scenario.resolved.toml` for ten scenarios preserves file bytes, $`H_{scn}`$, initial courses and lateral acceleration channel lengths | Exact | [test_resolver.cpp](../../tests/unit/scenario/test_resolver.cpp) `[scenario]` |
| <a id="tst-scn-014"></a>TST-SCN-014 | Arc expansion and trajectory at 90 and 125 km, including range and bearing extrema | Initial course and times exact. Other expansion values within $`10^{-12}`$ relative error. Range 1 mm before turns and 1 m for later deviations and extrema. Bearing 0.01°. Altitude error below $`10^{-6}`$ m at 90 km. | [test_cue_arc.cpp](../../tests/unit/scenario/test_cue_arc.cpp) `[scenario][tv][TST-SCN-014]` |
| <a id="tst-scn-015"></a>TST-SCN-015 | `PD-LEVEL` bisection, cue ranges, clamping and the S3 conversion to `DECLARED` with its origin | Relative $`10^{-15}`$ for the threshold, $`10^{-12}`$ for the upper endpoint in dB, $`10^{-9}`$ for linear ratios, probability and ranges. Halving count, clamp and labels exact. | [test_cue_arc.cpp](../../tests/unit/scenario/test_cue_arc.cpp) `[scenario][tv]` |
| <a id="tst-scn-016"></a>TST-SCN-016 | First and last violation times, warning text, strict separation tests and the lowest conflicting ID against a pairwise search | Exact times, decisions, text and IDs | [test_minsep.cpp](../../tests/unit/scenario/test_minsep.cpp) `[scenario]` |
| <a id="tst-scn-017"></a>TST-SCN-017 | Errors for individual cross-key and combination faults, some with a test registry, and plug-in message text, path and value | Exact | [test_rule_inputs.cpp](../../tests/unit/config/test_rule_inputs.cpp) `[config][rules]` and [test_plugins.cpp](../../tests/unit/config/test_plugins.cpp) `[config][plugins][TV-SCN-017]` |
| <a id="tst-scn-018"></a>TST-SCN-018 | Recomputed load maxima and first peak times for both load scenarios and the overload example, and the warning threshold at a load of 1 | Exact | [test_load.cpp](../../tests/unit/scenario/test_load.cpp) `[scenario]` |
| <a id="tst-scn-019"></a>TST-SCN-019 | S0–S3 on the scenario files. For five campaigns, file hashes and S0–S2 for every cell, with S3 at the endpoints of each count axis or throughout if there is none. | Exact hashes and counts, no errors | [test_staging_runs.cpp](../../tests/unit/registry/test_staging_runs.cpp) `[registry][staging]` |
| <a id="tst-scn-020"></a>TST-SCN-020 | Target lifetimes, cues and sampled positions against S3 for `SCN-LOAD-BASE`, [arc trajectories](#tst-scn-014) and the [overload maximum](#tst-scn-018) | Exact for load and overload. Arc limits as in [TST-SCN-014](#tst-scn-014). | [test_resolver.cpp](../../tests/unit/scenario/test_resolver.cpp) `[scenario]`, [test_cue_arc.cpp](../../tests/unit/scenario/test_cue_arc.cpp) `[scenario][tv][TST-SCN-014]` and [test_load.cpp](../../tests/unit/scenario/test_load.cpp) `[scenario]` |
| <a id="tst-scn-021"></a>TST-SCN-021 | Grid numbering, assignment order, run IDs and an exclusion on one column of a grouped axis together with arm and weight | Exact | [test_campaign_file.cpp](../../tests/unit/campaign/test_campaign_file.cpp) `[campaign][TST-SCN-021]` |
| <a id="tst-scn-022"></a>TST-SCN-022 | Canonical member records for IDs 65,536–65,585 in `SCN-LOAD-BASE` with counts 50 and 100 | Exact | [test_generator.cpp](../../tests/unit/scenario/test_generator.cpp) `[scenario]` |
| <a id="tst-scn-023"></a>TST-SCN-023 | Stage offsets, `POOLED` extension counts in the manifest and presence of the last added run folder. A separate two-cell campaign compares output bytes and run hashes after resumption. | Exact | [test_campaign_file.cpp](../../tests/unit/campaign/test_campaign_file.cpp) `[campaign][TST-LOG-004]` and [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` |
| <a id="tst-scn-024"></a>TST-SCN-024 | Assignment conflicts, capacity axis, fairness, duplicate cells, pair diagnostics and stopping before execution for an invalid cell | Exact | [test_campaign_rules.cpp](../../tests/unit/campaign/test_campaign_rules.cpp) `[campaign][rules]` |
| <a id="tst-scn-025"></a>TST-SCN-025 | Benchmark label for complete and incomplete preset sets, exclusions and the completed campaign manifest | Exact | [test_campaign_file.cpp](../../tests/unit/campaign/test_campaign_file.cpp) `[campaign]`, [test_campaign_rules.cpp](../../tests/unit/campaign/test_campaign_rules.cpp) `[campaign][rules]` and [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` |
