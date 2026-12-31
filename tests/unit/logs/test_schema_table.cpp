// SPDX-License-Identifier: MIT
// tests/unit/logs/test_schema_table.cpp. The generated schema table against the schema files (CH12 12.2.5,
// REQ-LOG-009) and the column tables of CH12 12.3 - 12.6 (counts, levels, headers).
#include <catch2/catch_test_macros.hpp>

#include <map>
#include <string>

#include "core/records/log_columns.hpp"
#include "core/records/log_schema.hpp"
#include "core/serial/toml_tree.hpp"
#include "logs_test_util.hpp"

#ifndef PILOT_REPO_ROOT_U8
#error "PILOT_REPO_ROOT_U8 must name the tree root (cmake/units/logs.cmake)"
#endif

namespace rec = sim::core::records;
namespace fid = sim::core::file_id;
using logs_test::read_file;

namespace {

std::string type_text(const rec::ColumnSpec& c) {
  switch (c.type) {
    case rec::ColType::INT64: return "int64";
    case rec::ColType::UINT64: return "uint64";
    case rec::ColType::FLOAT64: return "float64";
    case rec::ColType::BOOL: return "bool";
    case rec::ColType::STRING: return "string";
    case rec::ColType::ENUM: {
      std::string s = "enum{";
      for (std::size_t i = 0; i < c.tokens.size(); ++i) s += (i ? ", " : "") + std::string(c.tokens[i]);
      return s + "}";
    }
  }
  return "?";
}

}  // namespace

TEST_CASE("schema table: thirteen files in name order with the CH12 column counts and levels", "[logs][schema]") {
  const auto s = rec::log_schemas();
  REQUIRE(s.size() == 13);   // CH12 12.2.5
  const std::map<std::string_view, std::pair<std::size_t, int>> expect = {
      {"detections.csv", {29, 3}}, {"dwells.csv", {45, 3}},    {"eval_events.csv", {17, 1}},
      {"events.csv", {17, 1}},     {"gospa.csv", {9, 2}},      {"grid_err.csv", {8, 2}},
      {"looks.csv", {126, 2}},     {"quant.csv", {4, 0}},      {"summary.csv", {12, 0}},
      {"targets.csv", {80, 0}},    {"tracks.csv", {32, 1}},    {"truth.csv", {17, 2}},
      {"updates.csv", {61, 3}}};
  for (std::size_t i = 0; i < s.size(); ++i) {
    INFO(s[i].file);
    CHECK(rec::log_schema(s[i].id) == &s[i]);
    if (i > 0) CHECK(s[i - 1].file < s[i].file);   // ascending byte order of the name
    if (i > 0) CHECK(s[i - 1].id < s[i].id);       // and of the FileId value
    REQUIRE(expect.count(s[i].file) == 1);
    CHECK(s[i].columns.size() == expect.at(s[i].file).first);
    CHECK(s[i].min_level == expect.at(s[i].file).second);
    CHECK(s[i].version == (s[i].file == "looks.csv" ? "1.1" : "1.0"));   // dwell_us is a column of version 1.1
    CHECK(s[i].columns[0].name == "run");
    CHECK(s[i].columns[0].type == rec::ColType::INT64);
    CHECK_FALSE(s[i].columns[0].nullable);
    std::string header;
    for (const auto& c : s[i].columns) header += (header.empty() ? "" : ",") + std::string(c.name);
    CHECK(header == s[i].header);
    CHECK(rec::find_log_file(s[i].file) == s[i].id);
  }
  CHECK(fid::kLooks == rec::find_log_file("looks.csv"));
  CHECK_FALSE(rec::find_log_file("batch_runs.csv").has_value());
  CHECK_FALSE(rec::find_log_file("exp_targets.csv").has_value());   // not a file of CH12 12.2.5
  CHECK(rec::log_schema(sim::core::FileId{4}) == nullptr);          // FileId value 4 is not used
  CHECK(rec::log_schema(static_cast<sim::core::FileId>(fid::kCount)) == nullptr);
  CHECK(rec::find_column(*rec::log_schema(fid::kLooks), "cov_55") == 88);
  CHECK(rec::find_column(*rec::log_schema(fid::kLooks), "nope") == 0);
}

TEST_CASE("schema table: the generated column handles match the table", "[logs][schema]") {
  static_assert(rec::cols::Looks::kId == fid::kLooks && rec::cols::Looks::kCount == 126);
  static_assert(rec::cols::looks::cov_00.no == 68 && rec::cols::looks::cov_55.no == 88);
  static_assert(rec::cols::looks::man3.no == 125 && rec::cols::looks::dwell_us.no == 126);
  static_assert(rec::cols::dwells::truth_merged.no == 45 && rec::cols::targets::class_.no == 3);
  static_assert(rec::cols::Dwells::kCount == 45 && rec::cols::Targets::kCount == 80);
  static_assert(rec::cols::targets::covexit_residual_us.no == 68 && rec::cols::dwells::truth_illum.no == 40);
  static_assert(rec::cols::updates::innov_cov_22.no == 19 && rec::cols::summary::n.no == 12);
  const rec::FileSchema& t = *rec::log_schema(fid::kTargets);
  CHECK(t.columns[rec::cols::targets::class_.no - 1u].name == "class");
  CHECK(std::string_view(rec::cols::Dwells::kNullable).size() == 45);
  CHECK(rec::cols::Detections::kNullable[rec::cols::detections::truth_provenance.no - 1u] == 'Y');
}

TEST_CASE("schema table: equal to schemas/<file>.schema.toml (generated file up to date)", "[logs][schema]") {
  for (const rec::FileSchema& s : rec::log_schemas()) {
    INFO(s.file);
    const auto path = std::filesystem::path(PILOT_REPO_ROOT_U8) / "schemas" /
                      (std::string(s.schema) + ".schema.toml");
    const std::string bytes = read_file(path);
    REQUIRE_FALSE(bytes.empty());
    const sim::serial::TomlParseResult r = sim::serial::parse_toml(bytes);
    REQUIRE(r.issues.empty());
    const auto* meta = r.root.find("meta");
    REQUIRE(meta != nullptr);
    CHECK(meta->find("file")->as_string() == s.file);
    CHECK(meta->find("schema")->as_string() == s.schema);
    CHECK(meta->find("version")->as_string() == s.version);
    CHECK(meta->find("min_level")->as_string() == "L" + std::to_string(s.min_level));
    const auto& cols = r.root.find("column")->as_array();
    REQUIRE(cols.size() == s.columns.size());
    for (std::size_t i = 0; i < cols.size(); ++i) {
      INFO("column " << i + 1);
      CHECK(cols[i].find("name")->as_string() == s.columns[i].name);
      CHECK(cols[i].find("type")->as_string() == type_text(s.columns[i]));
      CHECK(cols[i].find("nullable")->as_bool() == s.columns[i].nullable);
      REQUIRE(cols[i].find("unit") != nullptr);
      CHECK_FALSE(cols[i].find("unit")->as_string().empty());
      REQUIRE(cols[i].find("desc") != nullptr);
      CHECK_FALSE(cols[i].find("desc")->as_string().empty());
    }
  }
}

namespace {

std::string camel(std::string_view stem) {
  std::string out;
  bool up = true;
  for (char c : stem) {
    if (c == '_') {
      up = true;
      continue;
    }
    out += up ? static_cast<char>(c - 'a' + 'A') : c;
    up = false;
  }
  return out;
}

std::string handle_tag(std::string_view toml_type) {
  if (toml_type == "int64") return "I64";
  if (toml_type == "uint64") return "U64";
  if (toml_type == "float64") return "F64";
  if (toml_type == "bool") return "Bool";
  if (toml_type == "string") return "Str";
  return toml_type.starts_with("enum{") ? "Enum" : "?";
}

std::size_t count_of(std::string_view text, std::string_view what) {
  std::size_t n = 0;
  for (std::size_t p = text.find(what); p != std::string_view::npos; p = text.find(what, p + what.size())) ++n;
  return n;
}

}  // namespace

TEST_CASE("schema table: log_columns.hpp has the handles of schemas/<file>.schema.toml (generated header up to date)",
          "[logs][schema]") {
  // The typed handles are used at compile time only; this compares the header text with the schema files, so that a
  // header the generator did not rewrite after a schema change is seen.
  const std::string header = read_file(std::filesystem::path(PILOT_REPO_ROOT_U8) / "src" / "core" / "records" /
                                       "log_columns.hpp");
  REQUIRE_FALSE(header.empty());
  for (const rec::FileSchema& s : rec::log_schemas()) {
    INFO(s.file);
    const std::string stem(s.schema);
    const std::string type_name = camel(stem);
    const auto path = std::filesystem::path(PILOT_REPO_ROOT_U8) / "schemas" / (stem + ".schema.toml");
    const sim::serial::TomlParseResult r = sim::serial::parse_toml(read_file(path));
    REQUIRE(r.issues.empty());
    const auto& cols = r.root.find("column")->as_array();
    // The struct of the file: kCount and kNullable.
    const std::size_t st = header.find("struct " + type_name + " {");
    REQUIRE(st != std::string::npos);
    const std::string_view st_block = std::string_view(header).substr(st, header.find("\n};", st) - st);
    CHECK(st_block.find("kCount = " + std::to_string(cols.size()) + ";") != std::string_view::npos);
    std::string mask, want_mask;
    const std::size_t nm = st_block.find("kNullable");
    REQUIRE(nm != std::string_view::npos);
    for (std::size_t p = nm; p < st_block.size(); ++p) {
      if (st_block[p] == 'Y' || st_block[p] == 'N') {
        if (p > 0 && (st_block[p - 1] == '"' || st_block[p - 1] == 'Y' || st_block[p - 1] == 'N')) mask += st_block[p];
      }
    }
    // The namespace of the file: one handle per column, in order.
    const std::string open = "namespace " + stem + " {";
    const std::size_t ns = header.find(open);
    REQUIRE(ns != std::string::npos);
    const std::size_t ns_end = header.find("}  // namespace " + stem + "\n", ns);
    REQUIRE(ns_end != std::string::npos);
    const std::string_view block = std::string_view(header).substr(ns, ns_end - ns);
    CHECK(count_of(block, "inline constexpr Col<") == cols.size());
    for (std::size_t i = 0; i < cols.size(); ++i) {
      const std::string name(cols[i].find("name")->as_string());
      const bool nullable = cols[i].find("nullable")->as_bool();
      want_mask += nullable ? 'Y' : 'N';
      INFO("column " << i + 1 << " " << name);
      const std::string prefix = "inline constexpr Col<" + type_name + ", " +
                                 handle_tag(cols[i].find("type")->as_string()) + ", " +
                                 (nullable ? "true" : "false") + "> ";
      const std::string tail = "{" + std::to_string(i + 1) + "};";
      CHECK((block.find(prefix + name + tail) != std::string_view::npos ||
             block.find(prefix + name + "_" + tail) != std::string_view::npos));
    }
    CHECK(mask == want_mask);
  }
}

TEST_CASE("schema table: header rows equal the TV-LOG-004 blocks (REQ-LOG-006 header rule)", "[logs][schema]") {
  for (const char* f : {"events", "dwells", "detections", "looks", "updates", "tracks", "targets", "truth",
                        "grid_err", "gospa", "summary", "eval_events", "quant"}) {
    INFO(f);
    const std::string block = logs_test::read_data(std::string("tv_log_004/") + f + ".csv");
    const auto id = rec::find_log_file(std::string(f) + ".csv");
    REQUIRE(id.has_value());
    CHECK(block.substr(0, block.find('\n')) == rec::log_schema(*id)->header);
  }
}
