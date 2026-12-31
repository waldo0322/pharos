<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# Maintaining the registry

Edit the file that owns the value, then update the corresponding tables in `docs/spec/`. Run the commands below from the repository root with Python 3.11 or later. They use only the standard library.

| Owner file | What to edit |
|---|---|
| `registry/<area>.toml` | Item IDs, status, variants and their implementation flags, and parameter declarations including type, unit, default, range, tags and conditions |
| `schemas/structure.toml` | Configuration structure keys |
| `schemas/<file>.schema.toml` | Run log columns, units and minimum logging levels |
| `src/core/records/log_codes.hpp` | Event names, queue classes, sources and logging levels |

## Commands

```text
python -I -B tools/registry/gen.py --tree . --check --only schema
python -I -B tools/registry/verify.py --tree . --only owners
python -I -B tools/registry/check_spec.py --tree .
python -I -B tools/registry/selftest.py --tree .
```

`gen.py` derives `schemas/config.schema.toml` from the registry and `schemas/structure.toml`. With `--check` it writes nothing and reports `DIFFERS` if the committed file needs regeneration. Omit `--check` to regenerate. The generator stages the file beside its destination and checks for concurrent edits before replacement.

`verify.py` independently derives the expected paths and fields of the schema, checks registry evidence and validates deviation numbers. Both tools accept the commands above with or without `--only` and its argument.

| Exit | `gen.py` | `verify.py` | `selftest.py` |
|---|---|---|---|
| 0 | Regenerated or already current | Checks agree | All cases passed |
| 1 | `--check` found a difference | A disagreement | A case failed |
| 2 | Invalid input or output destination | Invalid owner input | Test setup error |
| 3 | Internal error | Internal error | Internal error |

Invalid arguments give exit 2. A missing or unreadable committed schema counts as a disagreement in both schema comparisons.

## What the verifier checks

- Every parameter's first `item` names its containing entry. The entry's `citations`, `adr` and `deviation` fields, when present, are arrays of strings. Each `ACTIVE` entry needs a nonblank citation or a valid decision reference. Every decision identifier has the form `ADR-<digits>`. An `ALG-EXT-` entry may also cite `EXT:<label>` in its README.
- Every deviation number is `PRM-` followed by exactly three digits, for example `PRM-517`. If `registry/deviations.toml` supplies deviation records, the native registry check also rejects a model ID repeated in a record's `models` list. The run manifest lists applicable deviation numbers once each.
- Each variant and each parameter with a default or conditional default needs a scalar `tag`. The tags in increasing strength are `U`, `B`, `A`, `D`, `S` and `P`. When `tags` is present, `tag` must be its weakest member. A parameter with a default and evidence tags needs at least one tag stronger than `B`. This includes defaults in `class_values`.

## Owner fields

- Owner strings rendered in machine cells must be single-line and free of backticks and `<br` in any letter case. This covers parameter and structure keys, type, defaults and conditions, range, length, pattern, layer, `doc`, `item`, `tag` and `tags`, plus structure `used_if`. It also covers strings in `class_values`, variant names and entry `id`, `role`, `result_impact`, `status`, `default_variant`, `used_if` and `layers`. Physical CR or LF is an input error.
- Each `class_values` element requires `class` and `range` and accepts one optional `default`. Its range replaces the parameter range for the class. Without a class default the row reads `None; required`. The class inherits none of the parameter's default, conditional default, required condition or optional flag. Missing required or extra members give exit 2.
- Owner integers must fit signed 64-bit TOML. Both readers accept integer text of any length for diagnosis and report out-of-range values with the file and key (exit 2).

## Editing tables and item sections

`check_spec.py` reads the published Markdown tables and reports disagreements with their sources. It exits with 0 on agreement and 1 on a disagreement or unreadable input.

- In the ten-column parameter tables defined in CH00 §0.7, enclose each key in backticks and separate keys with commas. All keys on the row must agree on Unit, Type, Default, Allowed range and Layer. Registry keys also supply Tag. The check skips `INTERNAL` constants. A key need not have a parameter row. If you add or remove a parameter table, update `EXPECTED_PARAMETER_TABLES` in `check_spec.py`.
- In CH07 a second line in a class-dependent cell gives the `aircraft` value. In CH09 a key containing `<s>` stands for the same field of `vkb`, `wb` and `mwmr`.
- In the CH10 key index, list each active built-in registry setting with a nonempty `files` list exactly once. Check the same five fields as in the parameter tables. Extension parameters belong in their plug-in README.
- In CH12, match each run file's minimum logging level and each numbered column's name and unit to its schema. Match each event's queue class, source and level to the event definitions. The check excludes batch files and the three reserved `PLAN_` events.

## Self-test

`selftest.py` exercises the schema generator, owner verifier and specification checker on temporary copies. It changes individual table cells and rows to check that the specification checker reports each disagreement.

The fixed counts in `PINNED` describe the shipped registrations. The test checks local policies and the committed schema before omitting local entries from its private copy. It treats every `ALG-EXT-` entry except the supplied `ALG-EXT-CLASSFP-v1` as local, whether added by hand or by the policy generator. Keep the counts and case inputs in sync with changes to the supplied registry.

Use `--work <folder>` to choose a parent for the temporary folder. Its parent must lie outside the tree's `registry/`, `schemas/` and `docs/`. Use `--keep` to retain the fixture.

## Common edits

- **Change an owner value.** Regenerate the configuration schema, update the affected tables and run the four checks above.
- **Add an extension.** Declare its parameters under its `ALG-EXT-` entry in `registry/alg.toml`, set `doc = "EXT"` and document them under `EXT:rule` in the plug-in README. Regenerate the schema and verify the owners.
- **Change a log schema.** Update CH12 and regenerate the output guide with `python -I tools/schema/log_schema_tool.py gen --tree .`. Run `python -I tools/schema/log_schema_tool.py check --tree .` and repeat the table check.

## Limits

Avoid editing `registry/` or `schemas/` during generation. A save between the final check and replacement can be overwritten. The table check covers the fields listed above. Review explanations, citations and cross-references separately.

## Build options

`PILOT_REGISTRY_PY=ON` (default) registers all four checks for the registry unit. See [the build instructions](../build/README.md) for interpreter selection and the `-Define` switch.
