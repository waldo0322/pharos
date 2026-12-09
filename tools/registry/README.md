<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# Maintaining the registry

Edit the file that owns the value. Run the commands below from the repository root with Python 3.11 or later. They use only the standard library. Public checkouts support schema generation and owner checks. Table generation, full document verification and the self-test require the complete maintainer specification, identified by the flat file `docs/B_glossary.md`.

| Owner file | What to edit |
|---|---|
| `registry/<area>.toml` | Item IDs, status, variants and their implementation flags, and parameter declarations including type, unit, default, range, tags and conditions |
| `schemas/structure.toml` | Configuration structure keys |
| `schemas/manifest.schema.json`, `schemas/campaign_manifest.schema.json` | Run and campaign manifest formats. Copy each changed schema into the corresponding CH12 JSON block byte for byte. |

`gen.py` derives `schemas/config.schema.toml` from the owners. With the complete maintainer specification, it also generates the machine cells of marked tables in the flat chapter files. Chapter authors place parameter rows and write their explanations.

## Commands

```text
python -I -B tools/registry/gen.py --tree . --check --only schema
python -I -B tools/registry/verify.py --tree . --only owners
python -I -B tools/registry/verify.py --tree . --release --only owners
```

All three tools require `--tree <root>`. Use `-h` or `--help` for usage. With `--check`, `gen.py` writes nothing and prints `DIFFERS` for each file that would change. Omit `--check` to regenerate. Use `--only schema` for the configuration schema or `--only docs` for the maintainer tables. Use `--prune` for an obsolete index or item row whose prose or note you intend to discard.

`gen.py` stages changed outputs beside their destinations. It compares their bytes with the first read when staging and again immediately before replacement. It refuses read-only outputs and checks each path within the tree for symbolic links and junctions before staging. Replacing a hard-linked file preserves the bytes at its other names. The generator prints `wrote <path>` for each replacement. A second identical run is silent.

`verify.py` runs all checks by default with the complete maintainer specification. `--only owners` checks owner field shapes and runs checks 4, 13, 16 and 17 without reading documents. `--release` requires an empty document exclusion list, even with `--only owners`. Every check is fatal. Output includes `DIFF` for disagreements, `STRUCTURE` for input or structure errors, `NOTE` for scope information, then counts and the result.

| Exit | `gen.py` | `verify.py` | `selftest.py` |
|---|---|---|---|
| 0 | Regeneration succeeded or `--check` found identical output | Checks agree | All cases passed |
| 1 | `--check` found a difference, including a missing or unreadable generated schema | A disagreement, including a missing or unreadable committed schema, an invalid ADR or deviation identifier, a nonprintable ParamDecl payload, failed evidence or a nonempty release exclusion list | A case failed |
| 2 | Invalid owner input, table structure or output destination | Invalid owner input or document structure, including malformed citation, decision or deviation arrays, missing registry markers or a misplaced schema or ParamDecl block | Test setup error |
| 3 | Internal error | Internal error | Internal error |

Invalid command-line arguments also give exit 2.

A committed `schemas/config.schema.toml` is unreadable as generated output if its bytes are invalid UTF-8 or TOML, or `element` is not an array of tables with string paths. Both comparisons report exit 1. In a full verification, a deviation string outside `PRM-<digits>` is also exit 1. Owner-only verification checks the array shape and skips the deviation lookup.

## What the verifier checks

1. MDL, ALG and INF identifiers in the English documents resolve to registry entries, except extension IDs and references inside `tv-input`, `tv-output` or `fixture` fences.
2. Each documented entry has exactly one defining heading in its chapter.
3. Item rows, variant marks, `used_if` rows and both count tables in `registry_index.md` agree with the owners.
4. The derived configuration schema has the expected paths and every element field agrees with its owner.
5. Managed parameter keys exist in the owners, each documented owner key has a row in its chapter, and the key index lists the public registry parameters with a nonempty `files` list. Extension parameters are excluded from the document index.
6. Unit, Type, Default, Allowed range, Tag and Layer agree with their owners wherever those cells are generated.
7. Each of the two CH12 manifest-schema sections contains exactly one `json` block. Its bytes match the corresponding schema file.
8. Not used.
9. The Role, Result impact and Status declaration and each declared default variant in an item section match the entry. A variant table may follow `Variants:` after blank lines within the section. A negation (`not`, `no`, `never`, or `n't`) between a name and `default` makes the declaration disagree.
10. Each pinned CH10 §10.1.6a key occurs in exactly one condition row. The row states every owner `default`, `default_if`, `required_if`, and `optional = true`. A denied field must be absent. Assignments accept TOML spacing, including `optional=true`. The `used_if` rows match the owners, including the collective `ACTIVE ALG items` row when a built-in ALG is ACTIVE.
11. CH08 has one definition line beginning with `**TV-RRM-031`. Both ParamDecl tables occur after that line and before the next heading or `**TV-` definition. Their keys are pinned and their payload cells match CH08 §8.6.4 in printable ASCII (U+0020–U+007E). A difference identifies the key and field.
12. Every defining Meaning cell for a key with per-value classes identifies each non-`STANDARD` value and its class. The value and its class word occur in the same clause with no intervening negation. Parentheses and the periods in `e.g.` and `i.e.` do not end a clause.
13. A parameter or variant with `tags` has the weakest listed tag as its scalar `tag`.
14. Chapter overview rows agree with the owner on Role, Result impact, Status and Default variant wherever those columns appear. Across the overview tables, each chapter lists each in-scope, non-extension entry of that chapter exactly once.
15. References in `equations`, `numeric`, `validation.tv`, `validation.tst` and `adr` resolve in the maintainer specification. EQ, TV, TST and REQ identifiers occur outside HTML comments. Each ADR starts a heading in appendix D. Each `deviation` entry has a PRM definition in appendix E. An extension can also define its `TST-ALG-9xx` in its registration test. Its `EXT:<label>` decision labels refer to its own README. Code paths and other arrays are outside the lookup.
16. Each `ACTIVE` entry has a nonblank citation or a valid decision reference. Every `adr` element must be `ADR-<digits>`, or `EXT:<label>` for an `ALG-EXT-` entry. A malformed element is a disagreement at any status. The run manifest writer also checks label ownership after schema validation. An `EXT:<label>` on any other ID gives `ABORT_IO` with `MANIFEST_SCHEMA` at the offending array element (CH12 §12.7.6).
17. A registry parameter with a default and evidence tags has at least one tag beyond `U` and `B`.

## Owner fields

- A parameter's `item[0]` names its containing entry. When present, an entry's `citations`, `adr` and `deviation` are arrays of strings. Each documented entry's `deviation` element must match `PRM-<digits>`. Start a defining heading with the identifier or use it as the whole first cell of a table row in `docs/E_source_deviations.md`. The cell may use backticks.
- Owner strings rendered in machine cells must be single-line and free of backticks and `<br` in any letter case. This covers parameter and structure keys, type, defaults and conditions, range, length, pattern, layer, `doc`, `item`, `tag` and `tags`, plus structure `used_if`. It also covers strings in `class_values`, variant names and entry `id`, `role`, `result_impact`, `status`, `default_variant`, `used_if` and `layers`. Physical CR or LF is an input error.
- Every variant and every parameter with `default` or `default_if` needs a scalar `tag` from `U`, `B`, `A`, `D`, `S`, `P`, in increasing strength. A missing required tag or a scalar outside this vocabulary is exit 2. `tags`, when present, is an array of strings. Check 13 compares its vocabulary and weakest tag. Check 17 uses `tags` if present, otherwise `tag`, for parameter defaults, conditional defaults and defaults in `class_values`.
- Each `class_values` element requires `class` and `range` and accepts one optional `default`. Its range replaces the parameter range for the class. Without a class default the row reads `None; required`. The class inherits none of the parameter's default, conditional default, required condition or optional flag. Missing required or extra members give exit 2.
- Owner integers must fit signed 64-bit TOML. Both readers accept integer text of any length for diagnosis and report out-of-range values with the file and key (exit 2).

## Editing tables and item sections

Put `<!-- registry:<kind> -->` on its own line, then exactly one blank line, then the header. Inside a block quote, prefix the marker and table lines with `> ` and use a bare `>` for the blank line. In marked and allow-listed tables, start and end every row with a pipe. Keep rows together and leave a blank line before any following text. Text directly below a row is a structure error. A parameter row's Key cell contains only backticked keys separated by commas. A `params` or `used-if` header needs at least one row (exit 2). Missing rows in a generated index, item or count table are differences (exit 1 in `--check`). After the blank line, a new table may begin. Otherwise a first text line starting or ending with a pipe, or containing two or more unescaped pipes, is a detached row (exit 2). An interior single pipe is allowed.

| Kind | What the generator maintains |
|---|---|
| `params` | Unit, Type, Default, Allowed range and Layer for owner keys, plus Tag for registry parameters. The generator recognizes the ten-column parameter header and adds the marker if needed. |
| `key-index` | CH10 §10.2.7 row membership and Type, Unit, Default, Allowed range, Item, Definition and Layer |
| `items <domain>` | Item rows, Role, Result impact, Status, Default variant and Other variants / enums, plus Layer for ALG. Domains are INF, GEO, TGT, RAD, TRK, RRM, PLN, EVL, SCN, VV and ALG. |
| `used-if` | The `used_if` cell in each row |
| `counts status`, `counts class` | Both count tables in full |

Edit the owner to change a machine cell. The first `<br>`, `<br/>` or `<br />` in any letter case starts a note. The generator preserves that tag and all following bytes. When a key gains visible class-specific defaults, `--check` reports a plain key-index Default cell as a difference. Full verification reports exit 2 if that cell still lacks per-class fragments.

Each item section must have exactly one Role / Result impact / Status declaration line. The section ends at the next entry heading or heading of equal or higher level. It may have multiple Variants declarations. In a defining Meaning cell, put each non-`STANDARD` value in backticks, followed by its class word (`experimental` or `validation`) in the same clause. Keep other backticked text out of the space between the value and its class word.

For example, `registry/rad.toml` declares `BLAIR-CAL` as the standard default and `BLAIR-SIGNAL` as a supported standard alternative. In the maintainer specification, the generator owns the variant names, class marks and counts in `docs/registry_index.md`. The text after `<br>` describes the calibrated variant and points to ADR-9029. An entry-level decision or approximation applies to every variant on the model card. CH06's open item 13 records the missing variant-specific metadata. CH06 §6.15.1 lists the calibrated conversion tests.
The selected variant and class are recorded independently of those shared fields. The registry entry lists PRM-627. The current tree lacks `registry/deviations.toml`, so the manifest’s `deviations_run` is empty even for the calibrated default (CH12 §12.7.2).

## Self-test

`selftest.py` runs both tools on temporary copies of the owners, schemas and full maintainer specification. It creates its work folder under the system temporary directory or under `--work <folder>`. Either parent must be outside the tree's `registry/`, `schemas/` and `docs/`. Another drive is allowed. The folder is removed on exit unless you pass `--keep`.

A run takes a few minutes. The suite has 1337 checks. On the recorded system it reported `1337 checks, 0 failed` and one `SKIP` for the other-drive case. A skipped case is outside the check total. Case names start with the rule area. If the description already begins with that area, it stands alone. Otherwise the name prefixes the description with the area and `: `, as in `condition table: optional flag of a condition row`. The row-set check rebuilds shortened key-index, item and count tables and compares their complete row sets. Some cases require a separate diagnostic for each affected field. The committed-schema cases check the exit and reason in full and owner/schema-only modes.

## Common edits

- **Change an owner value.** Regenerate, compare with `--check` and run the verifier. Update affected counts and case inputs in `tools/registry/selftest.py`, then run the self-test. Its `PINNED` table records the expected counts. `OWNER_FORMS` selects the counts that also apply in owner-only mode.
- **Add a parameter.** Declare it in the area file, or in `schemas/structure.toml` for a structure key. For a public parameter, add its row to a parameter table in the chapter named by `doc`. An externally defined extension uses `doc = "EXT"` and documents the parameter in its plug-in `README.md`. For a shared row, all keys must render the same machine cells. Regenerate and verify. Public registry parameters with a nonempty `files` list also appear in the key index.
- **Add an extension.** Add the `ALG-EXT-` entry and its parameters to `registry/alg.toml` in your copy. Give an ACTIVE entry a citation or decision record. Regenerate and verify. Extension parameters enter the schema and the owner checks. Public index rows and document counts exclude extensions. Check 15 still resolves their references and deviation identifiers.
- **Change a condition or ParamDecl table.** CH10 §10.1.6a explains exactly the in-scope keys in `COND_TABLE_KEYS` in `tools/registry/verify.py`. A short name after the first key in a row replaces the last part of that key's path. Compare `default`, `default_if`, `required_if` and `optional` for every key. When adding or removing keys, edit the set in the same change. For either TV-RRM-031 table, edit its key set in `PARAMDECL_TABLES` in the same file. The self-test pins 14 condition rows covering 25 pinned keys and 8 ParamDecl rows.
- **Add a table that names owner keys or IDs.** Use the managed marker where applicable. If an unmarked row's first cell contains only names and separators and includes an owner key or non-extension registry ID, allow that (file, header) pair in `UNMANAGED_TABLES` in both `tools/registry/docgen.py` and `tools/registry/verify.py`. The lists contain 29 pairs. Chapter edits may also affect the pins for Role lines (93), overview tables and rows (10 and 54), and defining rows read for per-value classes (22).

`tools/registry/doc_scope.toml` lists owner `items`, `keys` and `classes` omitted from English tables and defining headings. Every listed name must exist in an owner. A missing file means all three lists are empty. A nonempty list produces a `NOTE` on full verification and fails `--release`. In an unmarked, unmanaged table the verifier looks for excluded names in every cell.

## Limits

Run the generator while you have sole write access to `registry/`, `schemas/` and `docs/`. Another save between the final reread and replacement, or between replacement and rollback, can be overwritten. The generator checks output paths before staging and cannot hold directory identity across replacement. Restoration is best effort. If it fails, some outputs can remain new while others remain old, and a temporary restore file can remain beside its destination.

The prose checks recognize the documented forms. A deliberately misleading sentence can pass them. Overview cells are compared literally, so `**ACTIVE**` differs from `ACTIVE`. The native build-time registry check validates default types, `card`, `since`, and each registry file's `[meta]` table.

## Build options

For the registry unit, `PILOT_REGISTRY_PY=ON` (default) enables the schema comparison and owner verification. `PILOT_REGISTRY_DOCS=ON` (default OFF) adds the document comparison, full verification and self-test. It requires `PILOT_REGISTRY_PY=ON` and the complete maintainer specification. The three additional registry checks are registered in `cmake/units/registry.cmake`. These checks leave the source tree untouched. See [the build instructions](../build/README.md) for interpreter selection and the `-Define` switch.
