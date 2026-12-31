# SPDX-License-Identifier: MIT
"""Compare the published parameter, key index and run log tables with their owners."""
import argparse
from pathlib import Path
import re
import sys

sys.dont_write_bytecode = True
_HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(_HERE), str(_HERE.parent / "schema")]
import docgen as D  # noqa: E402
import reglib as R  # noqa: E402
import log_schema_tool as logs  # noqa: E402

LEVELS = ["File", "Minimum `logging.level`", "One row or file contents", "Section"]
EVENTS = ["Event", "`qclass`", "`source`", "`logging.level`", "When written", "Fields"]
COLUMNS = ["#", "Column", "Unit", "Meaning"]
RESERVED = {"PLAN_REJECT", "PLAN_SUBMIT", "PLAN_UNFIX"}
EXPECTED_PARAMETER_TABLES = 67


def tables(path, headers, key_problems=None):
    """Yield the section, header and numbered rows of each matching Markdown table."""
    lines = path.read_text(encoding="utf-8").splitlines()
    section = ""
    for i, line in enumerate(lines):
        heading = re.match(r"^#+ (\d+\.\d+(?:\.\d+)?)\b", line)
        if heading:
            section = heading[1]
        header = [s.strip() for s in D.raw_cells(line) or []]
        if header not in headers:
            if (key_problems is not None and "Key" in header and i + 1 < len(lines)
                    and re.fullmatch(r"\|(?:\s*:?-+:?\s*\|)+", lines[i + 1].rstrip())):
                key_problems.append("%s:%d: unexpected Key table header %s, expected %s" %
                                    (path.name, i + 1, header, " or ".join(map(str, headers))))
            continue
        rows = []
        for j in range(i + 2, len(lines)):
            if not lines[j].strip():
                break
            cells = [s.strip().replace("\\|", "|") for s in D.raw_cells(lines[j]) or []]
            if len(cells) != len(header):
                raise D.DocError("%s:%d: expected %d cells, found %d" % (path.name, j + 1, len(header), len(cells)))
            rows.append(("%s:%d" % (path.name, j + 1), dict(zip(header, cells))))
        if not rows:
            raise D.DocError("%s:%d: empty table" % (path.name, i + 1))
        yield section, header, rows


def check_parameters(spec, owners, problems):
    missing = D.index_members(owners)
    index_count = param_count = 0
    for path in sorted(spec.glob("*.md")):
        headers = [D.PARAM_HEADER]
        if path.name == "10_scenarios.md":
            headers.append(D.INDEX_HEADER)
        for _, header, rows in tables(path, headers, problems):
            index = header == D.INDEX_HEADER
            if not index:
                param_count += 1
            for where, row in rows:
                if not re.fullmatch(r"`[^`]+`(?:, `[^`]+`)*", row["Key"]):
                    raise D.DocError("%s: invalid Key cell %s" % (where, row["Key"]))
                for name in re.findall(r"`([^`]+)`", row["Key"]):
                    keys = [name]
                    if D.PLACEHOLDER in name and not index:
                        keys = [name.replace(D.PLACEHOLDER, s) for s in ("vkb", "wb", "mwmr")]
                    for key in keys:
                        if index:
                            if key not in missing:
                                problems.append("%s: unexpected or repeated index key %s" % (where, key))
                                continue
                            missing.remove(key)
                            index_count += 1
                        target = D.resolve_key(key, owners)
                        if target is None:
                            if not index and logs.strip_code(row["Layer"]) == "INTERNAL":
                                continue
                            problems.append("%s: unknown key %s" % (where, key))
                            continue
                        for field, expected in D.param_cells(target, index).items():
                            actual = row[field]
                            if field == "Unit" and actual == "-":
                                actual = D.DASH
                            if field == "Default" and actual == "`" + expected + "`":
                                continue
                            if actual != expected:
                                problems.append("%s: %s %s %r, expected %r" % (where, key, field, actual, expected))
    if param_count != EXPECTED_PARAMETER_TABLES:
        problems.append("docs/spec: found %d parameter tables, expected %d. If a chapter adds or removes a table, "
                        "update EXPECTED_PARAMETER_TABLES in check_spec.py." % (param_count, EXPECTED_PARAMETER_TABLES))
    for key in sorted(missing):
        problems.append("10_scenarios.md: missing index key " + key)
    print("%d parameter tables, %d index keys" % (param_count, index_count))


def column_values(row):
    """Expand the column groups of CH12, preserving the order of names and units."""
    names = row["Column"]
    units = row["Unit"].split(", ")
    if names == "`cov_00` to `cov_55`":
        names = logs.cov_names()
        expected = [logs.cov_unit(n) for n in names]
        if units != list(dict.fromkeys(expected)):
            raise D.DocError("covariance units %s, expected m², m²/s, m²/s²" % row["Unit"])
        return names, expected
    if names in ("`wf0` to `wf4`", "`y0_lin` to `y4_lin`"):
        names = [names.split("`")[1].replace("0", str(i)) for i in range(5)]
    else:
        names = [logs.strip_code(n) for n in names.split(", ")]
    return names, units * len(names) if len(units) == 1 else units


def check_logs(tree, spec, problems):
    schemas = logs.load_all(tree)
    events = {e["name"]: e for e in logs.parse_events(tree) if e["name"] not in RESERVED}
    levels = {stem + ".csv": s["meta"]["min_level"] for stem, s in schemas.items()}
    columns = {stem: {i: c for i, c in enumerate(s["columns"], 1)} for stem, s in schemas.items()}
    files = {"12.3.3": "events", "12.4.1": "dwells", "12.4.2": "detections", "12.5.2": "looks",
             "12.5.4": "updates", "12.6.1": "tracks", "12.6.2": "targets", "12.6.3": "truth",
             "12.6.4": "summary", "12.6.5": "eval_events", "12.6.6": "quant", "12.6.7": "grid_err", "12.6.8": "gospa"}
    print("%d run files, %d columns, %d events" % (len(levels), sum(map(len, columns.values())), len(events)))
    for section, header, rows in tables(spec / "12_logs_manifest.md", [LEVELS, EVENTS, COLUMNS]):
        for where, row in rows:
            if header == LEVELS:
                name = logs.strip_code(row["File"])
                if name.endswith(".csv"):
                    expected = levels.pop(name, None)
                    level = logs.strip_code(row[header[1]])
                    if level != expected:
                        problems.append("%s: %s minimum level %s, expected %s" % (where, name, level, expected))
            elif header == EVENTS:
                name = logs.strip_code(row["Event"])
                event = events.pop(name, None)
                if event is None:
                    problems.append("%s: unknown or repeated event %s" % (where, name))
                    continue
                level = "L%d" % event["level"]
                if name == "WARNING":
                    if event["warning_levels"][:1] != [level]:
                        problems.append("%s: WARNING minimum level %s disagrees with the warning classes" % (where, level))
                    level = " or ".join(event["warning_levels"]) + " by code"
                expected = (D.DASH if event["qclass"] == -1 else str(event["qclass"]),
                            "Raising component" if event["any_source"] else event["source"], level)
                actual = tuple(row[h].replace("`", "") for h in header[1:4])
                if actual != expected:
                    problems.append("%s: %s queue class, source and level %s, expected %s" % (where, name, actual, expected))
            elif section in files:
                stem = files[section]
                lo, hi = logs.column_numbers(row["#"])
                names, units = column_values(row)
                if hi - lo + 1 != len(names) or len(names) != len(units):
                    raise D.DocError("%s: column numbers, names and units disagree" % where)
                for i, (name, unit) in enumerate(zip(names, units), lo):
                    col = columns[stem].pop(i, None)
                    if col is None:
                        problems.append("%s: unknown or repeated %s column %d" % (where, stem, i))
                    elif name != col["name"] or not logs.same_unit(unit, col["unit"]):
                        problems.append("%s: %s column %d is %s (%s), expected %s (%s)" %
                                        (where, stem, i, name, unit, col["name"], col["unit"]))
    for kind, missing in [("file levels", levels), ("events", events), *columns.items()]:
        if missing:
            problems.append("12_logs_manifest.md: missing %s: %s" % (kind, ", ".join(map(str, missing))))


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tree", type=Path, required=True, help="repository root")
    tree = ap.parse_args().tree
    spec = tree / "docs" / "spec"
    problems = []
    try:
        check_parameters(spec, R.load_owners(tree), problems)
        check_logs(tree, spec, problems)
    except (R.InputError, logs.SchemaError, OSError, ValueError) as e:
        problems.append(str(e))
    for problem in problems:
        print("DIFF", problem)
    print("%d disagreements" % len(problems))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
