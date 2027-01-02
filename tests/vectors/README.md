<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# tests/vectors: test-vector files

One file per test vector, `tests/vectors/<TV ID>.toml`. [CH14 14.1.6](../../docs/spec/14_verification_validation.md#1416-test-vector-file-format)
gives the format and the comparison rules. Bulky arrays and other data a TV reads go to `tests/vectors/data/` and are
listed in the TV's `[[data]]` table. This file covers the handling of the files and the conventions that the
specification leaves open. The Python tools in `tools/vv/tvlib.py` write and validate the files and compute
their freeze hashes. The C++ loader, comparison and binding type are in `tests/harness/tv/`.

## Current coverage

`tests/vectors/TV-*.toml` contains 67 files. These include 16 CH03 execution files and 21 CH04 geometry files. The directory also contains four CH02 files, 15 CH10 files, ten CH12 files and one CH14 file. The emitted IDs for each chapter are listed below. The release command `pharos.exe --verify vectors` reports `rows=67 pass=62 fail=0 not_run=5 skip=0`. TV-ARC-005, TV-EXE-005, TV-SCN-009, TV-SCN-017 and TV-VV-001 run in test executables.

`tests/unit/tv/test_tv_vectors.cpp` compares vector files with bindings. A chapter can also cite a C++ test that needs no vector file.

TV-LOG-003, TV-LOG-004 and TV-LOG-006 to TV-LOG-011 test file formats with synthetic rows, manifests, folder names and model cards. Their values need not describe a single consistent run.

The `BLAIR-CAL` default conversion comparison runs in `tests/unit/radar/test_monopulse_cal.cpp`. Its 80 reference conversions at eight pointings are in `tests/unit/radar/tv_rad_cal_data.hpp`, with `tools/python/ch06/mono_cal_ref.py` as the independent reference. CH06 §6.15.1 records the tolerances. These cases have no TV identifier, TOML vector or harness binding and do not enter the coverage counts above.

For the calculation behind CH06’s pattern, angular-error and detected-sample comparisons, run `tools/python/ch06/monopulse_reference.py` and `tools/python/ch06/monopulse_mc.py`. Both print their results. Neither contributes a file or a binding to the vector inventory.

## Standard scenario regressions

`tests/unit/app/test_run_assembly.cpp` checks run index 0 for `scn_blair_t1`, `scn_arc_single` and `scn_load_base` with both the calibrated default and explicit `BLAIR-SIGNAL`. The test pins the first 16 hexadecimal digits of all six result hashes. Explicit `BLAIR-SIGNAL` pins the result hashes of the signal-model conversion. [CH14 14.7.1](../../docs/spec/14_verification_validation.md#1471-golden-set) describes golden folders, which hold five stream digests and the full result hash. This tree holds none. The scenario regression runs and the 67 vector files have separate coverage counts.

## Who writes the files

- Generate each file with its chapter's `tools/python/<chapter>/tv_emit.py`. The emitter runs or imports the
  reference scripts in the same directory and formats their output with `tvlib`. For rounded output, the emitter
  calls the reference functions to retain the full binary64 values.
- The scripts supply the inputs, including literal cases and files from the repository. Regeneration is independent
  of the chapter text. The emitter records expectations derived directly from rules, such as domain errors.
- `meta.generator.script` is the spec-named generator; `meta.generator.env` holds `python` and, only when the script
  or a sibling module it imports uses them, `numpy`, `scipy`, `mpmath` (versions of the running interpreter; the
  emitter warns when they differ from CH14 14.1.6: Python 3.12.7, NumPy 1.26.4, SciPy 1.13.1, mpmath 1.3.0).

Run `python -I -B tools/vv/tvlib.py check` to validate the committed files (REQ-VV-001).
Run `python -I -B tools/vv/tvlib.py freeze` to print their freeze hashes (CH14 14.1.4).

Run the emitters from the repository root with the Python environment of CH14 14.1.6.

```text
python -I tools/python/ch02/tv_emit.py  # TV-ARC-001, 002, 003, 005
python -I tools/python/ch03/tv_emit.py  # TV-EXE-001 .. 016
python -I tools/python/ch04/tv_emit.py  # TV-GEO-001 .. 015, 017, 018, 020 .. 023
python -I tools/python/ch10/tv_emit.py  # TV-SCN-001 .. 006, 008 .. 012, 015 .. 018
python -I tools/python/ch12/tv_emit.py  # TV-LOG-001 .. 004, 006 .. 011
python -I tools/python/ch14/tv_emit.py  # TV-VV-001
```

`python -I -B tools/vv/test_tvlib.py` checks case counts and field names for selected vectors from each emitter and tests time rounding and `--only` selection.

Generators run with `python -I -X utf8` from `out/tools/<chapter>/<script>.<sha256[:16]>/`, which caches their
output by script hash. With `--only TV-EXE-008,TV-EXE-009`, the CH03 emitter writes only the two named vectors,
even when other vectors share the calculation. Generators whose `main()` writes next to the
script (`tv_cfg.py`, `tv_validate.py`, `tv_arc.py`) or whose import reads `sys.argv` (`tv_arc_set2.py`) are imported
with their output discarded and without arguments, never run, so that the tree stays unchanged. TVs whose
expectations the chapter defines by rule (TV-SCN-016, 017, 018) name the chapter's `tv_emit.py` as their generator
(CH14 14.1.6).

## Values

| Kind | TOML form |
|---|---|
| real | TOML float with 17 significant digits (`format(x, ".17g")`, `.0` added if the text has neither a decimal point nor an exponent) |
| real that must match bit for bit | the real under `<key>` plus `<key>_hex`: Python `float.hex()` text (`0x1.47d55057a87b8p-2`, `-0x0.0p+0`, `0x0.0000000000001p-1022`). Present exactly when the key's tolerance mode is `EXACT` or `ULP` and the value holds reals; an array of reals gets an array of texts. The loader checks that both give the same bits |
| uint64 field (keys, hashes, bit patterns) | always the string `"0x"` + 16 lower-case hex digits, whatever the value |
| other integers | TOML integer (int64) |
| text, tokens, hashes | TOML string; enumerations as their spec tokens. A byte string (an encoded record) is its lower-case hex text. A U+FEFF inside a text input is written as the escape `\uFEFF` |
| vector, matrix | array; matrix = array of rows |
| typed cell (a CSV row cell, TV-LOG-004, TV-LOG-009) | the TOML value of its type (integer, real, boolean, token string); the empty inline table `{}` is an absent value (empty cell) |
| JSON or TOML document as input | A TOML string holds the exact text, including any CRLF line endings and escapes the case needs. For a longer document such as a sample manifest, the chapter links to the `[[data]]` file. |
| edit of a JSON document | array of `{op, path, json}`: `op` = `set`, `erase` or `append`, `path` a JSON Pointer without `~` escapes, `json` the JSON text of the value (absent for `erase`) |

## Keys

- `case.input` and `case.expected` keys are the chapter's parameter key when the input is a configuration value,
  else the spec symbol in snake_case with the unit suffix of 00 0.8 (`_m`, `_s`, `_us`, `_deg`, `_rad`, `_mps`,
  `_perm`). The key list of every TV is in the docstring of its chapter's `tv_emit.py`.
- `<key>_hex` is reserved for the hex twin. Expected keys never use the tolerance field names
  `mode`, `abs`, `rel`, `ulp`, `basis`.
- A TV with several forms of case has an input `op` naming the form (for example `op = "derive"` / `"mix64"`).
- An expected domain error is the expected key `error` holding the rule token (`GEO_ECEF_CORE`).
- The binding must read every input key and produce exactly the expected key set; an unread input or a missing or
  extra actual key fails the case. An optional output is switched by an input flag of the case (for example
  `north_south`, `stages`, `probe`), never by looking at the expected keys.
- A binding may read product files of the tree that the code under test reads in a run (`schemas/`, `presets/`)
  through `TvFile::repo_file`; an expected value never comes from such a file.
- The emitter records rule-derived expectations such as TV-SCN-012 rule tokens and TV-LOG-006 schema verdicts.
  Multisets of messages are written in byte order.
- In TV-SCN-002 row 12, the emitter supplies the exact integer from `std::to_chars` for the C++ and resolved
  TOML forms. The `tv_cfg.py` formatter pads the shortest digits with zeros for that input.

## Tolerance

- `case.tolerance` is one table `{mode, abs, rel, ulp, basis}` when it has a string `mode`, otherwise a table of such
  tables keyed by expected key; every expected key is covered. `basis` is required (Algorithm 14.1 line 2).
- `EXACT`: integers, strings, booleans equal; reals d_ulp = 0 (EQ-14-002, so +0 equals -0). `ULP`: d_ulp <= `ulp`.
  `TOL`: EQ-14-001 element by element (integers compared as reals). A real never equals an integer.
- `STAT` outputs are not judged by this comparison. `--verify vectors` counts them in the detail of a `PASS` row, and
  the test program warns.

## Files and names

- File names keep the TV ID's case (`TV-EXE-001.toml`). UTF-8 without BOM, LF line ends.
- Data files: `tests/vectors/data/<tv_id_lower>_<name>.json` (JSON with shortest round-trip reals, LF) or `.csv`,
  unless the spec names the file. `[[data]]` elements in byte order of `path`, with the file's SHA-256.
- The freeze hash of a file is SHA-256 of JCS(J({"cases": [...], "data": [{path, sha256}...]})) (CH14 14.1.4);
  `tvlib.freeze_hash` and `sim::test::tv::freeze_hash` give the same value.

## Tests

- `pu_tv_pipeline_tests` has one test case per engine or ordinary test binding, named by the TV ID and tagged
  `[TV][<family>][engine|tests]`; each `[[case]]` is a section named by `case.name`; each expected key is one check.
  `--verify vectors` runs the `engine` bindings. Bindings marked `tests` require the test executable.
- A binding whose runner is the [hook build](../../docs/spec/14_verification_validation.md#1412-test-levels) (`Runner::kTestHooks`) reads a seam that only the
  `PHAROS_TEST_HOOKS` libraries have: `TV-SCN-009` observes the candidates of the scenario generator through
  `pu_scenario_th`. `pu_tv_pipeline_th_tests` runs these bindings (tag `[TV][<family>][hooks]`); in
  `pu_tv_pipeline_tests` and `pharos.exe` the entry has no evaluation function, and `--verify vectors` reports the
  vector `NOT-RUN`.
- Every TV file requires a binding and every binding requires a file.
- Run one TV: `pu_tv_pipeline_tests TV-GEO-004`; one case: add `-c "<case name>"`; all engine and ordinary test bindings: `pu_tv_pipeline_tests "[TV]"`. Run the S3 candidate checks with `pu_tv_pipeline_th_tests TV-SCN-009`.

## Campaign fixtures

CH14 14.5.12 defines the paired comparisons. The parallel GC-3 campaign in
`tests/campaigns/gate_confirm_gc3_par.toml` uses `tests/scenarios/scn_gate_pair_par.toml`.
The crossing campaign `tests/campaigns/gate_confirm_gc3_cross.toml` uses `tests/scenarios/scn_gate_pair_cross.toml`.
`tools/exp/gate_confirm.py checklist` reads the per-run target outcomes and evaluation events.

The conversion fixtures are `tests/campaigns/mono_cmp_e2.toml`, `mono_cmp_e3.toml`,
`mono_cmp_e4_w0.toml`, `mono_cmp_e4_w1.toml`, `mono_cmp_e6_w0.toml`, `mono_cmp_e6_w1.toml`
and `mono_cmp_e9.toml`. Pass their common campaign output root to `tools/exp/mono_compare.py`
with `--out DIR` to write the E2, E3, E4, E6 and E9 tables.

## Adding a TV

1. Put the generator the chapter names into `tools/python/<chapter>/` if it is not there.
2. Add the TV to the chapter's `tv_emit.py` (list the input and expected keys in its docstring) and run it.
3. Add a binding to the `tests/harness/bindings/bind_*.cpp` table of its family and answering unit
   (`bindings.hpp` names them) and run the tests. The TV file is written before the binding and the binding is coded
   against it.
