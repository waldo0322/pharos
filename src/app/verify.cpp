// SPDX-License-Identifier: MIT
// src/app/verify.cpp (sim_app). See verify.hpp.
#include "app/verify.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

#include "app/run.hpp"
#include "app/shared_data.hpp"
#include "bindings/bindings.hpp"
#include "core/records/codes.hpp"
#include "core/serial/json.hpp"
#include "core/serial/toml_tree.hpp"
#include "regtool.hpp"
#include "tv/binding.hpp"
#include "tv/tv_file.hpp"

namespace sim::app::verify {

namespace {

namespace fs = std::filesystem;
namespace tv = test::tv;

std::string generic_u8(const fs::path& p) {
  const std::u8string s = p.generic_u8string();
  return std::string(s.begin(), s.end());
}

fs::path vectors_dir(const Context& ctx) { return ctx.deploy_root / "tests" / "vectors"; }

// One TV file through its binding: PASS when every case passes (STAT keys count as passed, they are judged by
// INF-VVSTAT-v1 in the test executable), FAIL at the first failing case or a file that does not load.
Row vector_row(const fs::path& dir, std::string_view id) {
  Row row{std::string(id), "vector", Status::kNotRun, std::string()};
  const tv::Binding* b = tv::find_binding(tv::all_bindings(), id);
  if (b == nullptr) {
    row.detail = "no runner in this executable";
    return row;
  }
  if (b->runner != tv::Runner::kEngine) {
    row.detail = "runner is the test executable (pharos_tests)";
    return row;
  }
  std::error_code ec;
  if (!fs::is_regular_file(dir / (std::string(id) + ".toml"), ec)) {
    row.detail = "no file tests/vectors/" + std::string(id) + ".toml";
    return row;
  }
  const tv::LoadResult loaded = tv::load_tv(dir, id);
  if (!loaded.tv) {
    row.status = Status::kFail;
    row.detail = "file does not load: " + (loaded.errors.empty() ? std::string("unknown error") : loaded.errors.front());
    return row;
  }
  std::size_t not_run_keys = 0;
  for (const tv::Case& c : loaded.tv->cases) {
    const tv::CaseResult r = tv::evaluate_case(*loaded.tv, c, *b);
    for (const tv::KeyVerdict& k : r.keys) not_run_keys += k.not_run ? 1u : 0u;
    if (r.pass()) continue;
    row.status = Status::kFail;
    if (!r.error.empty()) {
      row.detail = "case " + c.name + ": " + r.error;
    } else if (!r.unread.empty()) {
      row.detail = "case " + c.name + ": input key not read: " + r.unread.front();
    } else {
      for (const tv::KeyVerdict& k : r.keys) {
        if (k.pass || k.not_run) continue;
        row.detail = "case " + c.name + ", key " + k.key + ": " + k.detail;
        break;
      }
    }
    return row;
  }
  row.status = Status::kPass;
  row.detail = std::to_string(loaded.tv->cases.size()) + " cases";
  if (not_run_keys != 0) row.detail += ", " + std::to_string(not_run_keys) + " STAT keys judged by the test executable";
  return row;
}

void sort_rows(Report& r) {
  std::sort(r.rows.begin(), r.rows.end(), [](const Row& a, const Row& b) { return a.id < b.id; });
}

bool starts_with(std::string_view s, std::string_view p) noexcept { return s.substr(0, p.size()) == p; }

std::string csv_cell(std::string_view s) {
  if (s.find_first_of(",\"\n") == std::string_view::npos) return std::string(s);
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"') out += '"';
    out += c;
  }
  out += '"';
  return out;
}

bool read_file(const fs::path& p, std::string& out) {
  std::ifstream in(p, std::ios::binary);
  if (!in.good()) return false;
  out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return !in.bad();
}

// The test vectors of the smoke bundle (CH02 2.5.5).
constexpr std::array<std::string_view, 5> kSmokeVectors = {"TV-ARC-001", "TV-ARC-002", "TV-ARC-008", "TV-ARC-013",
                                                           "TV-EXE-006"};

// ---- golden comparison (CH14 14.7.1) ----

// The rows of hashes.csv: the five streams of CH03 EQ-03-025 and the result hash.
constexpr std::array<std::string_view, 6> kHashStreams = {"truth", "timeline", "meas", "track", "eval", "result"};

fs::path golden_root(const Context& ctx) { return ctx.deploy_root / "tests" / "golden"; }

// The lines of a text, split at LF; a CR before the LF is dropped; no empty last line.
std::vector<std::string> text_lines(std::string_view text) {
  std::vector<std::string> out;
  std::size_t from = 0;
  while (from < text.size()) {
    std::size_t nl = text.find('\n', from);
    if (nl == std::string_view::npos) nl = text.size();
    std::string_view line = text.substr(from, nl - from);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    out.emplace_back(line);
    from = nl + 1;
  }
  return out;
}

std::vector<std::string> comma_cells(std::string_view line) {
  std::vector<std::string> out;
  std::size_t from = 0;
  while (true) {
    const std::size_t comma = line.find(',', from);
    if (comma == std::string_view::npos) {
      out.emplace_back(line.substr(from));
      return out;
    }
    out.emplace_back(line.substr(from, comma - from));
    from = comma + 1;
  }
}

// hashes.csv of a golden folder: the header "stream,major,sha256" and one row for each of the six streams, in any
// order. out gets the rows in kHashStreams order; the result is the problem, empty when there is none.
std::string read_golden_hashes(const fs::path& file, std::vector<HashRow>& out) {
  std::string text;
  if (!read_file(file, text)) return "no readable hashes.csv";
  const std::vector<std::string> lines = text_lines(text);
  if (lines.empty() || lines.front() != "stream,major,sha256")
    return "hashes.csv: the header is not stream,major,sha256";
  std::array<std::optional<HashRow>, kHashStreams.size()> rows{};
  for (std::size_t i = 1; i < lines.size(); ++i) {
    const std::string where = "hashes.csv line " + std::to_string(i + 1);
    std::vector<std::string> cells = comma_cells(lines[i]);
    if (cells.size() != 3) return where + ": not three cells";
    const auto at = std::find(kHashStreams.begin(), kHashStreams.end(), cells[0]);
    if (at == kHashStreams.end()) return where + ": unknown stream " + cells[0];
    std::optional<HashRow>& slot = rows[static_cast<std::size_t>(at - kHashStreams.begin())];
    if (slot) return where + ": second row of stream " + cells[0];
    slot = HashRow{std::move(cells[0]), std::move(cells[1]), std::move(cells[2])};
  }
  for (std::size_t s = 0; s < rows.size(); ++s) {
    if (!rows[s]) return "hashes.csv: no row " + std::string(kHashStreams[s]);
    out.push_back(*rows[s]);
  }
  return std::string();
}

struct GoldenIdentity {
  std::int64_t master_seed = 0;
  std::uint32_t run_index = 0;
};

// golden.toml of a golden folder: scn_id (the folder's SCN ID), master_seed and run_index, the run of the golden.
std::string read_golden_toml(const fs::path& file, std::string_view scn_id, GoldenIdentity& g) {
  std::string bytes;
  if (!read_file(file, bytes)) return "no readable golden.toml";
  const serial::TomlParseResult toml = serial::parse_toml(bytes);
  if (!toml.ok()) return "golden.toml is not a TOML file";
  const serial::TomlValue* id = toml.root.find_path("scn_id");
  if (id == nullptr || !id->is_string() || id->as_string() != scn_id)
    return "golden.toml: scn_id is not " + std::string(scn_id);
  const serial::TomlValue* m = toml.root.find_path("master_seed");
  if (m == nullptr || !m->is_int() || m->as_int() < 0)
    return "golden.toml: master_seed is not an integer 0 to 2^63 - 1";
  const serial::TomlValue* r = toml.root.find_path("run_index");
  if (r == nullptr || !r->is_int() || r->as_int() < 0 || r->as_int() > std::int64_t{0xFFFFFFFF})
    return "golden.toml: run_index is not an integer 0 to 2^32 - 1";
  // CH14 14.7.1: the goldens of the golden set are run 0 of their scenario (REQ-VV-018).
  if (r->as_int() != 0 && std::find(kGoldenSet.begin(), kGoldenSet.end(), scn_id) != kGoldenSet.end())
    return "golden.toml: run_index is not 0, the run of the golden set";
  g.master_seed = m->as_int();
  g.run_index = static_cast<std::uint32_t>(r->as_int());
  return std::string();
}

// The scenario file name of a golden: the SCN ID in lower case with '_' for '-' (scn_blair_t1.toml).
std::string golden_file_name(std::string_view scn_id) {
  std::string s;
  for (const char c : scn_id) s += c == '-' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s + ".toml";
}

// The six rows of a run's manifest.json: results.streams.<stream>.major and .digest, and results.result_hash.
std::string read_run_hashes(const fs::path& manifest, std::vector<HashRow>& out) {
  std::string text;
  if (!read_file(manifest, text)) return "the run folder has no readable manifest.json";
  const serial::JsonParseResult json = serial::parse_json(text);
  const serial::Value* results = json.ok ? json.value.find("results") : nullptr;
  const serial::Value* streams = results != nullptr ? results->find("streams") : nullptr;
  const serial::Value* result = results != nullptr ? results->find("result_hash") : nullptr;
  if (streams == nullptr || !streams->is_object() || result == nullptr || !result->is_string())
    return "the run's manifest.json has no results";
  for (std::size_t s = 0; s + 1 < kHashStreams.size(); ++s) {
    const serial::Value* x = streams->find(kHashStreams[s]);
    const serial::Value* major = x != nullptr ? x->find("major") : nullptr;
    const serial::Value* digest = x != nullptr ? x->find("digest") : nullptr;
    if (major == nullptr || !major->is_int() || digest == nullptr || !digest->is_string())
      return "the run's manifest.json has no stream " + std::string(kHashStreams[s]);
    out.push_back(HashRow{std::string(kHashStreams[s]), std::to_string(major->as_int()), digest->as_string()});
  }
  out.push_back(HashRow{"result", std::string(), result->as_string()});
  return std::string();
}

// What the file system says of p. A status error other than "not found" is no established absence.
Presence presence_of(const fs::path& p, std::error_code& ec) {
  const fs::file_status st = fs::status(p, ec);
  if (st.type() == fs::file_type::not_found) return Presence::kAbsent;
  if (ec) return Presence::kUnreadable;
  return st.type() == fs::file_type::directory ? Presence::kFolder : Presence::kAbsent;
}

std::string system_error_text(const std::error_code& ec) { return "(system error " + std::to_string(ec.value()) + ")"; }

// The entry of the golden ID id, whose folder is at path.
GoldenEntry golden_entry(std::string id, const fs::path& path) {
  std::error_code ec;
  const Presence p = presence_of(path, ec);
  std::string detail;
  if (p == Presence::kUnreadable) detail = "cannot inspect tests/golden/" + id + " " + system_error_text(ec);
  return GoldenEntry{std::move(id), p, std::move(detail)};
}

// The row of one golden entry: SKIP without a folder; FAIL for a path that cannot be inspected, with the problem of
// a folder or run that gives no hashes, or naming the streams whose rows differ; PASS otherwise. result_only: the
// smoke comparison, the result row.
Row golden_row(const Context& ctx, GoldenRunner& goldens, const GoldenEntry& entry, bool result_only) {
  Row row{entry.id, "golden", Status::kFail, std::string()};
  if (entry.presence == Presence::kUnreadable) {
    row.detail = entry.detail;
    return row;
  }
  if (entry.presence == Presence::kAbsent) {
    row.status = Status::kSkip;
    row.detail = "no folder tests/golden/" + entry.id;
    return row;
  }
  const GoldenRun& g = goldens.get(ctx, entry.id);
  if (!g.problem.empty()) {
    row.detail = g.problem;
    return row;
  }
  std::string differing;
  for (std::size_t s = 0; s < g.golden.size(); ++s) {
    if (result_only && g.golden[s].stream != "result") continue;
    if (g.golden[s].major == g.run[s].major && g.golden[s].sha256 == g.run[s].sha256) continue;
    differing += (differing.empty() ? "" : " ") + g.golden[s].stream;
  }
  if (!differing.empty()) {
    row.detail = "hashes differ from the golden: " + differing;
    return row;
  }
  row.status = Status::kPass;
  row.detail = std::string(result_only ? "result hash equal " : "six hashes equal, result ") + g.run.back().sha256;
  return row;
}

}  // namespace

std::vector<GoldenEntry> golden_entries(const Context& ctx, bool smoke_only) {
  std::vector<GoldenEntry> out;
  const auto listed = [&](std::string_view id) {
    return golden_entry(std::string(id), golden_root(ctx) / fs::path(id));
  };
  if (smoke_only) {
    for (const std::string_view id : kSmokeGoldens) out.push_back(listed(id));
    return out;
  }
  for (const std::string_view id : kGoldenSet) out.push_back(listed(id));
  // The further folders of tests/golden/. A tests/golden that does not exist, or is no folder, holds none.
  std::error_code ec;
  const Presence root = presence_of(golden_root(ctx), ec);
  if (root == Presence::kUnreadable) {
    out.push_back(GoldenEntry{"tests/golden", Presence::kUnreadable,
                              "cannot inspect tests/golden " + system_error_text(ec)});
  } else if (root == Presence::kFolder) {
    for (fs::directory_iterator it(golden_root(ctx), ec), end; !ec && it != end; it.increment(ec)) {
      std::string id = generic_u8(it->path().filename());
      if (std::find(kGoldenSet.begin(), kGoldenSet.end(), id) != kGoldenSet.end()) continue;
      GoldenEntry e = golden_entry(std::move(id), it->path());
      if (e.presence != Presence::kAbsent) out.push_back(std::move(e));
    }
    if (ec) {
      out.push_back(GoldenEntry{"tests/golden", Presence::kUnreadable,
                                "cannot list the folder tests/golden " + system_error_text(ec)});
    }
  }
  std::sort(out.begin(), out.end(), [](const GoldenEntry& a, const GoldenEntry& b) { return a.id < b.id; });
  return out;
}

Reservation reserve_work_folder(const fs::path& dir) {
  std::error_code ec;
  if (fs::create_directory(dir, ec)) return Reservation::kMade;
  // Not made: an entry that is there, whatever it is and wherever a link of that name points, belongs to someone else.
  const fs::file_status st = fs::symlink_status(dir, ec);
  if (st.type() != fs::file_type::not_found && st.type() != fs::file_type::none) return Reservation::kExists;
  return Reservation::kFailed;
}

GoldenRunner::GoldenRunner(const SharedData& shared, std::filesystem::path out_root)
    : shared_(shared), out_root_(std::move(out_root)) {}

const GoldenRun& GoldenRunner::get(const Context& ctx, std::string_view scn_id) {
  if (const auto it = done_.find(scn_id); it != done_.end()) return it->second;
  GoldenRun g;
  const fs::path dir = golden_root(ctx) / fs::path(scn_id);
  GoldenIdentity identity;
  g.problem = read_golden_toml(dir / "golden.toml", scn_id, identity);
  if (g.problem.empty()) g.problem = read_golden_hashes(dir / "hashes.csv", g.golden);
  fs::path scenario;
  if (g.problem.empty()) {
    const std::string name = golden_file_name(scn_id);
    std::error_code ec;
    for (const fs::path& d : {ctx.deploy_root / "scenarios", ctx.deploy_root / "tests" / "scenarios"}) {
      if (fs::is_regular_file(d / fs::path(name), ec)) {
        scenario = d / fs::path(name);
        break;
      }
    }
    if (scenario.empty()) g.problem = "no scenario file scenarios/" + name + " or tests/scenarios/" + name;
  }
  if (g.problem.empty()) {
    std::error_code ec;
    fs::create_directories(out_root_, ec);
    RunSpec spec{};
    spec.mode = RunMode::RUN;
    spec.scenario_file = scenario;
    spec.master_seed = identity.master_seed;
    spec.run_index = identity.run_index;
    spec.out_root = out_root_;
    spec.overwrite = false;
    spec.allow_unknown_keys = false;
    const RunResult r = run_one(spec, shared_, nullptr);
    if (r.status != log::RunStatus::OK) {
      g.problem = "run status " +
                  std::string(core::records::token(static_cast<core::records::RunStatus>(r.status)));
    } else if (r.run_id.rfind(std::string(scn_id) + "/", 0) != 0) {
      g.problem = "the scenario file's meta.id is not " + std::string(scn_id);
    } else {
      g.problem = read_run_hashes(out_root_ / fs::path(r.run_id) / "manifest.json", g.run);
    }
  }
  return done_.emplace(std::string(scn_id), std::move(g)).first->second;
}

std::string_view status_token(Status s) noexcept {
  switch (s) {
    case Status::kPass: return "PASS";
    case Status::kFail: return "FAIL";
    case Status::kNotRun: return "NOT-RUN";
    case Status::kSkip: return "SKIP";
  }
  return "FAIL";
}

bool Report::failed() const noexcept {
  return std::any_of(rows.begin(), rows.end(), [](const Row& r) { return r.status == Status::kFail; });
}

Report run_smoke(const Context& ctx, GoldenRunner& goldens) {
  Report rep;
  for (const std::string_view id : kSmokeVectors) rep.rows.push_back(vector_row(vectors_dir(ctx), id));

  // EQ-02-001: the deployed registry copy and the embedded registry (CH02 2.5.5, 2.8.2).
  {
    Row row{"EQ-02-001", "registry", Status::kFail, std::string()};
    std::string error;
    const std::optional<std::string> h = deployed_registry_hash(ctx.deploy_root, &error);
    if (!h) {
      row.detail = "deployed registry copy: " + error;
    } else if (*h != ctx.registry.hash_hex()) {
      row.detail = "H_reg of the deployed copy " + *h + " differs from the embedded " + std::string(ctx.registry.hash_hex());
    } else {
      row.status = Status::kPass;
      row.detail = "H_reg " + *h;
    }
    rep.rows.push_back(std::move(row));
  }

  // EQ-02-010 on the option string of this executable.
  {
    const OptionCheck oc = check_compile_options(split_options(ctx.compile_options), ctx.build_config);
    Row row{"EQ-02-010", "options", oc.valid() ? Status::kPass : Status::kFail, std::string()};
    if (oc.valid()) {
      row.detail = std::string(ctx.build_config) + " options valid";
    } else {
      for (const std::string& m : oc.missing) row.detail += (row.detail.empty() ? "" : " ") + ("missing " + m);
      for (const std::string& f : oc.forbidden) row.detail += (row.detail.empty() ? "" : " ") + ("forbidden " + f);
    }
    rep.rows.push_back(std::move(row));
  }

  // Golden result hashes (CH14 14.7.1): a golden that is not in the deployment is SKIP.
  for (const GoldenEntry& e : golden_entries(ctx, true)) rep.rows.push_back(golden_row(ctx, goldens, e, true));
  sort_rows(rep);
  return rep;
}

Report run_golden(const Context& ctx, GoldenRunner& goldens) {
  Report rep;
  for (const GoldenEntry& e : golden_entries(ctx, false)) rep.rows.push_back(golden_row(ctx, goldens, e, false));
  sort_rows(rep);
  return rep;
}

Report run_all(const Context& ctx, GoldenRunner& goldens) {
  Report rep;
  std::array<Report, 3> bundles = {run_smoke(ctx, goldens), run_vectors(ctx), run_golden(ctx, goldens)};
  for (Report& bundle : bundles) {
    for (Row& row : bundle.rows) {
      const auto same = std::find_if(rep.rows.begin(), rep.rows.end(),
                                     [&](const Row& r) { return r.id == row.id && r.kind == row.kind; });
      if (same != rep.rows.end()) *same = std::move(row);
      else rep.rows.push_back(std::move(row));
    }
  }
  sort_rows(rep);
  return rep;
}

Report run_vectors(const Context& ctx) {
  Report rep;
  const fs::path dir = vectors_dir(ctx);
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) {
    rep.rows.push_back(Row{"tests/vectors", "vector", Status::kFail, "the deployment has no folder tests/vectors"});
    return rep;
  }
  for (const std::string& id : tv::list_tv_ids(dir)) rep.rows.push_back(vector_row(dir, id));
  // SPEC-GAP: CH02 2.5.5 also names the oracle result tables of tests/oracle (CH14 14.3.5); none exists in this tree
  // and no runner reads them yet.
  sort_rows(rep);
  return rep;
}

std::string verdict_csv(const Report& r) {
  std::string out = "id,kind,status,detail\n";
  for (const Row& row : r.rows) {
    out += csv_cell(row.id) + ',' + csv_cell(row.kind) + ',' + std::string(status_token(row.status)) + ',' +
           csv_cell(row.detail) + '\n';
  }
  return out;
}

std::vector<std::string> verdict_lines(const Report& r) {
  std::vector<std::string> lines;
  std::array<std::size_t, 4> n{};
  for (const Row& row : r.rows) {
    ++n[static_cast<std::size_t>(row.status)];
    lines.push_back(std::string(status_token(row.status)) + ' ' + row.id + ' ' + row.kind + ": " + row.detail);
  }
  lines.push_back("summary rows=" + std::to_string(r.rows.size()) + " pass=" + std::to_string(n[0]) +
                  " fail=" + std::to_string(n[1]) + " not_run=" + std::to_string(n[2]) +
                  " skip=" + std::to_string(n[3]));
  return lines;
}

// ---- EQ-02-010 ------------------------------------------------------------------------------------------------------

OptionCheck check_compile_options(std::span<const std::string> tokens, std::string_view config) {
  static constexpr std::array<std::string_view, 7> kAll = {"/std:c++20", "/permissive-", "/utf-8", "/W4",
                                                           "/EHsc", "/fp:precise", "/Zc:__cplusplus"};
  static constexpr std::array<std::string_view, 2> kRelease = {"/O2", "/MT"};
  static constexpr std::array<std::string_view, 12> kForbidden = {
      "/fp:fast", "/fp:contract", "/fp:strict", "/fp:except", "/Qpar", "/Qfast_transcendentals",
      "/openmp", "/openmp:llvm", "/openmp:experimental", "/GL", "/MD", "/MDd"};
  static constexpr std::array<std::string_view, 2> kForbiddenPrefixes = {"/arch:", "/favor:"};

  OptionCheck r;
  for (const std::string& t : tokens) {
    std::string tok = t;
    if (!tok.empty() && tok.front() == '-') tok.front() = '/';
    if (starts_with(tok, "/D") || starts_with(tok, "/I") || starts_with(tok, "/external:I")) continue;
    r.o.push_back(std::move(tok));
  }
  const auto has = [&](std::string_view t) { return std::find(r.o.begin(), r.o.end(), t) != r.o.end(); };
  for (const std::string_view t : kAll)
    if (!has(t)) r.missing.emplace_back(t);
  if (config == "Release") {
    for (const std::string_view t : kRelease)
      if (!has(t)) r.missing.emplace_back(t);
  }
  for (const std::string& t : r.o) {
    const bool listed = std::find(kForbidden.begin(), kForbidden.end(), t) != kForbidden.end();
    const bool prefixed = std::any_of(kForbiddenPrefixes.begin(), kForbiddenPrefixes.end(),
                                      [&](std::string_view p) { return starts_with(t, p); });
    if (listed || prefixed) r.forbidden.push_back(t);
  }
  return r;
}

std::vector<std::string> split_options(std::string_view s) {
  std::vector<std::string> out;
  std::size_t i = 0;
  while (i < s.size()) {
    while (i < s.size() && s[i] == ' ') ++i;
    const std::size_t from = i;
    while (i < s.size() && s[i] != ' ') ++i;
    if (i > from) out.emplace_back(s.substr(from, i - from));
  }
  return out;
}

// ---- EQ-02-001 of the deployed copy ---------------------------------------------------------------------------------

std::optional<std::string> deployed_registry_hash(const fs::path& deploy_root, std::string* error) {
  const fs::path dir = deploy_root / "registry";
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) {
    if (error != nullptr) *error = "the deployment has no folder registry";
    return std::nullopt;
  }
  // The input set F of Algorithm 2.7: every *.toml below registry/ except registry/status/, keyed by
  // "registry/<relative path>".
  std::vector<fs::path> paths;
  for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->is_regular_file(ec) && it->path().extension() == ".toml") paths.push_back(it->path());
  }
  if (ec) {
    if (error != nullptr) *error = "cannot list the folder registry";
    return std::nullopt;
  }
  std::vector<regtool::InputFile> inputs;
  for (const fs::path& p : paths) {
    const std::string rel = generic_u8(fs::relative(p, dir, ec));
    if (ec || rel.rfind("status/", 0) == 0) continue;
    regtool::InputFile f{"registry/" + rel, std::string()};
    if (!read_file(p, f.bytes)) {
      if (error != nullptr) *error = "cannot read " + f.path;
      return std::nullopt;
    }
    inputs.push_back(std::move(f));
  }
  std::vector<regtool::ParsedFile> parsed;
  std::vector<regtool::Problem> problems;
  regtool::parse_files(inputs, parsed, problems);
  if (!problems.empty()) {
    if (error != nullptr) *error = problems.front().where + ": " + problems.front().message;
    return std::nullopt;
  }
  const regtool::Blob blob = regtool::registry_blob(parsed);
  if (!blob.ok) {
    if (error != nullptr) *error = "JCS refused a value of the deployed registry";
    return std::nullopt;
  }
  return blob.hash_hex;
}

}  // namespace sim::app::verify
