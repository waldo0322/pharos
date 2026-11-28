// SPDX-License-Identifier: MIT
// tests/harness/bindings/bind_arc.cpp. Bindings of the CH02 test vectors TV-ARC-001 (configuration hash, config and
// serial units), TV-ARC-002 (registry hash, sim_regtool of the registry unit), TV-ARC-003 (exit code, kernel unit)
// and TV-ARC-005 (field name rule, the harness checker). Keys: the docstring of tools/python/ch02/tv_emit.py.
// (TV-ARC-003 and TV-ARC-005 were kernel-unit tests before; their TV files now carry the cases.)
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "arch/field_names.hpp"
#include "bindings/bindings.hpp"
#include "core/config/hash.hpp"
#include "core/errors.hpp"
#include "core/hash/sha256.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"
#include "core/serial/toml_tree.hpp"
#include "regtool.hpp"

namespace sim::test::tv {

namespace {

using sim::serial::Value;

serial::TomlValue parse_or_throw(const std::string& text) {
  serial::TomlParseResult r = serial::parse_toml(text);
  if (!r.ok()) throw TvError("TOML input: " + std::string(r.issues.front().rule) + " " + r.issues.front().detail);
  return std::move(r.root);
}

std::string jcs_of(const Value& v) {
  std::string out;
  const serial::WriteResult w = serial::write_jcs(v, out);
  if (!w.ok()) throw TvError("JCS refused the value at " + w.path);
  return out;
}

// The mapping CH02 2.8.6 rejects (TV-ARC-001 case D): every TOML integer becomes a JSON number (binary64).
Value numbers_mapping(const serial::TomlValue& v) {
  switch (v.kind()) {
    case serial::TomlKind::kInt: return Value::number(static_cast<double>(v.as_int()));
    case serial::TomlKind::kFloat: return Value::number(v.as_float() == 0.0 ? 0.0 : v.as_float());
    case serial::TomlKind::kString: return Value::string(v.as_string());
    case serial::TomlKind::kBool: return Value::boolean(v.as_bool());
    case serial::TomlKind::kArray: {
      serial::Array a;
      for (const serial::TomlValue& e : v.as_array()) a.push_back(numbers_mapping(e));
      return Value::array(std::move(a));
    }
    case serial::TomlKind::kTable: break;
  }
  serial::Object o;
  for (const serial::TomlMember& m : v.as_table()) o.push_back({m.key, numbers_mapping(m.value)});
  return Value::object(std::move(o));
}

void arc_001(const CaseContext& cx, Actuals& out) {
  if (cx.in.str("op") == "number_mapping") {
    const std::string a = jcs_of(numbers_mapping(parse_or_throw(cx.in.str("toml_a"))));
    const std::string b = jcs_of(numbers_mapping(parse_or_throw(cx.in.str("toml_b"))));
    out.boolean("jcs_equal", a == b);
    out.str("sha256", sim::hash::to_hex(sim::hash::sha256(a)));
    return;
  }
  const serial::TomlValue tree = parse_or_throw(cx.in.str("toml"));
  const std::string jcs = jcs_of(serial::to_json(tree));
  out.str("jcs", jcs);
  out.i64("jcs_bytes", static_cast<std::int64_t>(jcs.size()));
  out.str("h_cfg", sim::core::config::full_config_hash(tree));   // EQ-02-002, the manifest config.hash
}

void arc_002(const CaseContext& cx, Actuals& out) {
  const std::vector<std::string> paths = cx.in.strs("paths");
  const std::vector<std::string> texts = cx.in.strs("texts");
  if (paths.size() != texts.size()) throw TvError("paths and texts differ in length");
  std::vector<sim::regtool::InputFile> files;
  for (std::size_t i = 0; i < paths.size(); ++i) files.push_back({paths[i], texts[i]});
  std::vector<sim::regtool::ParsedFile> parsed;
  std::vector<sim::regtool::Problem> problems;
  sim::regtool::parse_files(files, parsed, problems);
  if (!problems.empty()) throw TvError(problems.front().where + ": " + problems.front().message);
  const sim::regtool::Blob blob = sim::regtool::registry_blob(parsed);   // EQ-02-001
  if (!blob.ok) throw TvError("registry_blob refused the files");
  out.str("jcs", blob.jcs);
  out.i64("jcs_bytes", static_cast<std::int64_t>(blob.jcs.size()));
  out.str("h_reg", blob.hash_hex);
}

void arc_003(const CaseContext& cx, Actuals& out) {
  // The facts sim_app fills from the command and the run states of the plan (EQ-02-003).
  sim::core::ExitFacts f;
  f.process_internal_error = cx.in.boolean("internal_error");
  f.command_cfg_error = cx.in.i64("cfg_errors") > 0;
  f.gui_script_failed = cx.in.boolean("gui_script_failed");
  f.gui_mode = cx.in.boolean("gui_mode");
  f.interrupted_with_unstarted_runs = cx.in.boolean("interrupted");
  for (const std::string& s : cx.in.strs("statuses")) {
    f.any_rejected = f.any_rejected || s == "REJECTED";
    f.any_abort = f.any_abort || s.starts_with("ABORT_");
  }
  f.verify_failed = cx.in.boolean("verify_failed");
  out.i64("exit_code", sim::core::exit_code(f));
}

void arc_005(const CaseContext& cx, Actuals& out) {
  out.boolean("ok", sim::test::arch::field_name_ok(cx.in.str("name"), sim::test::arch::category_of(cx.in.str("cxx_type")),
                                                   cx.in.str("unit")));
}

constexpr std::array<Binding, 4> kArc = {{
    {"TV-ARC-001", Runner::kEngine, arc_001},
    {"TV-ARC-002", Runner::kEngine, arc_002},
    {"TV-ARC-003", Runner::kEngine, arc_003},
    {"TV-ARC-005", Runner::kTests, arc_005},
}};

}  // namespace

std::span<const Binding> arc_bindings() { return kArc; }

}  // namespace sim::test::tv
