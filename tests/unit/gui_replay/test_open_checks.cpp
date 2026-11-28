// SPDX-License-Identifier: MIT
// REQ-LOG-027 / TST-LOG-027 (CH12 12.11.4): the golden L2+ folder opens; (a) DONE deleted, (b) one manifest byte
// changed, (c) one looks.csv byte changed, (d) schemas.csv.looks = 2.0 with DONE's manifest_sha256 corrected, (e) an L1
// run folder are refused, each with its reason. Plus the other refusals of the four checks.
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

#include "gui/model/strings.hpp"
#include "gui/replay/open_checks.hpp"
#include "gui/replay/replay_service.hpp"
#include "gui/replay/run_files.hpp"
#include "replay_test_util.hpp"

using namespace sim::gui;
using namespace sim::gui::replay;
using namespace replay_test;
namespace fid = sim::core::file_id;

namespace {

const sim::serial::JsonSchema& schema() {
  static const sim::serial::JsonSchema s = [] {
    std::string err;
    std::optional<sim::serial::JsonSchema> c = embedded_manifest_schema(&err);
    if (!c) throw std::runtime_error(err);
    return *c;
  }();
  return s;
}

OpenError check(const fs::path& dir) {
  RunFolder rf;
  return check_run_folder(dir, schema(), rf);
}

fs::path golden(std::string_view name) {
  const fs::path d = fresh_dir(name);
  FinishSpec spec;
  spec.config_toml = minimal_config(4'000'000);
  spec.scenario_toml = minimal_scenario();
  write_tv_log_004_folder(d, spec);
  return d;
}

}  // namespace

TEST_CASE("TST-LOG-027: the golden L3 folder (TV-LOG-004 files) opens with every file in memory",
          "[gui_replay][REQ-LOG-027]") {
  const fs::path d = golden("golden");
  RunFolder rf;
  const OpenError e = check_run_folder(d, schema(), rf);
  INFO(to_token(e.reason) << " " << e.file << " " << e.detail);
  REQUIRE(e.ok());
  CHECK(rf.manifest_hash == sha256_hex(read_file(d / "manifest.json")));
  CHECK(rf.level == sim::log::LogLevel::L3);
  CHECK(rf.done_status == "OK");
  std::size_t n_csv = 0;
  for (const std::optional<std::string>& c : rf.csv) n_csv += c.has_value() ? 1 : 0;
  CHECK(n_csv == sim::core::records::log_schemas().size());
  for (const sim::core::records::FileSchema& s : sim::core::records::log_schemas()) {
    CHECK(rf.csv[s.id] == read_data("tv_log_004/" + std::string(s.file)));
  }
  CHECK(rf.config_toml == minimal_config(4'000'000));
}

TEST_CASE("TST-LOG-027 (a) - (e): each tampered folder is refused with its reason", "[gui_replay][REQ-LOG-027]") {
  SECTION("(a) DONE deleted") {
    const fs::path d = golden("tamper_a");
    fs::remove(d / "DONE");
    CHECK(check(d).reason == OpenFailure::NO_DONE);
  }
  SECTION("(b) one byte of manifest.json changed") {
    const fs::path d = golden("tamper_b");
    flip_byte(d / "manifest.json", 40);
    CHECK(check(d).reason == OpenFailure::MANIFEST_HASH);
  }
  SECTION("(c) one byte of looks.csv changed") {
    const fs::path d = golden("tamper_c");
    flip_byte(d / "looks.csv", 900);
    const OpenError e = check(d);
    CHECK(e.reason == OpenFailure::FILE_HASH);
    CHECK(e.file == "looks.csv");
  }
  SECTION("(d) schemas.csv.looks = 2.0 and DONE's manifest_sha256 corrected") {
    const fs::path d = golden("tamper_d");
    edit_manifest(d, [](sim::serial::Value& m) {
      m.find("schemas")->find("csv")->set("looks", sim::serial::Value::string("2.0"));
    });
    const OpenError e = check(d);
    CHECK(e.reason == OpenFailure::SCHEMA_MAJOR);
    CHECK(e.file == "looks.csv");
    CHECK(e.detail == "2.0");
  }
  SECTION("(e) an L1 run folder") {
    const fs::path d = fresh_dir("tamper_e");
    FolderWriter w(d);
    for (const sim::core::FileId f : {fid::kSummary, fid::kQuant, fid::kTargets, fid::kTracks, fid::kEvents, fid::kEvalEvents}) {
      w.raw(f, read_data("tv_log_004/" + std::string(sim::core::records::log_schema(f)->file)));
    }
    FinishSpec spec;
    spec.level = "L1";
    spec.config_toml = minimal_config(4'000'000);
    spec.scenario_toml = minimal_scenario();
    w.finish(spec);
    const OpenError e = check(d);
    CHECK(e.reason == OpenFailure::LEVEL);
    CHECK(e.detail == "L1");
    // The reason is shown: "replay needs a log level of L2 or higher" (12.11.4).
    Strings en{};
    ReplayService svc(en);
    CHECK_FALSE(svc.open_run(utf8(d)));
    CHECK(svc.last_error() == utf8(d) + "\nThis run used Recording level L1. To replay, run the scenario again at Recording level L2 or L3.");
  }
}

TEST_CASE("open checks: the other refusals of CH12 12.11.4", "[gui_replay][REQ-LOG-027]") {
  SECTION("not a folder") { CHECK(check(fresh_dir("nf") / "nothing").reason == OpenFailure::NOT_A_FOLDER); }
  SECTION("REJECTED run") {
    const fs::path d = fresh_dir("rejected");
    FolderWriter w(d);
    w.touch(fid::kSummary);
    FinishSpec spec;
    spec.status = "REJECTED";
    spec.config_toml = minimal_config(4'000'000);
    spec.scenario_toml = minimal_scenario();
    w.finish(spec);
    CHECK(check(d).reason == OpenFailure::REJECTED);
  }
  SECTION("DONE not in the three-line form") {
    const fs::path d = golden("done_form");
    const std::string done = read_file(d / "DONE");
    write_file(d / "DONE", done.substr(0, done.size() - 1));  // last LF missing
    const auto unterminated = check(d);
    CHECK(unterminated.reason == OpenFailure::DONE_FORMAT);
    CHECK(unterminated.file == "DONE");
    CHECK(unterminated.detail == "DONE is damaged (the last line is incomplete).");
    write_file(d / "DONE", "status=OK\n");
    CHECK(check(d).detail == "DONE is damaged (expected 3 lines, found 1).");
    write_file(d / "DONE", "status=FINE\n" + done.substr(done.find('\n') + 1));
    CHECK(check(d).detail == "DONE is damaged (line 1 has an unrecognized run status).");
    // CH12 12.1.3: result_hash is 64 lowercase hex digits for a run that is not REJECTED; the retired 16-digit form,
    // upper-case digits and an empty hash are refused even with a correct manifest hash.
    const std::string manifest_line = done.substr(done.find("manifest_sha256="));
    for (const std::string hash : {std::string("0123456789abcdef"), std::string(64, 'A'), std::string()}) {
      INFO("result_hash=" << hash);
      write_file(d / "DONE", "status=OK\nresult_hash=" + hash + "\n" + manifest_line);
      const auto invalid_hash = check(d);
      CHECK(invalid_hash.reason == OpenFailure::DONE_FORMAT);
      CHECK(invalid_hash.detail == "DONE is damaged (the result hash is invalid).");
    }
    write_file(d / "DONE", "status=OK\nresult_hash=" + std::string(64, 'a') + "\n" + manifest_line);
    CHECK(check(d).reason == OpenFailure::DONE_MANIFEST);   // well formed, but not the manifest's result hash
    write_file(d / "DONE", done);
    CHECK(check(d).ok());
  }
  SECTION("strict DONE parser (CH12 12.1.3) shared by REPLAY, COMPARE and RESULTS") {
    const std::string m(64, '0');
    const std::string h(64, 'f');
    const std::optional<DoneLines> ok =
        parse_done("status=ABORT_USER\nresult_hash=" + h + "\nmanifest_sha256=" + m + "\n");
    REQUIRE(ok.has_value());
    CHECK(ok->status == "ABORT_USER");
    CHECK(ok->result_hash == h);
    CHECK(ok->manifest_sha256 == m);
    const std::optional<DoneLines> rej = parse_done("status=REJECTED\nresult_hash=\nmanifest_sha256=" + m + "\n");
    REQUIRE(rej.has_value());
    CHECK(rej->result_hash.empty());
    CHECK_FALSE(parse_done("status=REJECTED\nresult_hash=" + h + "\nmanifest_sha256=" + m + "\n").has_value());
    CHECK_FALSE(parse_done("status=OK\nresult_hash=" + h.substr(0, 16) + "\nmanifest_sha256=" + m + "\n").has_value());
    CHECK_FALSE(parse_done("status=OK\nresult_hash=" + h + "\nmanifest_sha256=" + m.substr(1) + "\n").has_value());
    CHECK_FALSE(parse_done("status=OK\nresult_hash=" + h + "\nmanifest_sha256=" + m).has_value());
    CHECK_FALSE(parse_done("status=OK\nresult_hash=" + h + "\nmanifest_sha256=" + m + "\nx=1\n").has_value());
    CHECK_FALSE(parse_done("result_hash=" + h + "\nstatus=OK\nmanifest_sha256=" + m + "\n").has_value());
  }
  SECTION("DONE contradicting the manifest it authenticates (CH12 12.1.3, 12.7.1)") {
    const fs::path d = golden("done_manifest");
    const std::string done = read_file(d / "DONE");
    const std::size_t digit = done.find("result_hash=") + std::string_view("result_hash=").size();
    std::string altered = done;   // one lowercase hex digit of result_hash changed; manifest.json and its SHA untouched
    altered[digit] = altered[digit] == 'a' ? 'b' : 'a';
    write_file(d / "DONE", altered);
    OpenError e = check(d);
    CHECK(e.reason == OpenFailure::DONE_MANIFEST);
    CHECK(e.file == "DONE");
    CHECK(e.detail == "/results/result_hash");
    Strings en{};
    ReplayService svc(en);
    CHECK_FALSE(svc.open_run(utf8(d)));
    CHECK(svc.last_error() == utf8(d) + "\nDONE and the run record disagree about the outcome or its result hash. Restore both files from the same run or run the scenario again.");
    write_file(d / "DONE", "status=ABORT_USER" + done.substr(done.find('\n')));   // manifest run.status is OK
    e = check(d);
    CHECK(e.reason == OpenFailure::DONE_MANIFEST);
    CHECK(e.detail == "/run/status");
    write_file(d / "DONE", done);
    CHECK(check(d).ok());
  }
  SECTION("done_contradiction: the REJECTED null case (CH12 12.7.5: results is null exactly for REJECTED)") {
    // The check REPLAY, COMPARE, RESULTS and the campaign aggregation share (sim::log::done_contradiction).
    sim::serial::JsonParseResult m = sim::serial::parse_json(read_data("tv_log_006_manifest.json"));
    REQUIRE(m.ok);
    const std::string hash = m.value.find("results")->find("result_hash")->as_string();
    const std::string sha(64, '0');
    CHECK_FALSE(sim::log::done_contradiction(DoneLines{"OK", hash, sha}, m.value).has_value());
    m.value.find("run")->set("status", sim::serial::Value::string("REJECTED"));
    CHECK(sim::log::done_contradiction(DoneLines{"REJECTED", "", sha}, m.value) == "/results");   // results not null
    m.value.set("results", sim::serial::Value::null());
    CHECK_FALSE(sim::log::done_contradiction(DoneLines{"REJECTED", "", sha}, m.value).has_value());
    m.value.erase("results");                                        // no member results: 12.7.5 writes it as null
    CHECK(sim::log::done_contradiction(DoneLines{"REJECTED", "", sha}, m.value) == "/results");
    m.value.set("results", sim::serial::Value::null());
    m.value.find("run")->set("status", sim::serial::Value::string("OK"));
    CHECK(sim::log::done_contradiction(DoneLines{"OK", hash, sha}, m.value) == "/results");        // OK without results
  }
  SECTION("manifest.json missing") {
    const fs::path d = golden("no_manifest");
    fs::remove(d / "manifest.json");
    CHECK(check(d).reason == OpenFailure::NO_MANIFEST);
  }
  SECTION("manifest that is not JSON, DONE corrected") {
    const fs::path d = golden("bad_json");
    edit_manifest(d, [](sim::serial::Value&) {});
    std::string m = read_file(d / "manifest.json");
    m.insert(1, "x");
    write_file(d / "manifest.json", m);
    const std::string done = read_file(d / "DONE");
    write_file(d / "DONE", done.substr(0, done.find("manifest_sha256=")) + "manifest_sha256=" + sha256_hex(m) + "\n");
    CHECK(check(d).reason == OpenFailure::MANIFEST_JSON);
  }
  SECTION("manifest that fails the schema, DONE corrected") {
    const fs::path d = golden("bad_schema");
    edit_manifest(d, [](sim::serial::Value& m) { m.erase("plugin_api"); });
    const OpenError e = check(d);
    CHECK(e.reason == OpenFailure::MANIFEST_SCHEMA);
  }
  SECTION("a file of the minimum L2 set not in log.files") {
    const fs::path d = golden("file_set");
    edit_manifest(d, [](sim::serial::Value& m) {
      sim::serial::Array& files = m.find("log")->find("files")->as_array();
      std::erase_if(files, [](const sim::serial::Value& f) { return f.find("path")->as_string() == "truth.csv"; });
    });
    const OpenError e = check(d);
    CHECK(e.reason == OpenFailure::FILE_SET);
    CHECK(e.file == "truth.csv");
    Strings en;
    ReplayService service(en);
    REQUIRE_FALSE(service.open_run(utf8(d)));
    CHECK(service.last_error() == utf8(d) + "\nThe run record does not list truth.csv. Restore the original run folder or run the scenario again.");
  }
  SECTION("a listed file missing") {
    const fs::path d = golden("file_missing");
    fs::remove(d / "updates.csv");
    const OpenError e = check(d);
    CHECK(e.reason == OpenFailure::FILE_MISSING);
    CHECK(e.file == "updates.csv");
  }
  SECTION("a log.files path that leaves the folder") {
    const fs::path d = golden("file_escape");
    edit_manifest(d, [](sim::serial::Value& m) {
      m.find("log")->find("files")->as_array().front().set("path", sim::serial::Value::string("../x.csv"));
    });
    CHECK(check(d).reason == OpenFailure::FILE_MISSING);
  }
  SECTION("log.files[].schema with another MAJOR") {
    const fs::path d = golden("entry_major");
    edit_manifest(d, [](sim::serial::Value& m) {
      for (sim::serial::Value& f : m.find("log")->find("files")->as_array()) {
        if (f.find("path")->as_string() == "events.csv") f.set("schema", sim::serial::Value::string("3.1"));
      }
    });
    const OpenError e = check(d);
    CHECK(e.reason == OpenFailure::SCHEMA_MAJOR);
    CHECK(e.file == "events.csv");
  }
  SECTION("config.resolved.toml missing or changed") {
    const fs::path d = golden("config_file");
    write_file(d / "config.resolved.toml", "[run]\nend_us = 1\n");
    CHECK(check(d).reason == OpenFailure::CONFIG_FILE);
    fs::remove(d / "config.resolved.toml");
    CHECK(check(d).reason == OpenFailure::CONFIG_FILE);
  }
  SECTION("check (5): a resolved file without its config.files entry, the file kept and DONE corrected") {
    for (const std::string name : {std::string("scenario.resolved.toml"), std::string("config.resolved.toml")}) {
      INFO(name);
      const fs::path d = golden("config_entry_" + name.substr(0, name.find('.')));
      edit_manifest(d, [&name](sim::serial::Value& m) {
        sim::serial::Array& files = m.find("config")->find("files")->as_array();
        std::erase_if(files, [&name](const sim::serial::Value& f) { return f.find("path")->as_string() == name; });
      });
      const OpenError e = check(d);
      CHECK(e.reason == OpenFailure::CONFIG_FILE);
      CHECK(e.file == name);
    }
  }
}

TEST_CASE("open checks: version_major and the message keys", "[gui_replay]") {
  CHECK(version_major("1.0") == 1u);
  CHECK(version_major("12.3") == 12u);
  CHECK_FALSE(version_major("1").has_value());
  CHECK_FALSE(version_major("1.").has_value());
  CHECK_FALSE(version_major("a.1").has_value());
  CHECK(message_key(OpenFailure::LEVEL) == "replay.error.level");
  CHECK(to_token(OpenFailure::SCHEMA_MAJOR) == "SCHEMA_MAJOR");
  CHECK(message_key(OpenFailure::DONE_MANIFEST) == "replay.error.done_manifest");
  CHECK(to_token(OpenFailure::DONE_MANIFEST) == "DONE_MANIFEST");
}
