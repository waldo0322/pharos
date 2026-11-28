# SPDX-License-Identifier: MIT
"""Log CSV schema tool (CH12 12.2.5, REQ-LOG-009).

The thirteen files schemas/<name>.schema.toml (the CSV logs of CH12 12.3 - 12.6) are the normative source of the
column tables (CH12 12.2.5). This tool

  gen          reads them, checks their format and writes the generated C++ table of sim_core:
                 src/core/records/log_schema_table.cpp   column specs, enum tokens, header rows, schema versions
                 src/core/records/log_columns.hpp        one typed column handle per column (cols::<file>::<column>)
  check        does the same and compares with the files on disk; writes nothing
  Both also generate or check src/log/output_guide_data.inc from the CSV schemas
  and the supplementary payload and campaign definitions in output_guide.toml.
  check-spec   compares the schema files and the hand-written code tables with the chapters (TST-LOG-009):
                 - the column tables (number, name, order, type, unit, frame, nullable) of CH12 12.3.3 - 12.6.8;
                   meta.min_level against the CH12 12.1.2 file table;
                 - src/core/records/log_codes.hpp: the events of CH12 12.3.2 (name, queue class, source, minimum
                   level), the summary.csv metric rows and count rows of CH12 12.6.4; with --ch02, the warning
                   classes recorded in events (CH02 2.4b.2: name, order, events level)

Usage (paths are arguments; run from any folder):
  python -I log_schema_tool.py gen --tree <repository root>
  python -I log_schema_tool.py check --tree <repository root>
  python -I log_schema_tool.py check-spec --tree <repository root> [--ch12 <12_logs_manifest.md>]
                                          [--ch02 <02_system_architecture.md>]
The chapters of check-spec are docs/12_logs_manifest.md of the tree unless --ch12 names another file; the CH02
warning-class check runs only with --ch02.
Exit code 0 on success, 1 on a format error, a difference or a disagreement with the chapters.
"""
import argparse
import os
import re
import sys
import tomllib

sys.dont_write_bytecode = True

# The thirteen schema files in ascending byte order of the file name (CH12 12.2.5). Each carries the FileId constant
# of core/services.hpp with its name; the generated table is looked up by that value, not by position.
FILES = ["detections", "dwells", "eval_events", "events", "gospa", "grid_err", "looks", "quant", "summary", "targets",
         "tracks", "truth", "updates"]
FILE_ID_NAME = {
    "detections": "kDetections", "dwells": "kDwells", "eval_events": "kEvalEvents", "events": "kEvents",
    "gospa": "kGospa", "grid_err": "kGridErr", "looks": "kLooks", "quant": "kQuant", "summary": "kSummary",
    "targets": "kTargets", "tracks": "kTracks", "truth": "kTruth", "updates": "kUpdates"}
SCALAR_TYPES = {"int64", "uint64", "float64", "bool", "string"}
FRAMES = {"ECEF", "ENU", "BE", "FACE", "UV", "-"}
LEVELS = {"L0", "L1", "L2", "L3"}
NAME_RE = re.compile(r"^[a-z][a-z0-9_]*$")
TOKEN_RE = re.compile(r"^[A-Za-z0-9_.:+-]+$")
VERSION_RE = re.compile(r"^[0-9]+\.[0-9]+$")
CXX_KEYWORDS = {"class", "default", "delete", "new", "this", "union", "register", "template", "typename", "operator",
                "private", "public", "protected", "friend", "virtual", "explicit", "export", "static", "const",
                "volatile", "signed", "unsigned", "auto", "case", "char", "do", "double", "else", "enum", "extern",
                "float", "for", "goto", "if", "int", "long", "return", "short", "sizeof", "struct", "switch",
                "typedef", "void", "while", "break", "continue", "bool", "true", "false", "try", "catch", "throw",
                "namespace", "using", "inline", "mutable", "asm", "and", "or", "not", "xor", "bitand", "bitor",
                "compl", "concept", "requires"}
CXX_TYPE = {"int64": "I64", "uint64": "U64", "float64": "F64", "bool": "Bool", "string": "Str", "enum": "Enum"}
COLTYPE = {"int64": "INT64", "uint64": "UINT64", "float64": "FLOAT64", "bool": "BOOL", "string": "STRING",
           "enum": "ENUM"}


class SchemaError(Exception):
    pass


# ----------------------------------------------------------------------------------------------------------------
# schema files

def parse_type(text):
    """'int64' -> ('int64', []); 'enum{A, B}' -> ('enum', ['A', 'B'])."""
    if text in SCALAR_TYPES:
        return text, []
    m = re.fullmatch(r"enum\{(.*)\}", text)
    if not m:
        raise SchemaError("unknown type " + repr(text))
    tokens = [t.strip() for t in m.group(1).split(",")]
    for t in tokens:
        if not TOKEN_RE.match(t):
            raise SchemaError("enum token " + repr(t) + " breaks the CH12 12.2.1 string rule")
    if len(set(tokens)) != len(tokens):
        raise SchemaError("duplicate enum token in " + repr(text))
    return "enum", tokens


def load_schema(path, stem):
    with open(path, "rb") as f:
        data = tomllib.load(f)
    meta = data.get("meta")
    if not isinstance(meta, dict):
        raise SchemaError(path + ": no [meta] table")
    for key in ("format_version", "file", "schema", "version", "row", "order", "min_level"):
        if not isinstance(meta.get(key), str):
            raise SchemaError(path + ": meta." + key + " missing or not a string")
    if meta["format_version"] != "1.0":
        raise SchemaError(path + ": format_version must be 1.0")
    if meta["schema"] != stem or meta["file"] != stem + ".csv":
        raise SchemaError(path + ": meta.file / meta.schema do not match the file name")
    if not VERSION_RE.match(meta["version"]):
        raise SchemaError(path + ": meta.version is not MAJOR.MINOR")
    if meta["min_level"] not in LEVELS:
        raise SchemaError(path + ": meta.min_level must be one of L0 - L3")
    cols = data.get("column")
    if not isinstance(cols, list) or not cols:
        raise SchemaError(path + ": no [[column]] entries")
    out = []
    seen = set()
    for i, c in enumerate(cols, start=1):
        where = "%s: column %d" % (path, i)
        for key in ("name", "type", "unit", "frame", "since", "glossary", "desc"):
            if not isinstance(c.get(key), str):
                raise SchemaError(where + ": " + key + " missing or not a string")
        if not isinstance(c.get("nullable"), bool):
            raise SchemaError(where + ": nullable missing or not a boolean")
        extra = set(c) - {"name", "type", "unit", "frame", "nullable", "since", "glossary", "desc"}
        if extra:
            raise SchemaError(where + ": unknown keys " + ", ".join(sorted(extra)))
        if not NAME_RE.match(c["name"]):
            raise SchemaError(where + ": name " + repr(c["name"]) + " breaks ^[a-z][a-z0-9_]*$")
        if c["name"] in seen:
            raise SchemaError(where + ": duplicate column name " + c["name"])
        seen.add(c["name"])
        if c["frame"] not in FRAMES:
            raise SchemaError(where + ": frame " + repr(c["frame"]))
        if not VERSION_RE.match(c["since"]):
            raise SchemaError(where + ": since is not MAJOR.MINOR")
        if not c["unit"].strip() or not c["desc"].strip():
            raise SchemaError(where + ": empty unit or description (use '-' for no physical unit)")
        kind, tokens = parse_type(c["type"])
        out.append({"name": c["name"], "kind": kind, "tokens": tokens, "type": c["type"], "unit": c["unit"],
                    "frame": c["frame"], "nullable": c["nullable"], "desc": c["desc"]})
    if out[0]["name"] != "run" or out[0]["kind"] != "int64" or out[0]["nullable"]:
        raise SchemaError(path + ": column 1 must be run, int64, not nullable")
    return {"meta": meta, "columns": out}


def load_all(tree):
    schemas = {}
    for stem in FILES:
        path = os.path.join(tree, "schemas", stem + ".schema.toml")
        schemas[stem] = load_schema(path, stem)
    return schemas


# ----------------------------------------------------------------------------------------------------------------
# generated C++

HEADER_NOTE = "// generated by tools/schema/log_schema_tool.py from schemas/<file>.schema.toml; do not edit\n"


def camel(stem):
    return "".join(p[:1].upper() + p[1:] for p in stem.split("_"))


def cxx_name(name):
    return name + "_" if name in CXX_KEYWORDS else name


def quote(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'


def wrap(items, indent, width=116):
    """Items joined by ", " into lines of at most `width` characters, each line starting with `indent`."""
    out = []
    cur = ""
    for it in items:
        piece = it if not cur else ", " + it
        if cur and len(indent) + len(cur) + len(piece) + 1 > width:
            out.append(indent + cur + ",")
            cur = it
        else:
            cur += piece
    out.append(indent + cur)
    return out


def gen_table(schemas):
    lines = ["// SPDX-License-Identifier: MIT",
             "// src/core/records/log_schema_table.cpp (sim_core). The column tables of the CSV log schemas",
             "// (CH12 12.2.5).",
             HEADER_NOTE.rstrip("\n"),
             "#include \"core/records/log_schema.hpp\"",
             "",
             "#include <array>",
             "#include <cstdint>",
             "",
             "namespace sim::core::records {",
             "namespace {",
             ""]
    for stem in FILES:
        cols = schemas[stem]["columns"]
        for c in cols:
            if c["kind"] == "enum":
                one = "constexpr std::string_view kTok_%s_%s[] = {%s};" % (
                    stem, c["name"], ", ".join(quote(t) for t in c["tokens"]))
                if len(one) <= 116:
                    lines.append(one)
                else:
                    lines.append("constexpr std::string_view kTok_%s_%s[] = {" % (stem, c["name"]))
                    body = wrap([quote(t) for t in c["tokens"]], "    ")
                    body[-1] += "};"
                    lines.extend(body)
        lines.append("constexpr ColumnSpec kCols_%s[] = {" % stem)
        for c in cols:
            tok = "kTok_%s_%s" % (stem, c["name"]) if c["kind"] == "enum" else "{}"
            lines.append("    {%s, ColType::%s, %s, %s}," %
                         (quote(c["name"]), COLTYPE[c["kind"]], "true" if c["nullable"] else "false", tok))
        lines.append("};")
        lines.append("")
    lines.append("constexpr FileSchema kSchemas[] = {")
    for stem in FILES:
        s = schemas[stem]
        meta = s["meta"]
        header = ",".join(c["name"] for c in s["columns"])
        lines.append("    {file_id::%s, %s, %s, %s, %d, kCols_%s," %
                     (FILE_ID_NAME[stem], quote(meta["file"]), quote(meta["schema"]), quote(meta["version"]),
                      int(meta["min_level"][1]), stem))
        # Split the header literal so that no line of the generated file is very long.
        parts = []
        cur = ""
        for name in header.split(","):
            piece = (name if not cur else "," + name)
            if len(cur) + len(piece) > 100:
                parts.append(cur)
                cur = piece
            else:
                cur += piece
        parts.append(cur)
        for i, p in enumerate(parts):
            end = "}," if i == len(parts) - 1 else ""
            lines.append("     %s%s" % (quote(p), end))
    lines.append("};")
    lines.append("static_assert(std::size(kSchemas) == %d);" % len(FILES))
    lines.append("")
    lines.append("// Position in kSchemas of each FileId value; -1 for a value without a schema.")
    lines.append("constexpr std::array<std::int8_t, file_id::kCount> kIndex = [] {")
    lines.append("  std::array<std::int8_t, file_id::kCount> a{};")
    lines.append("  a.fill(-1);")
    lines.append("  for (std::size_t i = 0; i < std::size(kSchemas); ++i) a[kSchemas[i].id] = static_cast<std::int8_t>(i);")
    lines.append("  return a;")
    lines.append("}();")
    lines.append("")
    lines.append("}  // namespace")
    lines.append("")
    lines.append("std::span<const FileSchema> log_schemas() noexcept { return kSchemas; }")
    lines.append("")
    lines.append("const FileSchema* log_schema(FileId id) noexcept {")
    lines.append("  return id < kIndex.size() && kIndex[id] >= 0 ? &kSchemas[static_cast<std::size_t>(kIndex[id])] : nullptr;")
    lines.append("}")
    lines.append("")
    lines.append("}  // namespace sim::core::records")
    return "\n".join(lines) + "\n"


def gen_columns(schemas):
    lines = ["// SPDX-License-Identifier: MIT",
             "// src/core/records/log_columns.hpp (sim_core). One typed handle per column of the CSV log schemas",
             "// (CH12 12.2.5): cols::<file>::<column> is Col<File, Type, Nullable>{column number}. A handle can only",
             "// be used with the row builder of its own file (core/records/row_builder.hpp), and only with a value of",
             "// its column type, so a producer cannot put a value into another column or file by mistake.",
             "// A column whose name is a C++ keyword gets a trailing underscore (targets: class_).",
             HEADER_NOTE.rstrip("\n"),
             "#pragma once",
             "",
             "#include <cstdint>",
             "#include <string_view>",
             "",
             "#include \"core/records/log_schema.hpp\"",
             "",
             "namespace sim::core::records::cols {",
             ""]
    for stem in FILES:
        s = schemas[stem]
        lines.append("struct %s {   // %s" % (camel(stem), s["meta"]["file"]))
        lines.append("  static constexpr FileId kId = file_id::%s;" % FILE_ID_NAME[stem])
        lines.append("  static constexpr std::uint16_t kCount = %d;" % len(s["columns"]))
        lines.append("  static constexpr std::string_view kName = %s;" % quote(s["meta"]["file"]))
        mask = "".join("Y" if c["nullable"] else "N" for c in s["columns"])
        lines.append("  // Y = nullable, one letter per column")
        if len(mask) <= 60:
            lines.append("  static constexpr std::string_view kNullable = %s;" % quote(mask))
        else:
            lines.append("  static constexpr std::string_view kNullable =")
            chunks = [mask[i:i + 100] for i in range(0, len(mask), 100)]
            for i, ch in enumerate(chunks):
                lines.append("      %s%s" % (quote(ch), ";" if i == len(chunks) - 1 else ""))
        lines.append("};")
    lines.append("")
    for stem in FILES:
        s = schemas[stem]
        lines.append("namespace %s {" % stem)
        for i, c in enumerate(s["columns"], start=1):
            lines.append("inline constexpr Col<%s, %s, %s> %s{%d};" %
                         (camel(stem), CXX_TYPE[c["kind"]], "true" if c["nullable"] else "false",
                          cxx_name(c["name"]), i))
        lines.append("}  // namespace %s" % stem)
        lines.append("")
    lines.append("}  // namespace sim::core::records::cols")
    return "\n".join(lines) + "\n"


def gen_guide(tree, schemas):
    with open(os.path.join(tree, "tools", "schema", "output_guide.toml"), "rb") as f:
        guide = tomllib.load(f)
    files = {name: (desc, []) for name, desc in guide["files"].items()}
    units = {"-": "none", "µs": "microseconds", "s": "seconds", "m": "meters", "m²": "square meters",
             "m/s": "meters per second", "m/s²": "meters per second squared", "rad": "radians",
             "dB": "decibels", "J": "joules", "J/s": "joules per second", "m²/s": "square meters per second",
             "m²/s²": "(meters per second) squared", "m²/s⁴": "(meters per second squared) squared",
             "m·rad": "meter radians", "rad²": "square radians"}
    summary = {}
    for stem, schema in schemas.items():
        columns = []
        for c in schema["columns"]:
            name = c["name"]
            unit = guide["variable_units"].get(stem, {}).get(name, units.get(c["unit"], c["unit"]))
            if stem == "summary":
                summary["summary." + name] = (unit, c["desc"])
            columns.append(f"  {name} [{unit}] {c['desc']}")
        note = guide["notes"].get(stem)
        if note:
            columns.extend(["", *note.splitlines()])
        if stem == "events":
            events = next(c["tokens"] for c in schema["columns"] if c["name"] == "event")
            if set(events) != guide["event_payload"].keys():
                raise SchemaError("events.csv: payload descriptions must match the event enum")
            for event in events:
                desc = guide["event_payload"][event]
                if not desc.strip():
                    raise SchemaError("events.csv: empty payload description for " + event)
                columns.extend(f"  {event}  {desc}".splitlines())
        files[schema["meta"]["file"]] = (schema["meta"]["row"], columns)
    for stem, table in guide["batch"].items():
        columns = []
        for name, spec in table["columns"].items():
            unit, desc = summary[spec] if isinstance(spec, str) else spec
            if not unit.strip() or not desc.strip():
                raise SchemaError(stem + ": missing unit or description for " + name)
            columns.append(f"  {name} [{unit}] {desc}")
        if "note" in table:
            columns.extend(["", table["note"]])
        files[stem + ".csv"] = (table["row"], columns)

    lines = ["// SPDX-License-Identifier: MIT", "// Generated by tools/schema/log_schema_tool.py; do not edit."]
    for name, (row, body) in sorted(files.items()):
        lines.append("{" + quote(name) + ", " + quote(row) + ",")
        if body:
            lines.extend(" " + quote(line + "\n") for line in body)
            lines[-1] += "},"
        else:
            lines.append(' ""},')
    return "\n".join(lines) + "\n"


def outputs(tree, schemas):
    base = os.path.join(tree, "src", "core", "records")
    return {os.path.join(base, "log_schema_table.cpp"): gen_table(schemas),
            os.path.join(base, "log_columns.hpp"): gen_columns(schemas),
            os.path.join(tree, "src", "log", "output_guide_data.inc"): gen_guide(tree, schemas)}


# ----------------------------------------------------------------------------------------------------------------
# chapter tables

SPEC_UNIT_NONE = {"—", "-", "Event-specific", "Metric-specific"}
SPEC_FRAME_NONE = {"—", "-", "Event-specific"}


def cov_names():
    return ["cov_%d%d" % (i, j) for i in range(6) for j in range(i, 6)]


def cov_unit(name):
    i, j = int(name[4]), int(name[5])
    if j < 3:
        return "m²"
    if i < 3:
        return "m²/s"
    return "m²/s²"


def split_row(line):
    cells = line.strip().strip("|").split("|")
    return [c.strip() for c in cells]


def strip_code(s):
    return s.strip().strip("`")


def column_numbers(cell):
    """'7' -> (7, 7); '68–88' -> (68, 88)."""
    m = re.fullmatch(r"(\d+)(?:[–-](\d+))?", cell.strip())
    if not m:
        raise SchemaError("column number cell " + repr(cell))
    lo = int(m.group(1))
    return lo, int(m.group(2)) if m.group(2) else lo


def parse_ch12_tables(text):
    """file stem -> list of {name, type, unit, frame, nullable} from the '#### <file>.csv (N columns)' tables of the run
    log files (the campaign-level tables of CH12 12.10.3 have no schema file and are skipped). The '#' column must
    number the columns 1, 2, ... without a gap."""
    tables = {}
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        m = re.match(r"^#### ([a-z_]+)\.csv \((\d+) columns\)\s*$", lines[i])
        if not m or m.group(1) not in FILES:
            i += 1
            continue
        stem, count = m.group(1), int(m.group(2))
        i += 1
        while not lines[i].startswith("|"):
            i += 1
        i += 2  # header and separator
        cols = []
        while i < len(lines) and lines[i].startswith("|"):
            cells = split_row(lines[i])
            no, name_cell, typ, unit, frame, null = cells[0], cells[1], cells[2], cells[3], cells[4], cells[5]
            names = re.findall(r"`([a-z][a-z0-9_]*)`", name_cell)
            if "…" in name_cell:          # 'cov_00 … cov_55 (21 columns)'
                if names[:1] != ["cov_00"] or names[-1:] != ["cov_55"]:
                    raise SchemaError("%s: unknown column range in row %s" % (stem, no))
                names = cov_names()
                units = [cov_unit(n) for n in names]
            elif len(names) > 1:          # 'innov_cov_00, ..., innov_cov_22 (6 columns)' with a unit list
                units = [u.strip() for u in unit.split(",")]
                if len(units) != len(names):
                    raise SchemaError("%s: unit list does not match the column list in row %s" % (stem, no))
            else:
                units = [unit]
            lo, hi = column_numbers(no)
            if lo != len(cols) + 1 or hi - lo + 1 != len(names):
                raise SchemaError("%s: row %s does not continue the column numbering at %d with %d columns" %
                                  (stem, no, len(cols) + 1, len(names)))
            for n, u in zip(names, units):
                cols.append({"name": n, "type": typ, "unit": u, "frame": frame, "nullable": null == "Y"})
            i += 1
        if len(cols) != count:
            raise SchemaError("%s: the chapter table has %d columns, its heading says %d" % (stem, len(cols), count))
        tables[stem] = cols
    return tables


def parse_ch12_min_levels(text):
    """file stem -> minimum log level (0 - 3) from the CH12 12.1.2 file table."""
    start = text.index("### 12.1.2")
    end = text.index("### 12.1.3")
    levels = {}
    for line in text[start:end].splitlines():
        m = re.match(r"^\| `([a-z_]+)\.csv` \| L([0-3]) \|", line)
        if m:
            levels[m.group(1)] = int(m.group(2))
    return levels


ANY_SOURCE = "Originating component"   # producer cell of WARNING and ERROR: the raising component


def parse_ch12_event_table(text):
    """The CH12 12.3.2 event table in table order: {name, qclass (-1 for none), source, level}."""
    start = text.index("### 12.3.2")
    end = text.index("### 12.3.3")
    events = []
    for line in text[start:end].splitlines():
        m = re.match(r"^\| `([A-Z_]+)` \| ([^|]+) \| ([^|]+) \| L([0-3])[^|]*\|", line)
        if m:
            q = m.group(2).strip()
            events.append({"name": m.group(1), "qclass": -1 if q in ("—", "-") else int(q),
                           "source": m.group(3).strip(), "level": int(m.group(4))})
    return events


def parse_ch12_events(text):
    """Event names of the CH12 12.3.2 table, in table order."""
    return [e["name"] for e in parse_ch12_event_table(text)]


def table_after(lines, header_prefix):
    """The data rows (split into cells) of the first table whose header row starts with header_prefix."""
    i = next(k for k, line in enumerate(lines) if line.startswith(header_prefix))
    rows = []
    for line in lines[i + 2:]:
        if not line.startswith("|"):
            break
        rows.append(split_row(line))
    return rows


def parse_ch12_metric_rows(text):
    """(e, token, group, form) of the 84 CH12 12.6.4 metric rows: the token table without the KM rows."""
    metrics = {}
    for c in table_after(text.splitlines(), "| $e$ | Token | Form | $e$ | Token | Form |"):
        for k in (0, 3):
            if c[k]:
                metrics[int(c[k])] = (strip_code(c[k + 1]), c[k + 2])
    return [(e, metrics[e][0], "ALL", metrics[e][1]) for e in sorted(metrics) if metrics[e][1] != "KM"]


def parse_ch12_count_rows(text):
    """(0, token, group, COUNT) of the CH12 12.6.4 count table in table order, WARN_COUNT excluded."""
    rows = []
    prev = None
    for c in table_after(text.splitlines(), "| Token | Groups, in order | Meaning |"):
        token = strip_code(c[0])
        groups = prev if c[1] == "Same as above" else re.findall(r"`(\w+)`", c[1])
        prev = groups
        if token != "WARN_COUNT":
            rows += [(0, token, g, "COUNT") for g in groups]
    return rows



def parse_ch02_warn_classes(text):
    """(name, events level) of the CH02 2.4b.2 warning classes recorded in events, in table order."""
    out = []
    for c in table_after(text.splitlines(), "| Class | Meaning | Definition | Destination | Minimum events level |"):
        if c[3] == "events":
            out += [(name, int(c[4][1])) for name in re.findall(r"`(W-[A-Z0-9]+)`", c[0])]
    return out


def parse_log_codes(tree):
    """The hand-written tables of src/core/records/log_codes.hpp: events, warning classes, summary rows."""
    with open(os.path.join(tree, "src", "core", "records", "log_codes.hpp"), encoding="utf-8") as f:
        text = f.read()

    def block(name):
        m = re.search(name + r" = \{\{(.*?)\}\};", text, re.S)
        if not m:
            raise SchemaError("log_codes.hpp: table " + name + " not found")
        return m.group(1)

    events = [{"name": n, "qclass": int(q), "source": s, "any_source": a == "true", "level": int(lv)}
              for n, q, s, a, lv in re.findall(r'\{"([A-Z_]+)", (-?\d+), Source::(\w+), (true|false), kLevelL(\d)\}',
                                               block("kEvents"))]
    warns = [(n, int(lv)) for n, lv in re.findall(r'\{"(W-[A-Z0-9]+)", kLevelL(\d)\}', block("kWarnClasses"))]
    row_re = r'\{(\d+), "(\w+)", "(\w+)", Form::(\w+)\}'
    rows = {name: [(int(e), t, g, fm) for e, t, g, fm in re.findall(row_re, block(name))]
            for name in ("kCh11MetricRows", "kCountRows")}
    return events, warns, rows



def same_unit(spec, schema):
    if spec in SPEC_UNIT_NONE:
        return schema == "-"
    return spec == schema


def same_frame(spec, schema):
    if spec in SPEC_FRAME_NONE:
        return schema == "-"
    return spec == schema


def check_codes(tree, ch12, ch02):
    """log_codes.hpp against CH12 12.3.2 and 12.6.4 and (when ch02 is given) CH02 2.4b.2."""
    problems = []
    events, warns, rows = parse_log_codes(tree)
    spec_events = parse_ch12_event_table(ch12)
    if len(events) != len(spec_events):
        problems.append("log_codes.hpp kEvents: %d events, the 12.3.2 table %d" % (len(events), len(spec_events)))
    for se, ce in zip(spec_events, events):
        any_source = se["source"] == ANY_SOURCE
        if (se["name"] != ce["name"] or se["qclass"] != ce["qclass"] or se["level"] != ce["level"] or
                any_source != ce["any_source"] or (not any_source and se["source"] != ce["source"])):
            problems.append("log_codes.hpp event %s: 12.3.2 %s vs code %s" % (se["name"], se, ce))
    for name, want in (("kCh11MetricRows", parse_ch12_metric_rows(ch12)),
                       ("kCountRows", parse_ch12_count_rows(ch12))):
        if rows[name] != want:
            first = next((i for i, (a, b) in enumerate(zip(rows[name], want)) if a != b), min(len(rows[name]),
                                                                                             len(want)))
            problems.append("log_codes.hpp %s differs from the chapter table at row %d" % (name, first))
    if ch02 is not None and warns != parse_ch02_warn_classes(ch02):
        problems.append("log_codes.hpp kWarnClasses differs from the CH02 2.4b.2 events classes")
    return problems


def check_spec(tree, ch12_path=None, ch02_path=None):
    ch12_path = ch12_path or os.path.join(tree, "docs", "12_logs_manifest.md")
    with open(ch12_path, encoding="utf-8") as f:
        ch12 = f.read()
    ch02 = None
    if ch02_path:
        with open(ch02_path, encoding="utf-8") as f:
            ch02 = f.read()
    spec = parse_ch12_tables(ch12)
    events = parse_ch12_events(ch12)
    levels = parse_ch12_min_levels(ch12)
    schemas = load_all(tree)
    problems = check_codes(tree, ch12, ch02)
    if set(spec) != set(FILES):
        problems.append("chapter tables found for %s" % sorted(spec))
    for stem in FILES:
        if levels.get(stem) is None or schemas[stem]["meta"]["min_level"] != "L%d" % levels[stem]:
            problems.append("%s: meta.min_level %s vs the 12.1.2 table %s" %
                            (stem, schemas[stem]["meta"]["min_level"], levels.get(stem)))
        if stem not in spec:
            continue
        a, b = spec[stem], schemas[stem]["columns"]
        if [c["name"] for c in a] != [c["name"] for c in b]:
            problems.append(stem + ": column names or order differ")
            continue
        for sc, mc in zip(a, b):
            where = "%s.%s" % (stem, sc["name"])
            if sc["type"] == "enum{§12.3.2 table}":
                if mc["kind"] != "enum" or mc["tokens"] != events:
                    problems.append(where + ": enum tokens differ from the 12.3.2 event table")
            elif sc["type"].replace(" ", "") != mc["type"].replace(" ", ""):
                problems.append("%s: type %s vs %s" % (where, sc["type"], mc["type"]))
            if not same_unit(sc["unit"], mc["unit"]):
                problems.append("%s: unit %s vs %s" % (where, sc["unit"], mc["unit"]))
            if not same_frame(sc["frame"], mc["frame"]):
                problems.append("%s: frame %s vs %s" % (where, sc["frame"], mc["frame"]))
            if sc["nullable"] != mc["nullable"]:
                problems.append("%s: nullable %s vs %s" % (where, sc["nullable"], mc["nullable"]))
    return problems


# ----------------------------------------------------------------------------------------------------------------

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["gen", "check", "check-spec"])
    ap.add_argument("--tree", required=True, help="repository root (holds schemas/ and src/)")
    ap.add_argument("--ch12", help="CH12 chapter file (check-spec; default docs/12_logs_manifest.md of the tree)")
    ap.add_argument("--ch02", help="docs/02_system_architecture.md (check-spec, optional: warning classes)")
    args = ap.parse_args()
    try:
        if args.command == "check-spec":
            problems = check_spec(args.tree, args.ch12, args.ch02)
            for p in problems:
                print(p)
            print("check-spec: %d schema files, %d disagreements" % (len(FILES), len(problems)))
            return 1 if problems else 0
        schemas = load_all(args.tree)
        files = outputs(args.tree, schemas)
        if args.command == "gen":
            for path, text in files.items():
                with open(path, "w", encoding="utf-8", newline="\n") as f:
                    f.write(text)
                print("wrote " + os.path.relpath(path, args.tree))
            return 0
        stale = []
        for path, text in files.items():
            try:
                with open(path, encoding="utf-8", newline="") as f:
                    if f.read() == text:
                        continue
            except FileNotFoundError:
                pass
            stale.append(os.path.relpath(path, args.tree))
        for s in stale:
            print("stale: " + s)
        return 1 if stale else 0
    except SchemaError as e:
        print("error: " + str(e))
        return 1


if __name__ == "__main__":
    sys.exit(main())
