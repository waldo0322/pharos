// SPDX-License-Identifier: MIT
// tests/unit/registry/test_regtool_fields.cpp: the field rules of CH02 2.8.1 and registry/deviations.toml, the cross checks
// of Algorithm 2.7, on a small hand-written registry and on the committed registry of this repository. Every
// registry sim_regtool accepts must also load in the executable's reader (CH02 2.8.2).
// The format is that of 2.8.1: status ACTIVE, DEFERRED or DEPRECATED (used_if on ACTIVE entries only),
// a class on variants and params (CH00 0.6.3), a layer on every param (CH00 0.7).
#include <catch2/catch_test_macros.hpp>

#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "core/hash/sha256.hpp"
#include "core/registry/embedded.hpp"
#include "core/registry/ids.hpp"
#include "core/registry/registry.hpp"
#include "regtool.hpp"
#include "builtin_entries.hpp"

using sim::regtool::InputFile;
using sim::regtool::ParsedFile;
using sim::regtool::Problem;

namespace {

constexpr std::string_view kRegistry = R"toml([meta]
kind = "REGISTRY"
format_version = "1.0"
area = "RAD"

[[entry]]
id = "MDL-RAD-DWELL-v1"
version = 1
title = "Dwell length, dwell-set size and set interval"
area = "RAD"
role = "WORLD"
result_impact = "RESULT"
status = "ACTIVE"
basis = "SOURCE"
deviation = ["PRM-604", "PRM-605"]
adr = ["ADR-0021", "ADR-9014"]
default_variant = "BLAIR"
used_if = "always"
chapter = "CH06"
domain = "k in [1, 5]; otherwise E-CFG"
numeric = ["NONE"]
rng = []
validation = { tv = ["TV-RAD-006"], tst = ["TST-RAD-004"] }
approx = "none"
code = ["src/world/radar/dwell.cpp"]
equations = ["EQ-06-012"]
citations = ["blair1996tr, p. 2-1"]

  [[entry.variant]]
  name = "BLAIR"
  source = "blair1996tr, p. 2-1"
  tag = "P"
  implemented = true
  class = "STANDARD"

  [[entry.variant]]
  name = "FIXED"
  source = "ADR-0021"
  tag = "A"
  implemented = false
  class = "VALIDATION"

  [[entry.param]]
  key = "radar.dwell_time_us"
  symbol = "t_d"
  meaning_en = "radar time of one dwell"
  unit = "us"
  type = "int64"
  default = 1000
  range = "1000"
  source = "blair1996tr, p. 2-1, p. 6-1"
  tag = "P"
  layer = "REFERENCE"
  card = true
  scope = "GLOBAL"
  files = ["SCENARIO", "PRESET", "CAMPAIGN-SET", "CLI"]
  item = ["MDL-RAD-DWELL-v1"]
  variants = ["*"]
  since = "1.0"
  doc = "CH06"

  [[entry.param]]
  key = "radar.gain_lin"
  meaning_en = "antenna gain"
  unit = "-"
  type = "float64"
  default = 4752.0
  range = "4752.0"
  tag = "P"
  layer = "REFERENCE"
  class = "EXPERIMENTAL"
  scope = "GLOBAL"
  files = ["SCENARIO"]
  item = ["MDL-RAD-DWELL-v1"]
  variants = ["BLAIR"]
  len = "1-2"
  since = "1.0"
  doc = "CH06"

[[entry]]
id = "MDL-RAD-SOJ-v1"
version = 1
title = "Stand-off jammer"
area = "RAD"
role = "WORLD"
result_impact = "RESULT"
status = "DEFERRED"
basis = "DESIGN"
deviation = []
adr = []
default_variant = "STANDARD"
chapter = "CH06"
domain = "none"
numeric = ["NONE"]
rng = []
validation = { tv = [], tst = [] }
approx = "none"
code = ["src/world/radar/soj.cpp"]
equations = []
citations = []

  [[entry.variant]]
  name = "STANDARD"
  tag = "A"
  implemented = false
)toml";

constexpr std::string_view kSchema = R"toml([meta]
format_version = "1.0"

[[element]]
path = "radar.dwell_time_us"
scope = "GLOBAL"
type = "int64"
unit = "us"
default = 1000
range = "1000"
item = ["MDL-RAD-DWELL-v1"]
variants = ["*"]
files = ["SCENARIO", "PRESET", "CAMPAIGN-SET", "CLI"]
layer = "REFERENCE"
since = "1.0"
doc = "CH06"

[[element]]
path = "radar.gain_lin"
scope = "GLOBAL"
type = "float64"
unit = "-"
default = 4752.0
range = "4752.0"
len = "1-2"
item = ["MDL-RAD-DWELL-v1"]
variants = ["BLAIR"]
files = ["SCENARIO"]
layer = "REFERENCE"
class = "EXPERIMENTAL"
since = "1.0"
doc = "CH06"

[[element]]
path = "target.kind"
scope = "TARGET"
type = "enum{BLAIR-PRESET, AIRCRAFT-SEGMENTS, AIRCRAFT-RANDOM}"
unit = "-"
range = ""
)toml";

constexpr std::string_view kAlgHead = R"toml([meta]
kind = "REGISTRY"
format_version = "1.0"
area = "ALG"
)toml";

constexpr std::string_view kEdf = R"toml(
[[entry]]
id = "ALG-EDF-v1"
version = 1
title = "Static-period NP-EDF (plain EDF)"
area = "ALG"
role = "CONTROL"
result_impact = "RESULT"
status = "ACTIVE"
basis = "DESIGN"
deviation = []
adr = ["ADR-0011"]
default_variant = "STATIC"
used_if = "plugin ALG-EDF-v1"
layers = ["L1"]
chapter = "CH09"
domain = "periods in [100000, 10000000] us"
numeric = ["NONE"]
rng = []
validation = { tv = ["TV-ALG-001"], tst = ["TST-ALG-006"] }
approx = "none"
code = ["src/plugins/edf/edf.cpp"]
equations = ["EQ-09-001"]
citations = ["jeffay1991nonpreemptive, sec. 4, p. 5"]

  [[entry.variant]]
  name = "STATIC"
  tag = "A"
  implemented = true
  class = "STANDARD"
)toml";

// The example extension entry matches registry/alg.toml.
constexpr std::string_view kClassFp = R"toml(
[[entry]]
id = "ALG-EXT-CLASSFP-v1"
version = 1
title = "Fixed priority by class weight, NP-EDF within one weight (example)"
area = "ALG"
role = "CONTROL"
result_impact = "RESULT"
status = "ACTIVE"
basis = "DESIGN"
deviation = []
adr = ["EXT:rule"]
default_variant = "STANDARD"
used_if = "plugin ALG-EXT-CLASSFP-v1"
layers = ["L2"]
chapter = "EXT"
domain = "job weights in (0, 100]; every key is finite"
numeric = ["NONE"]
rng = []
validation = { tv = [], tst = ["TST-SYS-011"] }
approx = "none"
code = ["src/plugins/ext_classfp/ext_classfp.cpp"]
equations = []
citations = []

  [[entry.variant]]
  name = "STANDARD"
  source = "EXT:rule"
  tag = "A"
  implemented = true
  class = "STANDARD"
)toml";

// A TARGET-scope key of the radar entry (element-scope conditions, CH10 10.1.6a).
constexpr std::string_view kTargetParam = R"toml(
  [[entry.param]]
  key = "target.rcs_mean_m2"
  unit = "m2"
  type = "float64"
  range = "(0, inf)"
  layer = "SCENARIO"
  scope = "TARGET"
  files = ["SCENARIO"]
  item = ["MDL-RAD-DWELL-v1"]
  variants = ["*"]
  required_if = "key kind = AIRCRAFT-SEGMENTS"
  since = "1.0"
  doc = "CH06"
)toml";

constexpr std::string_view kTargetElement = R"toml(
[[element]]
path = "target.rcs_mean_m2"
scope = "TARGET"
type = "float64"
unit = "m2"
range = "(0, inf)"
item = ["MDL-RAD-DWELL-v1"]
variants = ["*"]
required_if = "key kind = AIRCRAFT-SEGMENTS"
files = ["SCENARIO"]
layer = "SCENARIO"
since = "1.0"
doc = "CH06"
)toml";

constexpr std::string_view kDevHead = "[meta]\nformat_version = \"1.0\"\nkind = \"DEVIATIONS\"\n\n";
constexpr std::string_view kPrm =
    "[[prm]]\nid = \"PRM-604\"\nstatus = \"ACTIVE\"\ncategory = \"DIFFERS\"\ntitle = \"Dwell length restored\"\n"
    "sources = [\"blair1996tr p. 2-1\"]\nmodels = [\"MDL-RAD-DWELL-v1\"]\nadr = [\"ADR-0021\"]\ntv = [\"TV-RAD-006\"]\n"
    "revert = [\"MDL-RAD-DWELL-v1:FIXED\", \"radar.dwell_time_us = 1000\"]\nimpact = \"none measured\"\n\n"
    "  [[prm.applies_when]]\n  model = \"MDL-RAD-DWELL-v1\"\n  variant = [\"BLAIR\"]\n\n"
    "  [[prm.applies_when]]\n  model = \"MDL-RAD-DWELL-v1\"\n  key = \"radar.dwell_time_us\"\n  in = [1000]\n\n"
    "[[prm]]\nid = \"PRM-605\"\nstatus = \"MERGED\"\nmerged_into = \"PRM-604\"\nmodels = []\n";

std::string replace_once(std::string_view s, std::string_view from, std::string_view to) {
  std::string out(s);
  const auto p = out.find(from);
  REQUIRE(p != std::string::npos);
  out.replace(p, from.size(), to);
  return out;
}

struct Outcome {
  std::vector<Problem> problems;
  std::vector<ParsedFile> parsed;
  bool threw = false;
};

// Problems of the files against the schema text; check_registry must not throw.
Outcome check(const std::vector<InputFile>& files, std::string_view schema = kSchema,
              const std::vector<std::string>& plugins = {}) {
  Outcome o;
  sim::regtool::parse_files(files, o.parsed, o.problems);
  REQUIRE(o.problems.empty());
  auto s = sim::serial::parse_toml(schema);
  REQUIRE(s.ok());
  try {
    sim::regtool::check_registry(o.parsed, &s.root, plugins, o.problems);
  } catch (const std::exception&) {
    o.threw = true;
  }
  return o;
}

std::vector<InputFile> files_of(std::string_view rad, std::string_view alg = {}) {
  return {{"registry/rad.toml", std::string(rad)},
          {"registry/alg.toml", alg.empty() ? std::string(kAlgHead) + std::string(kEdf) : std::string(alg)}};
}

std::vector<Problem> problems_of(std::string_view rad, std::string_view schema = kSchema,
                                 const std::vector<std::string>& plugins = {}, std::string_view alg = {}) {
  return check(files_of(rad, alg), schema, plugins).problems;
}

bool mentions(const std::vector<Problem>& ps, std::string_view text) {
  for (const Problem& p : ps) {
    if (p.message.find(text) != std::string::npos || p.where.find(text) != std::string::npos) return true;
  }
  return false;
}

std::string lines(const std::vector<Problem>& ps) {
  std::string s;
  for (const Problem& p : ps) s += p.where + ": " + p.message + "\n";
  return s;
}

// What the executable's reader says about the blob sim_regtool makes from the files.
std::string reader_verdict(const std::vector<ParsedFile>& parsed) {
  const auto blob = sim::regtool::registry_blob(parsed);
  sim::core::registry::LoadError err;
  const auto reg = sim::core::registry::Registry::from_jcs(blob.jcs, blob.hash_hex, &err);
  return reg ? std::string("loads") : "load fails at " + err.path + ": " + err.message;
}

std::string read(const std::filesystem::path& p) {
  std::ifstream f(p, std::ios::binary);
  REQUIRE(f);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

}  // namespace

TEST_CASE("sim_regtool accepts a registry that follows CH02 2.8.1, and the reader loads it", "[registry][regtool]") {
  const Outcome o = check(files_of(kRegistry));
  INFO(lines(o.problems));
  CHECK(o.problems.empty());
  CHECK(reader_verdict(o.parsed) == "loads");
}

TEST_CASE("sim_regtool field rules and cross checks fail the build (Algorithm 2.7)", "[registry][regtool]") {
  struct Case {
    std::string_view what;
    std::string text;
    std::string_view expect;
  };
  const Case cases[] = {
      {"unknown field", replace_once(kRegistry, "approx = \"none\"", "approx = \"none\"\ncolour = \"red\""), "unknown field colour"},
      {"missing field", replace_once(kRegistry, "approx = \"none\"\n", ""), "required field approx missing"},
      {"RESERVED is not a permitted status", replace_once(kRegistry, "status = \"DEFERRED\"", "status = \"RESERVED\""),
       "status outside the enumeration"},
      {"used_if on a DEFERRED entry", replace_once(kRegistry, "default_variant = \"STANDARD\"", "default_variant = \"STANDARD\"\nused_if = \"always\""),
       "used_if on an entry that is not ACTIVE"},
      {"ACTIVE entry without used_if", replace_once(kRegistry, "used_if = \"always\"\n", ""), "required field used_if missing"},
      {"variant class outside the three", replace_once(kRegistry, "class = \"VALIDATION\"", "class = \"TEST-ONLY\""),
       "class outside STANDARD, VALIDATION, EXPERIMENTAL"},
      {"variant flags (withdrawn field)", replace_once(kRegistry, "class = \"VALIDATION\"", "flags = []"), "unknown field flags"},
      {"param without layer", replace_once(kRegistry, "  tag = \"P\"\n  layer = \"REFERENCE\"\n  card = true", "  tag = \"P\"\n  card = true"),
       "required field layer missing"},
      {"param layer INTERNAL", replace_once(kRegistry, "  tag = \"P\"\n  layer = \"REFERENCE\"\n  card = true",
                                            "  tag = \"P\"\n  layer = \"INTERNAL\"\n  card = true"),
       "layer outside"},
      {"param class outside the three", replace_once(kRegistry, "class = \"EXPERIMENTAL\"\n  scope", "class = \"EXTENSION\"\n  scope"),
       "class outside STANDARD, VALIDATION, EXPERIMENTAL"},
      {"class table on a key that is no enumeration",
       replace_once(kRegistry, "class = \"EXPERIMENTAL\"\n  scope", "class = { X = \"EXPERIMENTAL\" }\n  scope"),
       "a class table on a key that is no enumeration"},
      {"extension_range (withdrawn field)", replace_once(kRegistry, "  len = \"1-2\"", "  len = \"1-2\"\n  extension_range = \"6\""),
       "unknown field extension_range"},
      {"version differs from -v<k>", replace_once(kRegistry, "version = 1\n", "version = 2\n"), "version differs"},
      {"duplicate ID", replace_once(kRegistry, "id = \"MDL-RAD-SOJ-v1\"", "id = \"MDL-RAD-DWELL-v1\""),
       "duplicate entry id"},
      {"version 0 (versions start at 1, CH00 0.6.1a)", replace_once(kRegistry, "id = \"MDL-RAD-SOJ-v1\"\nversion = 1",
                                                                    "id = \"MDL-RAD-SOJ-v0\"\nversion = 0"),
       "id does not follow"},
      {"default variant not a variant", replace_once(kRegistry, "default_variant = \"BLAIR\"", "default_variant = \"OTHER\""),
       "default_variant is not a variant name"},
      {"used_if does not parse", replace_once(kRegistry, "used_if = \"always\"", "used_if = \"sometimes\""),
       "does not parse as cond"},
      {"declared atom in used_if", replace_once(kRegistry, "used_if = \"always\"", "used_if = \"declared radar.x\""),
       "only in required_if and default_if"},
      {"variant atom names no registry ID",
       replace_once(kRegistry, "used_if = \"always\"", "used_if = \"variant MDL-RAD-NONE-v1 = A\""), "names no registry ID"},
      {"item[0] differs", replace_once(kRegistry, "item = [\"MDL-RAD-DWELL-v1\"]", "item = [\"MDL-RAD-SOJ-v1\"]"),
       "item[0] is not the entry"},
      {"schema default differs", replace_once(kRegistry, "default = 1000", "default = 1001"), "default differs from schemas/config.schema.toml"},
      {"schema key missing", replace_once(kRegistry, "key = \"radar.dwell_time_us\"", "key = \"radar.dwell_us\""),
       "key missing in schemas/config.schema.toml"},
      {"range grammar", replace_once(kRegistry, "range = \"1000\"", "range = \"1000(fixed)\""), "range outside"},
      {"type grammar", replace_once(kRegistry, "type = \"int64\"", "type = \"integer\""), "type outside"},
      {"default of the wrong type", replace_once(kRegistry, "default = 1000", "default = 1000.0"), "default does not match"},
      {"bad PRM ID", replace_once(kRegistry, "\"PRM-604\"", "\"PRM-6040\""), "not a PRM ID"},
      {"bad citation", replace_once(kRegistry, "citations = [\"blair1996tr, p. 2-1\"]", "citations = [\"@blair1996tr\"]"),
       "citation of the wrong form"},
      {"source of the wrong form", replace_once(kRegistry, "source = \"blair1996tr, p. 2-1\"", "source = \"ADR-21\""),
       "source of the wrong form"},
      // CH02 2.8.1: an INF entry's area is the area of its chapter; an area file is registry/<area>.toml
      {"INF entry in the area of another chapter",
       replace_once(replace_once(kRegistry, "id = \"MDL-RAD-SOJ-v1\"", "id = \"INF-FOO-v1\""),
                    "chapter = \"CH06\"\ndomain = \"none\"", "chapter = \"CH02\"\ndomain = \"none\""),
       "area differs from the area of the id or chapter"},
      {"INF entry in a chapter without INF area", replace_once(kRegistry, "id = \"MDL-RAD-SOJ-v1\"", "id = \"INF-FOO-v1\""),
       "has no INF area"},
  };
  for (const Case& c : cases) {
    INFO(c.what);
    const auto ps = problems_of(c.text);
    INFO(lines(ps));
    CHECK(mentions(ps, c.expect));
  }
  const auto misplaced = check({{"registry/radar.toml", std::string(kRegistry)},
                                {"registry/alg.toml", std::string(kAlgHead) + std::string(kEdf)}});
  CHECK(mentions(misplaced.problems, "registry/<area>.toml"));
}

TEST_CASE("an element of the wrong TOML kind is a build error, not an exception", "[registry][regtool]") {
  const std::string no_variant = replace_once(
      replace_once(kRegistry,
                   "  [[entry.variant]]\n  name = \"BLAIR\"\n  source = \"blair1996tr, p. 2-1\"\n  tag = \"P\"\n"
                   "  implemented = true\n  class = \"STANDARD\"\n",
                   ""),
      "  [[entry.variant]]\n  name = \"FIXED\"\n  source = \"ADR-0021\"\n  tag = \"A\"\n  implemented = false\n"
      "  class = \"VALIDATION\"\n",
      "");
  const std::string inputs[] = {
      replace_once(kRegistry, "rng = []", "rng = [\"x\"]"),
      replace_once(kRegistry, "len = \"1-2\"", "class_values = [1]"),
      replace_once(replace_once(no_variant, "default_variant = \"BLAIR\"", "default_variant = \"\""),
                   "approx = \"none\"\ncode = [\"src/world/radar/dwell.cpp\"]",
                   "approx = \"none\"\nvariant = [1]\ncode = [\"src/world/radar/dwell.cpp\"]"),
      replace_once(kRegistry, "class = \"EXPERIMENTAL\"\n  scope", "class = [1]\n  scope"),
  };
  for (const std::string& text : inputs) {
    const Outcome o = check(files_of(text));
    INFO(lines(o.problems));
    CHECK_FALSE(o.threw);
    CHECK_FALSE(o.problems.empty());
  }
}

TEST_CASE("sim_regtool refuses what the executable's reader refuses (CH02 2.8.2)", "[registry][regtool]") {
  struct Case {
    std::string_view what;
    std::string rad;
    std::string schema;
  };
  const std::string schema(kSchema);
  const Case cases[] = {
      {"param without since and doc",
       replace_once(kRegistry, "  len = \"1-2\"\n  since = \"1.0\"\n  doc = \"CH06\"\n", "  len = \"1-2\"\n"), schema},
      {"float64 default written as a TOML integer", replace_once(kRegistry, "default = 4752.0", "default = 4752"),
       replace_once(kSchema, "default = 4752.0", "default = 4752")},
      {"breakpoints default with an integer value component",
       replace_once(replace_once(kRegistry, "type = \"float64\"", "type = \"breakpoints\""), "default = 4752.0",
                    "default = [[0, 1]]"),
       replace_once(replace_once(kSchema, "type = \"float64\"", "type = \"breakpoints\""), "default = 4752.0",
                    "default = [[0, 1]]")},
      {"DEFERRED entry with a title of the wrong type", replace_once(kRegistry, "title = \"Stand-off jammer\"", "title = 7"), schema},
      {"DEFERRED entry with citations of the wrong type",
       replace_once(kRegistry, "citations = []\n", "citations = \"blair1996tr\"\n"), schema},
      {"param layer of the wrong type", replace_once(kRegistry, "  tag = \"P\"\n  layer = \"REFERENCE\"\n  card = true",
                                                     "  tag = \"P\"\n  layer = 3\n  card = true"), schema},
      {"variant class of the wrong type", replace_once(kRegistry, "class = \"VALIDATION\"", "class = true"), schema},
      {"class_values element with a class of the wrong type",
       replace_once(kRegistry, "len = \"1-2\"", "class_values = [{ class = 5, range = \"\" }]"), schema},
  };
  for (const Case& c : cases) {
    INFO(c.what);
    const Outcome o = check(files_of(c.rad), c.schema);
    INFO(lines(o.problems));
    CHECK_FALSE(o.problems.empty());
  }
  // The other direction for the fixtures of this file: whatever passes sim_regtool loads.
  const std::vector<InputFile> accepted[] = {
      files_of(kRegistry),
      files_of(kRegistry, std::string(kAlgHead) + std::string(kEdf) + std::string(kClassFp)),
      {{"registry/rad.toml", std::string(kRegistry)},
       {"registry/alg.toml", std::string(kAlgHead) + std::string(kEdf)},
       {"registry/deviations.toml", std::string(kDevHead) + std::string(kPrm)}},
  };
  for (const auto& in : accepted) {
    const Outcome o = check(in);
    INFO(lines(o.problems));
    REQUIRE(o.problems.empty());
    CHECK(reader_verdict(o.parsed) == "loads");
  }
}

TEST_CASE("the example extension entry builds in the public tree (CH02 2.7a.5)", "[registry][regtool]") {
  // The example follows the built-in entry in registry/alg.toml (CH02 2.7a.5 step 3).
  const Outcome in_tree = check(files_of(kRegistry, std::string(kAlgHead) + std::string(kEdf) + std::string(kClassFp)));
  INFO(lines(in_tree.problems));
  CHECK(in_tree.problems.empty());
  // a source may join citations and ADR IDs; EXT:<label> follows ^[A-Za-z0-9_-]{1,32}$
  CHECK(sim::core::registry::is_source("ADR-9020", false));
  CHECK(sim::core::registry::is_source("blair1996tr, p. 2-1; ADR-0021", false));
  CHECK_FALSE(sim::core::registry::is_source("ADR-90200", false));
  const std::string good_label = std::string(kAlgHead) + std::string(kEdf) +
                                 replace_once(kClassFp, "adr = [\"EXT:rule\"]", "adr = [\"EXT:class_fp-1\"]");
  CHECK(problems_of(kRegistry, kSchema, {}, good_label).empty());
  const std::string bad_label = std::string(kAlgHead) + std::string(kEdf) +
                                replace_once(kClassFp, "adr = [\"EXT:rule\"]", "adr = [\"EXT:bad label!\"]");
  CHECK(mentions(problems_of(kRegistry, kSchema, {}, bad_label), "not an ADR ID: EXT:bad label!"));
  const std::string long_label = std::string(kAlgHead) + std::string(kEdf) +
                                 replace_once(kClassFp, "adr = [\"EXT:rule\"]", "adr = [\"EXT:" + std::string(33, 'a') + "\"]");
  CHECK_FALSE(problems_of(kRegistry, kSchema, {}, long_label).empty());
}

TEST_CASE("EXT:<label> as a variant or param source: extension entries only (CH02 2.8.1)", "[registry][regtool]") {
  namespace reg = sim::core::registry;
  // The form of an EXT:<label> element: 1 to 32 letters, digits, '_' and '-' after "EXT:".
  CHECK(reg::is_ext_label("EXT:offset"));
  CHECK(reg::is_ext_label("EXT:A_b-9"));
  CHECK(reg::is_ext_label("EXT:" + std::string(32, 'z')));
  CHECK_FALSE(reg::is_ext_label("EXT:" + std::string(33, 'z')));
  CHECK_FALSE(reg::is_ext_label("EXT:"));
  CHECK_FALSE(reg::is_ext_label("EXT:bad label"));
  CHECK_FALSE(reg::is_ext_label("EXT:a.b"));
  CHECK_FALSE(reg::is_ext_label("ext:offset"));
  CHECK(reg::is_source("EXT:offset", true));
  CHECK(reg::is_source("EXT:offset; ADR-9020; blair1996tr, p. 2-1", true));
  CHECK_FALSE(reg::is_source("EXT:offset", false));
  CHECK_FALSE(reg::is_source("blair1996tr, p. 2-1; EXT:offset", false));
  CHECK_FALSE(reg::is_source("EXT:bad label", true));

  // An extension entry: EXT:<label> in the variant source and in a param source builds and loads.
  constexpr std::string_view kOffsetParam = R"toml(
  [[entry.param]]
  key = "alg.ext_classfp.search_offset_us"
  meaning_en = "offset added to the deadline of a search job"
  unit = "us"
  type = "int64"
  default = 0
  range = "[0, 1000000]"
  source = "EXT:offset; ADR-9020"
  tag = "A"
  layer = "EXPERIMENT"
  card = true
  hash = true
  scope = "PLUGIN"
  files = ["SCENARIO", "PRESET", "CAMPAIGN-SET", "CLI"]
  item = ["ALG-EXT-CLASSFP-v1"]
  variants = ["*"]
  since = "1.0"
  doc = "EXT"
)toml";
  constexpr std::string_view kOffsetElement = R"toml(
[[element]]
path = "alg.ext_classfp.search_offset_us"
scope = "PLUGIN"
type = "int64"
unit = "us"
default = 0
range = "[0, 1000000]"
item = ["ALG-EXT-CLASSFP-v1"]
variants = ["*"]
files = ["SCENARIO", "PRESET", "CAMPAIGN-SET", "CLI"]
layer = "EXPERIMENT"
hash = true
since = "1.0"
doc = "EXT"
)toml";
  const std::string schema = std::string(kSchema) + std::string(kOffsetElement);
  const std::string ext_entry = replace_once(replace_once(kClassFp, "adr = [\"EXT:rule\"]", "adr = [\"EXT:offset\"]"),
                                             "source = \"EXT:rule\"", "source = \"EXT:offset\"") +
                                std::string(kOffsetParam);
  const std::string ext_alg = std::string(kAlgHead) + std::string(kEdf) + ext_entry;
  const Outcome ext = check(files_of(kRegistry, ext_alg), schema);
  INFO(lines(ext.problems));
  CHECK(ext.problems.empty());
  CHECK(reader_verdict(ext.parsed) == "loads");
  // ... but not an EXT element of another form.
  const std::string bad_param = replace_once(ext_alg, "source = \"EXT:offset; ADR-9020\"", "source = \"EXT:off set\"");
  CHECK(mentions(check(files_of(kRegistry, bad_param), schema).problems,
                 "source of the wrong form (citations, ADR IDs or EXT:<label>"));
  const std::string bad_variant = replace_once(ext_alg, "source = \"EXT:offset\"", "source = \"EXT:\"");
  CHECK(mentions(check(files_of(kRegistry, bad_variant), schema).problems,
                 "ALG-EXT-CLASSFP-v1/variant/STANDARD"));

  // A built-in entry: the same sources are refused, in a variant and in a param, ALG or MDL.
  const std::string edf_variant = replace_once(kEdf, "name = \"STATIC\"", "name = \"STATIC\"\n  source = \"EXT:offset\"");
  const std::vector<Problem> builtin_alg = problems_of(kRegistry, kSchema, {}, std::string(kAlgHead) + edf_variant);
  CHECK(mentions(builtin_alg, "ALG-EDF-v1/variant/STATIC"));
  CHECK(mentions(builtin_alg, "source of the wrong form (citations or ADR IDs joined by"));
  const std::vector<Problem> builtin_variant =
      problems_of(replace_once(kRegistry, "source = \"blair1996tr, p. 2-1\"\n  tag", "source = \"EXT:offset\"\n  tag"));
  CHECK(mentions(builtin_variant, "MDL-RAD-DWELL-v1/variant/BLAIR"));
  CHECK(mentions(builtin_variant, "source of the wrong form"));
  const std::vector<Problem> builtin_param =
      problems_of(replace_once(kRegistry, "source = \"blair1996tr, p. 2-1, p. 6-1\"", "source = \"EXT:offset\""));
  CHECK(mentions(builtin_param, "MDL-RAD-DWELL-v1/param/radar.dwell_time_us"));
  CHECK(mentions(builtin_param, "source of the wrong form"));
}

TEST_CASE("len is \"a-b\" with a <= b or \"=<path>\" (CH10 10.1.7)", "[registry][regtool]") {
  for (std::string_view bad : {"1-2-3", "1--2", "2-1", "-2", "1-", "a-b", "=Bad.Path"}) {
    INFO(bad);
    const std::string schema = replace_once(kSchema, "len = \"1-2\"", "len = \"" + std::string(bad) + "\"");
    CHECK(mentions(problems_of(replace_once(kRegistry, "len = \"1-2\"", "len = \"" + std::string(bad) + "\""), schema),
                   "len is neither"));
  }
  for (std::string_view good : {"1-1", "0-16", "=target_group.rcs_set_m2"}) {
    INFO(good);
    const std::string schema = replace_once(kSchema, "len = \"1-2\"", "len = \"" + std::string(good) + "\"");
    CHECK(problems_of(replace_once(kRegistry, "len = \"1-2\"", "len = \"" + std::string(good) + "\""), schema).empty());
  }
}

TEST_CASE("names in variants lists and conditions are checked", "[registry][regtool]") {
  // a variants element names no variant of the defining item
  const std::string bad_variants = replace_once(kRegistry, "variants = [\"BLAIR\"]", "variants = [\"BLAIRR\"]");
  CHECK(mentions(problems_of(bad_variants, replace_once(kSchema, "variants = [\"BLAIR\"]", "variants = [\"BLAIRR\"]")),
                 "names no variant of MDL-RAD-DWELL-v1: BLAIRR"));
  // "*" only alone
  const std::string star = replace_once(kRegistry, "variants = [\"BLAIR\"]", "variants = [\"*\", \"BLAIR\"]");
  CHECK(mentions(problems_of(star, replace_once(kSchema, "variants = [\"BLAIR\"]", "variants = [\"*\", \"BLAIR\"]")),
                 "is not the only element"));
  // a variant atom names no variant of its item
  CHECK(mentions(problems_of(replace_once(kRegistry, "used_if = \"always\"", "used_if = \"variant MDL-RAD-DWELL-v1 = BLAIRR\"")),
                 "names no variant of MDL-RAD-DWELL-v1: BLAIRR"));
  CHECK(problems_of(replace_once(kRegistry, "used_if = \"always\"", "used_if = \"variant MDL-RAD-DWELL-v1 != FIXED\"")).empty());
  // key atoms: an element path resolves by the scope of the key (target.kind), unknown paths and enumeration values
  const std::string with_target = replace_once(kRegistry, "\n[[entry]]\nid = \"MDL-RAD-SOJ-v1\"",
                                               std::string(kTargetParam) + "\n[[entry]]\nid = \"MDL-RAD-SOJ-v1\"");
  const std::string schema_target = std::string(kSchema) + std::string(kTargetElement);
  CHECK(problems_of(with_target, schema_target).empty());
  CHECK(mentions(problems_of(replace_once(with_target, "required_if = \"key kind = AIRCRAFT-SEGMENTS\"",
                                          "required_if = \"key kind = AIRCRAFT-ARC\""),
                             replace_once(schema_target, "required_if = \"key kind = AIRCRAFT-SEGMENTS\"",
                                          "required_if = \"key kind = AIRCRAFT-ARC\"")),
                 "outside the enumeration of target.kind"));
  CHECK(mentions(problems_of(replace_once(kRegistry, "used_if = \"always\"", "used_if = \"key radar.nothing = ON\"")),
                 "key atom names no configuration key"));
  // the key-atom cycle rule resolves an element path by the scope of the key: "key lift = HIGH" in a TARGET
  // condition reads target.lift, whose own activity has a key atom (CH10 10.1.6a)
  constexpr std::string_view kLift = R"toml(
  [[entry.param]]
  key = "target.lift"
  unit = "-"
  type = "enum{NONE, HIGH}"
  default = "NONE"
  range = ""
  tag = "A"
  layer = "SCENARIO"
  scope = "TARGET"
  files = ["SCENARIO"]
  item = ["MDL-RAD-DWELL-v1"]
  variants = ["*"]
  used_if = "key radar.dwell_time_us = 1000"
  since = "1.0"
  doc = "CH06"
)toml";
  constexpr std::string_view kLiftElement = R"toml(
[[element]]
path = "target.lift"
scope = "TARGET"
type = "enum{NONE, HIGH}"
unit = "-"
default = "NONE"
range = ""
item = ["MDL-RAD-DWELL-v1"]
variants = ["*"]
used_if = "key radar.dwell_time_us = 1000"
files = ["SCENARIO"]
layer = "SCENARIO"
since = "1.0"
doc = "CH06"
)toml";
  const std::string lift = replace_once(with_target, "\n[[entry]]\nid = \"MDL-RAD-SOJ-v1\"",
                                        std::string(kLift) + "\n[[entry]]\nid = \"MDL-RAD-SOJ-v1\"");
  const std::string schema_lift = schema_target + std::string(kLiftElement);
  CHECK(problems_of(lift, schema_lift).empty());
  const auto cycle = problems_of(replace_once(lift, "required_if = \"key kind = AIRCRAFT-SEGMENTS\"", "required_if = \"key lift = HIGH\""),
                                 replace_once(schema_lift, "required_if = \"key kind = AIRCRAFT-SEGMENTS\"",
                                              "required_if = \"key lift = HIGH\""));
  CHECK(mentions(cycle, "key target.lift has a key atom in its own activity condition"));
}

TEST_CASE("every field a schema element shares with its param is compared", "[registry][regtool]") {
  CHECK(mentions(problems_of(kRegistry, replace_once(kSchema, "variants = [\"BLAIR\"]", "variants = [\"*\"]")),
                 "variants differs from schemas/config.schema.toml"));
  CHECK(mentions(problems_of(kRegistry, replace_once(kSchema, "len = \"1-2\"\n", "")), "len differs"));
  CHECK(mentions(problems_of(kRegistry, replace_once(kSchema, "doc = \"CH06\"\n", "doc = \"CH07\"\n")), "doc differs"));
  CHECK(mentions(problems_of(kRegistry, replace_once(kSchema, "path = \"radar.gain_lin\"\nscope = \"GLOBAL\"",
                                                     "path = \"radar.gain_lin\"\nscope = \"GLOBAL\"\noptional = true")),
                 "optional differs"));
}

TEST_CASE("bib keys with a dot, long versions, empty J integers", "[registry][regtool]") {
  using namespace sim::core::registry;
  CHECK(is_citation("cc-by-4.0"));
  CHECK(is_citation("apache-2.0"));
  CHECK(is_citation("nist-fips180-4, sec. 6.2"));
  CHECK_FALSE(is_citation("cc-by-4."));
  CHECK_FALSE(is_citation("cc..by"));
  CHECK(item_version("MDL-RAD-FOO-v12345678901") == 12345678901LL);
  CHECK(item_version("MDL-RAD-FOO-v123456789012345678") == 123456789012345678LL);
  CHECK(item_version("MDL-RAD-FOO-v1234567890123456789") == -1);
  // versions start at 1 (CH00 0.6.1a, 0.6.3): the reserved -v0 IDs of the earlier registry are no IDs
  CHECK(item_version("MDL-RAD-FOO-v0") == -1);
  CHECK_FALSE(is_item_id("ALG-ELASTIC-v0"));
  CHECK(is_item_id("ALG-QRAM-v1"));
  // a J integer that is an empty string is no integer (the reader of CH02 2.8.2)
  const auto parsed = check(files_of(kRegistry)).parsed;
  auto blob = sim::regtool::registry_blob(parsed);
  const std::string from = "\"version\":\"1\"";
  const auto at = blob.jcs.find(from);
  REQUIRE(at != std::string::npos);
  blob.jcs.replace(at, from.size(), "\"version\":\"\"");
  sim::core::registry::LoadError err;
  CHECK_FALSE(Registry::from_jcs(blob.jcs, sim::hash::to_hex(sim::hash::sha256(blob.jcs)), &err).has_value());
  CHECK(err.message == "integer expected");
}

TEST_CASE("registry/deviations.toml PRM field rules", "[registry][regtool]") {
  auto with_dev = [](std::string_view dev) {
    return std::vector<InputFile>{{"registry/rad.toml", std::string(kRegistry)},
                                  {"registry/alg.toml", std::string(kAlgHead) + std::string(kEdf)},
                                  {"registry/deviations.toml", std::string(dev)}};
  };
  const Outcome ok = check(with_dev(std::string(kDevHead) + std::string(kPrm)));
  INFO(lines(ok.problems));
  CHECK(ok.problems.empty());
  struct Case {
    std::string_view what;
    std::string text;
    std::string_view expect;
  };
  const std::string base = std::string(kDevHead) + std::string(kPrm);
  const Case cases[] = {
      {"unknown field", replace_once(base, "impact = ", "colour = \"red\"\nimpact = "), "unknown field colour"},
      {"adr element that is no ADR ID", replace_once(base, "adr = [\"ADR-0021\"]", "adr = [\"ADR-21\"]"), "no ADR ID"},
      {"tv of the wrong TOML type", replace_once(base, "tv = [\"TV-RAD-006\"]", "tv = 5"), "wrong TOML type"},
      {"tv element that is no TV ID", replace_once(base, "tv = [\"TV-RAD-006\"]", "tv = [\"TV-XX-006\"]"), "no TV ID"},
      {"applies_when.variant that is no variant of the item", replace_once(base, "variant = [\"BLAIR\"]", "variant = [\"NOPE\"]"),
       "is no variant of MDL-RAD-DWELL-v1"},
      {"applies_when.key that is no registry key", replace_once(base, "key = \"radar.dwell_time_us\"", "key = \"radar.nothing\""),
       "neither a registry parameter key"},
      {"applies_when.key of type float64", replace_once(replace_once(base, "key = \"radar.dwell_time_us\"", "key = \"radar.gain_lin\""),
                                                        "in = [1000]", "in = [4752.0]"),
       "type float64"},
      {"in element of another type", replace_once(base, "in = [1000]", "in = [\"1000\"]"), "element does not match the key"},
      {"key with both in and not_in", replace_once(base, "in = [1000]", "in = [1000]\n  not_in = [2]"), "exactly one of in"},
      {"models.<ID> key with a value that is no variant",
       replace_once(replace_once(base, "key = \"radar.dwell_time_us\"", "key = \"models.MDL-RAD-DWELL-v1\""), "in = [1000]",
                    "in = [\"NOPE\"]"),
       "element does not match the key"},
      {"title longer than 120 characters", replace_once(base, "title = \"Dwell length restored\"", "title = \"" + std::string(121, 'x') + "\""),
       "at most 120 characters"},
      {"sources element without a bib key", replace_once(base, "sources = [\"blair1996tr p. 2-1\"]", "sources = [\"Blair p. 2-1\"]"),
       "without a bib key"},
      {"revert element of another form", replace_once(base, "\"radar.dwell_time_us = 1000\"", "\"set it back\""), "revert element"},
      {"merged_into that is no PRM ID", replace_once(base, "merged_into = \"PRM-604\"", "merged_into = \"PRM-6\""), "no PRM ID"},
      {"ACTIVE record without impact", replace_once(base, "impact = \"none measured\"\n", ""), "required field impact missing"},
      {"repeated model", replace_once(base, R"(models = ["MDL-RAD-DWELL-v1"])",
                                      R"(models = ["MDL-RAD-DWELL-v1", "MDL-RAD-DWELL-v1"])"),
       "PRM_SCHEMA: models names MDL-RAD-DWELL-v1 twice"},
      {"model of applies_when outside models", replace_once(base, "  model = \"MDL-RAD-DWELL-v1\"\n  variant", "  model = \"ALG-EDF-v1\"\n  variant"),
       "applies_when.model is not in models"},
      {"unknown meta field", replace_once(base, "kind = \"DEVIATIONS\"", "kind = \"DEVIATIONS\"\narea = \"DOC\""), "unknown field area"},
  };
  for (const Case& c : cases) {
    INFO(c.what);
    const Outcome o = check(with_dev(c.text));
    INFO(lines(o.problems));
    CHECK(mentions(o.problems, c.expect));
  }
  const Outcome elsewhere = check({{"registry/rad.toml", std::string(kRegistry)},
                                   {"registry/alg.toml", std::string(kAlgHead) + std::string(kEdf)},
                                   {"registry/data/deviations.toml", base}});
  CHECK(mentions(elsewhere.problems, "the DEVIATIONS file is registry/deviations.toml"));
}

TEST_CASE("TV-ARC-006 (registry row): an ALG ID of SIM_PLUGIN_LIST without registry entry fails the build",
          "[registry][regtool][TV-ARC-006]") {
  CHECK(problems_of(kRegistry, kSchema, {"ALG-EDF-v1"}).empty());
  CHECK(mentions(problems_of(kRegistry, kSchema, {"ALG-EDF-v1", "ALG-EXT-NEW-v1"}), "ALG-EXT-NEW-v1 is no ALG entry"));
  // ALG entries: used_if is the plugin atom of the entry
  CHECK(mentions(problems_of(kRegistry, kSchema, {},
                             std::string(kAlgHead) + replace_once(kEdf, "used_if = \"plugin ALG-EDF-v1\"", "used_if = \"always\"")),
                 "used_if of an ALG entry"));
  // the registry ALG set {ALG-EDF-v1, ALG-EXT-DEMO-v1} of TV-ARC-006 row 3 builds with the extension in registry/
  const std::string demo = replace_once(replace_once(replace_once(kClassFp, "ALG-EXT-CLASSFP-v1", "ALG-EXT-DEMO-v1"),
                                                     "ALG-EXT-CLASSFP-v1", "ALG-EXT-DEMO-v1"),
                                        "src/plugins/ext_classfp/ext_classfp.cpp", "src/plugins/ext_demo/ext_demo.cpp");
  CHECK(problems_of(kRegistry, kSchema, {"ALG-EDF-v1", "ALG-EXT-DEMO-v1"},
                    std::string(kAlgHead) + std::string(kEdf) + demo)
            .empty());
}

TEST_CASE("sim_regtool S0: date-time values, inf and nan are build errors", "[registry][regtool]") {
  std::vector<ParsedFile> parsed;
  for (std::string_view edit : {"approx = 2026-11-11", "default = inf", "default = nan"}) {
    INFO(edit);
    const std::string from = edit.substr(0, edit.find(" = ")) == "approx" ? "approx = \"none\"" : "default = 1000";
    std::vector<Problem> problems;
    sim::regtool::parse_files({{"registry/rad.toml", replace_once(kRegistry, from, edit)}}, parsed, problems);
    CHECK_FALSE(problems.empty());
  }
}

TEST_CASE("the committed registry passes sim_regtool and its hash equals the embedded H_reg", "[registry][regtool]") {
  namespace fs = std::filesystem;
  const fs::path root(PILOT_REPO_ROOT_U8);
  const std::vector<InputFile> in = regtest::registry_files(root);
  REQUIRE(in.size() == 16);
  std::vector<ParsedFile> parsed;
  std::vector<Problem> problems;
  sim::regtool::parse_files(in, parsed, problems);
  REQUIRE(problems.empty());
  auto schema = sim::serial::parse_toml(read(root / "schemas" / "config.schema.toml"));
  REQUIRE(schema.ok());
  sim::regtool::check_registry(parsed, &schema.root, {"ALG-EDF-v1"}, problems);
  INFO(lines(problems));
  CHECK(problems.empty());
  CHECK(regtest::builtin_entry_count(parsed) == 93);   // Built-in entries only, without ALG-EXT- (CH00 0.6.3).
  const auto blob = sim::regtool::registry_blob(parsed);
  REQUIRE(blob.ok);
  // the --verify smoke copy check of CH02 2.8.2: the repository copy gives the embedded H_reg
  CHECK(blob.hash_hex == sim::core::registry::embedded::registry_hash_hex());
  const auto bytes = sim::core::registry::embedded::registry_jcs();
  CHECK(blob.jcs == std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
  // The schema-param field comparison on the committed files: a stale per-class default or condition in the schema
  // alone is seen
  const std::string text = read(root / "schemas" / "config.schema.toml");
  for (const auto& [from, to] : {std::pair<std::string_view, std::string_view>{
                                     "class_values = [{ class = \"aircraft\", default = 68.64655",
                                     "class_values = [{ class = \"aircraft\", default = 70.0"},
                                 {"required_if = \"variant MDL-RRM-SEARCH-v1 = SCHEDULED\"\n", ""}}) {
    auto stale = sim::serial::parse_toml(replace_once(text, from, to));
    REQUIRE(stale.ok());
    std::vector<Problem> ps;
    sim::regtool::check_registry(parsed, &stale.root, {}, ps);
    CHECK_FALSE(ps.empty());
  }
}
