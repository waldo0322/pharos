// SPDX-License-Identifier: MIT
// The MANIFEST tree (CH13 13.2.14): document order, subtree ends, paths (dotted members, [i] elements, quoted names),
// copy value (scalars as in the file, containers as CH12 12.2.3 JSON) and copy path, path search, ancestors, and the
// validation array as 13.3.4 message rows.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "core/serial/json.hpp"
#include "gui/panels/results/json_tree.hpp"
#include "unit/gui_results/results_fixture.hpp"

using namespace sim::gui::results;
namespace ser = sim::serial;

namespace {

JsonTree tree_of(std::string_view text) {
  ser::JsonParseResult p = ser::parse_json(text);
  REQUIRE(p.ok);
  return JsonTree(std::move(p.value));
}

std::size_t node_of(const JsonTree& t, std::string_view path) {
  for (std::size_t i = 0; i < t.nodes().size(); ++i) {
    if (t.nodes()[i].path == path) return i;
  }
  FAIL("no node " << path);
  return 0;
}

}  // namespace

TEST_CASE("JsonTree: nodes in document order with paths and subtree ends", "[gui_results][manifest]") {
  const JsonTree t = tree_of(R"({"run": {"status": "OK", "run_index": 7, "stop": null},
    "flags": {"exploratory_reasons": ["ORACLE", "REFERENCE_CHANGED"]},
    "models": [{"id": "MDL-RAD-LINK-v1", "params": {"radar.omega0_db": 257.6, "a-b": true}}],
    "$schema": "urn:x", "x": 1e-07})");
  std::vector<std::string> paths;
  for (const JsonNode& n : t.nodes()) paths.push_back(n.path);
  CHECK(paths == std::vector<std::string>{"",
                                          "run",
                                          "run.status",
                                          "run.run_index",
                                          "run.stop",
                                          "flags",
                                          "flags.exploratory_reasons",
                                          "flags.exploratory_reasons[0]",
                                          "flags.exploratory_reasons[1]",
                                          "models",
                                          "models[0]",
                                          "models[0].id",
                                          "models[0].params",
                                          "models[0].params[\"radar.omega0_db\"]",
                                          "models[0].params[\"a-b\"]",
                                          "$schema",
                                          "x"});
  const std::span<const JsonNode> n = t.nodes();
  CHECK(n[0].end == n.size());
  CHECK(n[node_of(t, "run")].end == node_of(t, "flags"));
  CHECK(n[node_of(t, "run")].size == 3);
  CHECK(n[node_of(t, "flags.exploratory_reasons")].size == 2);
  CHECK(n[node_of(t, "flags.exploratory_reasons[1]")].label == "[1]");
  CHECK(n[node_of(t, "run.status")].depth == 2);
  CHECK(n[node_of(t, "models[0].params[\"a-b\"]")].label == "a-b");
}

TEST_CASE("JsonTree copy texts: values as in the file, containers as JSON, paths", "[gui_results][manifest]") {
  const JsonTree t = tree_of(R"({"run": {"status": "OK", "master_seed": "20261023", "run_index": 7, "stop": null},
    "f": 0.1, "g": 1e-07, "h": 100, "b": false, "list": [1, "two"]})");
  CHECK(t.copy_value(node_of(t, "run.status")) == "OK");
  CHECK(t.value_text(node_of(t, "run.status")) == "\"OK\"");
  CHECK(t.copy_value(node_of(t, "run.master_seed")) == "20261023");
  CHECK(t.value_text(node_of(t, "run.master_seed")) == "\"20261023\"");   // a decimal string, not a number
  CHECK(t.copy_value(node_of(t, "run.run_index")) == "7");
  CHECK(t.copy_value(node_of(t, "run.stop")) == "null");
  CHECK(t.copy_value(node_of(t, "f")) == "0.1");
  CHECK(t.copy_value(node_of(t, "g")) == "1e-07");
  CHECK(t.copy_value(node_of(t, "h")) == "100");
  CHECK(t.copy_value(node_of(t, "b")) == "false");
  CHECK(t.copy_value(node_of(t, "list")) == "[\n  1,\n  \"two\"\n]");
  CHECK(t.value_text(node_of(t, "list")) == "[2]");
  CHECK(t.value_text(node_of(t, "run")) == "{4}");
  CHECK(t.copy_value(node_of(t, "run")).rfind("{\n  \"status\": \"OK\",", 0) == 0);
  CHECK(t.copy_path(node_of(t, "list[1]")) == "list[1]");
  CHECK(path_member("", "a") == "a");
  CHECK(path_member("a", "b_c") == "a.b_c");
  CHECK(path_member("a", "x.y") == "a[\"x.y\"]");
  CHECK(path_member("a", "q\"t") == "a[\"q\\\"t\"]");
  CHECK(path_member("", "1st") == "[\"1st\"]");
  CHECK(path_element("a", 12) == "a[12]");
}

TEST_CASE("JsonTree search and ancestors", "[gui_results][manifest]") {
  const JsonTree t = tree_of(R"({"tool": {"code": {"commit": "0123abc", "dirty": true}}, "log": {"level": "L1"}})");
  const std::vector<std::size_t> commit = t.search("COMMIT", 10);
  REQUIRE(commit.size() == 1);
  CHECK(t.nodes()[commit[0]].path == "tool.code.commit");
  CHECK(t.search("0123", 10) == commit);            // by value too
  CHECK(t.search("code", 10).size() == 3);          // tool.code and its two members
  CHECK(t.search("code", 2).size() == 2);           // the limit
  CHECK(t.search("", 10).empty());
  CHECK(t.search("nothing", 10).empty());
  std::vector<std::string> anc;
  for (const std::size_t a : t.ancestors(commit[0])) anc.push_back(t.nodes()[a].path);
  CHECK(anc == std::vector<std::string>{"", "tool", "tool.code"});
  CHECK(t.ancestors(0).empty());
}

TEST_CASE("Validation array as 13.3.4 message rows (class <- code, path <- key, text <- message)",
          "[gui_results][manifest]") {
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("tree_validation"));
  ser::JsonParseResult p = ser::parse_json(run.manifest);
  REQUIRE(p.ok);
  const std::vector<sim::gui::ValidationMessage> v = validation_rows(p.value);
  REQUIRE(v.size() == 2);
  CHECK(v[0].cls == "W-CFGINACTIVE");
  CHECK(v[0].rule == "CFG_INACTIVE_KEY");
  CHECK(v[0].source == "-");
  CHECK(v[0].path == "search.dwells_per_frame");
  CHECK(v[0].value == "-");
  CHECK(v[0].text.rfind("W-CFGINACTIVE CFG_INACTIVE_KEY", 0) == 0);
  CHECK(v[1].cls == "W-HIGHLOAD");
  CHECK(v[1].path == "-");   // key null
  CHECK(validation_rows(ser::Value::object()).empty());
  // The whole sample manifest: every node's copy path finds it again, and the tree ends where the document ends.
  const JsonTree t(std::move(p.value));
  CHECK(t.nodes().size() > 300);
  CHECK(t.nodes()[0].end == t.nodes().size());
  CHECK(t.copy_value(node_of(t, "results.result_hash")) == run.result_hash);
  CHECK(t.copy_value(node_of(t, "validation[1].key")) == "null");
}
