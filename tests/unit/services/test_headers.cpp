// SPDX-License-Identifier: MIT
// Source checks of the interface headers: the truth identifier check of CH02 Algorithm 2.2 (REQ-ARC-009) on the
// headers that control software includes, the truth firewall guard of CH02 2.3.1 on the sim_eval headers, the include
// rules that keep the firewall closed, the include closure of the plug-in sources and the API include of their
// registration unit (CH02 2.1.3, 2.3.1, 2.7a.1), and the plug-in guard of every host header that a plug-in source
// reaches by a relative path.
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

namespace {

namespace fs = std::filesystem;

// The root of the source tree. __FILE__ is the absolute path of this source as Ninja passes it; /utf-8 makes it UTF-8.
fs::path tree_root() {
  const fs::path here(reinterpret_cast<const char8_t*>(__FILE__));
  return here.parent_path() / ".." / ".." / "..";
}

// Text of a file of the source tree, by its path relative to the tree root (ASCII); nullopt if there is no such file.
std::optional<std::string> tree_file(const std::string& relative) {
  const fs::path p = tree_root() / fs::path(relative);
  std::error_code ec;
  if (!fs::is_regular_file(p, ec)) return std::nullopt;
  std::ifstream in(p, std::ios::binary);
  if (!in) return std::nullopt;
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Text of a file of the source tree, by its path relative to the tree root; empty if the tree is not reachable.
std::string source_text(std::string_view relative) {
  return tree_file(std::string(relative)).value_or(std::string());
}

// Comments, string literals and character literals removed (CH02 Algorithm 2.2).
std::string strip(const std::string& s) {
  std::string out;
  std::size_t i = 0;
  while (i < s.size()) {
    if (s.compare(i, 2, "//") == 0) {
      while (i < s.size() && s[i] != '\n') ++i;
    } else if (s.compare(i, 2, "/*") == 0) {
      const std::size_t e = s.find("*/", i + 2);
      i = e == std::string::npos ? s.size() : e + 2;
    } else if (s[i] == '"' || s[i] == '\'') {
      const char q = s[i++];
      while (i < s.size() && s[i] != q) i += (s[i] == '\\') ? 2 : 1;
      ++i;
      out += ' ';
    } else {
      out += s[i++];
    }
  }
  return out;
}

// Whole identifiers of the stripped text that Algorithm 2.2 forbids, plus `extra`.
std::vector<std::string> hits(const std::string& text, const std::set<std::string>& extra = {}) {
  const std::string code = strip(text);
  const std::set<std::string> forbidden = {"TargetId", "TruthState", "TruthSidecar", "rcs_m2", "provenance",
                                           "master_seed"};
  std::vector<std::string> found;
  std::string id;
  auto flush = [&]() {
    if (!id.empty() && (forbidden.count(id) != 0 || extra.count(id) != 0 || id.starts_with("truth_")))
      found.push_back(id);
    id.clear();
  };
  for (const char ch : code) {
    if (std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_') {
      id += ch;
    } else {
      flush();
    }
  }
  flush();
  return found;
}

// The quoted include paths of a header, in order.
std::vector<std::string> quoted_includes(const std::string& text) {
  std::vector<std::string> out;
  std::size_t pos = 0;
  while ((pos = text.find("#include \"", pos)) != std::string::npos) {
    const std::size_t b = pos + 10;
    const std::size_t e = text.find('"', b);
    if (e == std::string::npos) break;
    out.push_back(text.substr(b, e - b));
    pos = e;
  }
  return out;
}

// An #include line: the name, and whether it is written "name" (quoted) or <name>.
struct Include {
  std::string name;
  bool quoted;
};

// The #include lines of a text, in order ('#' and "include" may be preceded and separated by blanks).
std::vector<Include> includes_of(const std::string& text) {
  std::vector<Include> out;
  std::size_t pos = 0;
  while (pos < text.size()) {
    std::size_t end = text.find('\n', pos);
    if (end == std::string::npos) end = text.size();
    const std::string_view line(text.data() + pos, end - pos);
    pos = end + 1;
    std::size_t i = line.find_first_not_of(" \t");
    if (i == std::string_view::npos || line[i] != '#') continue;
    i = line.find_first_not_of(" \t", i + 1);
    if (i == std::string_view::npos || line.substr(i, 7) != "include") continue;
    i = line.find_first_not_of(" \t", i + 7);
    if (i == std::string_view::npos || (line[i] != '"' && line[i] != '<')) continue;
    const char close = line[i] == '"' ? '"' : '>';
    const std::size_t e = line.find(close, i + 1);
    if (e == std::string_view::npos) continue;
    out.push_back(Include{std::string(line.substr(i + 1, e - i - 1)), close == '"'});
  }
  return out;
}

// A path relative to the tree root with "." and ".." segments resolved; empty when it leaves the root.
std::string normal_path(const std::string& path) {
  std::vector<std::string> parts;
  std::size_t b = 0;
  while (b <= path.size()) {
    std::size_t e = path.find('/', b);
    if (e == std::string::npos) e = path.size();
    const std::string part = path.substr(b, e - b);
    if (part == "..") {
      if (parts.empty()) return {};
      parts.pop_back();
    } else if (!part.empty() && part != ".") {
      parts.push_back(part);
    }
    b = e + 1;
  }
  std::string out;
  for (const std::string& p : parts) out += (out.empty() ? "" : "/") + p;
  return out;
}

// The text of a tree file by its path relative to the tree root, nullopt if there is no such file.
using Reader = std::function<std::optional<std::string>(const std::string&)>;

// The tree files in the include closure of `start` (a path relative to the tree root), each resolved as the compiler
// resolves it with the include roots include/ and src/ of the tree: a quoted name first against the folder of the file
// that names it, then against the roots; a name in angle brackets against the roots only. A name that resolves to no
// tree file is a standard or system header and is not followed.
std::set<std::string> include_closure(const std::string& start, const Reader& read) {
  std::set<std::string> seen;
  std::vector<std::string> todo{start};
  while (!todo.empty()) {
    const std::string file = todo.back();
    todo.pop_back();
    const std::optional<std::string> text = read(file);
    if (!text) continue;
    const std::string dir = file.substr(0, file.rfind('/') + 1);
    for (const Include& inc : includes_of(*text)) {
      std::vector<std::string> candidates;
      if (inc.quoted) candidates.push_back(normal_path(dir + inc.name));
      candidates.push_back(normal_path("include/" + inc.name));
      candidates.push_back(normal_path("src/" + inc.name));
      for (const std::string& c : candidates) {
        if (c.empty() || !read(c)) continue;
        if (seen.insert(c).second) todo.push_back(c);
        break;
      }
    }
  }
  return seen;
}

// Whether a sim_plugins translation unit may include the tree file f (CH02 2.1.3, 2.3.1): the public API (sim_api,
// include/pharos/), the sim_base headers (src/core/time.hpp, constants.hpp, rng/, linalg/, num/, geo/,
// hash/sha256.hpp) and the plug-in folders src/plugins/ (each sim_plugin_<name> is read as sim_plugins, Algorithm 2.2).
// Every other file of the tree is a host header. The src/ files of this set are the plug-in include root of
// cmake/SimPlugins.cmake.
bool plugin_includable(const std::string& f) {
  bool allowed = f == "src/core/time.hpp" || f == "src/core/constants.hpp" || f == "src/core/hash/sha256.hpp";
  for (const std::string_view dir : {"include/pharos/", "src/core/rng/", "src/core/linalg/", "src/core/num/",
                                     "src/core/geo/", "src/plugins/"})
    allowed = allowed || f.starts_with(dir);
  return allowed;
}

// The files of a closure that a sim_plugins translation unit may not include.
std::vector<std::string> host_headers(const std::set<std::string>& closure) {
  std::vector<std::string> out;
  for (const std::string& f : closure)
    if (!plugin_includable(f)) out.push_back(f);
  return out;
}

// The audit of the sources of one plug-in folder (CH02 2.1.3, 2.3.1, 2.7a.1): every source whose include closure
// reaches a host header, and the registration translation unit, the one source that calls SIM_REGISTER_PLUGIN, when it
// does not reach the public API include/pharos/plugin_api.hpp. Another source, such as a helper header that holds a
// constant, needs no part of the API.
std::vector<std::string> plugin_folder_violations(const std::vector<std::string>& sources, const Reader& read) {
  std::vector<std::string> out;
  std::size_t registrations = 0;
  for (const std::string& s : sources) {
    const std::set<std::string> closure = include_closure(s, read);
    for (const std::string& h : host_headers(closure)) out.push_back(s + " reaches the host header " + h);
    const std::optional<std::string> text = read(s);
    if (!text || strip(*text).find("SIM_REGISTER_PLUGIN(") == std::string::npos) continue;
    ++registrations;
    if (closure.count("include/pharos/plugin_api.hpp") == 0)
      out.push_back(s + " registers the plug-in without include/pharos/plugin_api.hpp");
  }
  if (registrations != 1) out.push_back(std::to_string(registrations) + " registration translation units, 1 expected");
  return out;
}

// The guard that stops a plug-in translation unit at a host header: "#if defined(SIM_PLUGIN_TU)" (the plug-in
// boundary) or the truth firewall "#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)", with its #error on the next
// line, before the first #include of the file.
bool plugin_guard(const std::string& text) {
  std::size_t at = std::string::npos;
  for (const std::string_view g : {"#if defined(SIM_PLUGIN_TU)\n#error ",
                                   "#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)\n#error "})
    at = std::min(at, text.find(g));
  return at != std::string::npos && at < text.find("#include");
}

// What a plug-in translation unit reaches when it includes the tree file `start` by a path relative to its own folder:
// the include closure as cmake/SimPlugins.cmake resolves it (a quoted name first against the folder of the file that
// names it, then against include/ and the plug-in include root; a name in angle brackets against the two roots only),
// and whether the closure fails to compile there. It fails when a quoted name, or a name in angle brackets that is a
// file of src/, resolves to none of these; any other name in angle brackets is taken as a standard or system header.
struct PluginReach {
  std::set<std::string> files;
  bool unresolved = false;
};

PluginReach plugin_reach(const std::string& start, const Reader& read) {
  PluginReach r;
  r.files.insert(start);
  std::vector<std::string> todo{start};
  while (!todo.empty()) {
    const std::string file = todo.back();
    todo.pop_back();
    const std::optional<std::string> text = read(file);
    if (!text) continue;
    const std::string dir = file.substr(0, file.rfind('/') + 1);
    for (const Include& inc : includes_of(*text)) {
      std::vector<std::string> candidates;
      if (inc.quoted) candidates.push_back(normal_path(dir + inc.name));
      candidates.push_back(normal_path("include/" + inc.name));
      const std::string under_src = normal_path("src/" + inc.name);
      if (plugin_includable(under_src)) candidates.push_back(under_src);
      bool found = false;
      for (const std::string& c : candidates) {
        if (c.empty() || !read(c)) continue;
        found = true;
        if (r.files.insert(c).second) todo.push_back(c);
        break;
      }
      if (!found && (inc.quoted || (!under_src.empty() && read(under_src)))) r.unresolved = true;
    }
  }
  return r;
}

// A host header that a plug-in translation unit can include by a relative path without a compile error: its closure
// resolves under the plug-in include roots and no file of the closure carries the plug-in guard.
bool reachable_unguarded(const std::string& header, const Reader& read) {
  const PluginReach r = plugin_reach(header, read);
  if (r.unresolved) return false;
  for (const std::string& f : r.files) {
    const std::optional<std::string> text = read(f);
    if (text && plugin_guard(*text)) return false;
  }
  return true;
}

}  // namespace

TEST_CASE("REQ-ARC-009: no truth identifier in the headers that control software includes", "[services][headers]") {
  for (const char* header : {"src/core/services.hpp", "src/core/engine_read_view.hpp", "src/core/oracle_access.hpp",
                             "src/core/failure.hpp", "src/control/control_api.hpp", "include/pharos/plugin_api.hpp"}) {
    INFO(header);
    const std::string text = source_text(header);
    if (text.empty()) SKIP("source tree not reachable from __FILE__");
    CHECK(hits(text).empty());
  }
  // services.hpp does not declare the oracle interface (CH02 2.3.1); oracle_access.hpp does.
  CHECK(hits(source_text("src/core/services.hpp"), {"IOracleAccess"}).empty());
  CHECK_FALSE(hits(source_text("src/core/oracle_access.hpp"), {"IOracleAccess"}).empty());
}

TEST_CASE("The scanner finds forbidden identifiers in code only", "[services][headers]") {
  CHECK(hits("int TargetId; // TargetId\n").size() == 1);
  CHECK(hits("double truth_range_m; /* TruthState */ const char* s = \"provenance\";").size() == 1);
  CHECK(hits("int my_truth_x; int TargetIds; char c = 'p';").empty());
}

TEST_CASE("CH02 2.3.1: sim_eval headers start with the truth firewall guard; sim_core and sim_control headers "
          "include nothing of WORLD or EVAL",
          "[services][headers]") {
  for (const char* header : {"src/eval/evaluator_api.hpp", "src/eval/rt_metrics.hpp"}) {
    INFO(header);
    const std::string text = source_text(header);
    if (text.empty()) SKIP("source tree not reachable from __FILE__");
    const std::size_t guard = text.find("#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)");
    const std::size_t error = text.find("#error \"truth firewall:");
    const std::size_t first_include = text.find("#include");
    REQUIRE(guard != std::string::npos);
    REQUIRE(error != std::string::npos);
    CHECK(guard < error);
    CHECK(error < first_include);
    CHECK(text.find('\n') + 1 == guard);   // right after the SPDX line
  }
  for (const char* header : {"src/core/services.hpp", "src/core/engine_read_view.hpp", "src/core/oracle_access.hpp",
                             "src/core/failure.hpp", "src/core/errors.hpp", "src/core/messages.hpp",
                             "src/control/control_api.hpp", "src/log/log_api.hpp"}) {
    INFO(header);
    for (const std::string& inc : quoted_includes(source_text(header))) {
      INFO(inc);
      CHECK_FALSE(inc.starts_with("world/"));
      CHECK_FALSE(inc.starts_with("eval/"));
      CHECK_FALSE(inc.starts_with("app/"));
      CHECK_FALSE(inc.starts_with("gui/"));
    }
  }
  // Only code under src/control/plugin_host/ and src/app/ may include the oracle header (CH02 2.3.1).
  for (const char* header : {"src/core/services.hpp", "src/control/control_api.hpp", "src/eval/evaluator_api.hpp",
                             "src/log/log_api.hpp"})
    for (const std::string& inc : quoted_includes(source_text(header))) CHECK(inc != "core/oracle_access.hpp");
}

TEST_CASE("CH02 2.3.1: src/core/oracle_access.hpp starts with the guard that stops a plug-in translation unit",
          "[services][headers]") {
  const std::string text = source_text("src/core/oracle_access.hpp");
  if (text.empty()) SKIP("source tree not reachable from __FILE__");
  const std::size_t guard = text.find("#if defined(SIM_PLUGIN_TU)\n#error \"plug-in boundary:");
  REQUIRE(guard != std::string::npos);
  CHECK(text.find('\n') + 1 == guard);   // right after the SPDX line
  CHECK(guard < text.find("#pragma once"));
  CHECK(guard < text.find("#include"));
}

TEST_CASE("CH02 2.1.3: the include closure resolves quoted and bracketed names and finds the host headers a plug-in "
          "source reaches",
          "[services][headers]") {
  // A plug-in folder that reaches the oracle header by a relative path, and through it a second sim_core header.
  const std::map<std::string, std::string> files = {
      {"src/plugins/x/x.cpp",
       "#include \"plugins/x/x.hpp\"\n#include \"core/num/int_bisect.hpp\"\n#include <vector>\n"},
      {"src/plugins/x/x.hpp",
       "#pragma once\n#include <pharos/plugin_api.hpp>\n"
       "  #  include \"../../core/oracle_access.hpp\"\n"},
      {"include/pharos/plugin_api.hpp", "#include <memory>\n#include <pharos/types.hpp>\n"},
      {"include/pharos/types.hpp", "#include <cstdint>\n"},
      {"src/core/num/int_bisect.hpp", "#include \"core/num/status.hpp\"\n#include \"core/time.hpp\"\n"},
      {"src/core/num/status.hpp", ""},
      {"src/core/time.hpp", "#include <pharos/types.hpp>\n"},
      {"src/core/oracle_access.hpp", "#include <pharos/types.hpp>\n#include \"services.hpp\"\n"},
      {"src/core/services.hpp", "// #include \"core/messages.hpp\" is not an include line\n"},
      {"src/core/messages.hpp", ""}};
  const Reader read = [&files](const std::string& f) -> std::optional<std::string> {
    const auto it = files.find(f);
    return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
  };
  const std::set<std::string> closure = include_closure("src/plugins/x/x.cpp", read);
  CHECK(closure == std::set<std::string>{"include/pharos/plugin_api.hpp", "include/pharos/types.hpp",
                                         "src/core/num/int_bisect.hpp", "src/core/num/status.hpp",
                                         "src/core/oracle_access.hpp", "src/core/services.hpp", "src/core/time.hpp",
                                         "src/plugins/x/x.hpp"});
  CHECK(host_headers(closure) == std::vector<std::string>{"src/core/oracle_access.hpp", "src/core/services.hpp"});
  // Without the relative include the folder reaches the public API and sim_base only.
  const std::map<std::string, std::string> clean = {
      {"src/plugins/y/y.cpp", "#include \"core/num/int_bisect.hpp\"\n#include \"pharos/plugin_api.hpp\"\n"}};
  const Reader read_clean = [&](const std::string& f) -> std::optional<std::string> {
    const auto it = clean.find(f);
    return it != clean.end() ? std::optional<std::string>(it->second) : read(f);
  };
  CHECK(host_headers(include_closure("src/plugins/y/y.cpp", read_clean)).empty());
}

TEST_CASE("CH02 2.1.3, 2.7a.1: the plug-in audit requires the API of the registration unit only and no host header "
          "of any source",
          "[services][headers]") {
  const std::map<std::string, std::string> files = {
      {"include/pharos/plugin_api.hpp", "#include <memory>\n"},
      {"src/core/records/stream_id.hpp", "#pragma once\n#include <cstdint>\n"},
      // A helper header that holds a constant and the registration unit that includes the API.
      {"src/plugins/z/helper.hpp", "#pragma once\ninline constexpr int kLimit = 3;\n"},
      {"src/plugins/z/z.cpp", "#include <pharos/plugin_api.hpp>\n#include \"plugins/z/helper.hpp\"\n"
                              "SIM_REGISTER_PLUGIN(\"ALG-EXT-Z-v1\", Z)\n"},
      // A registration unit that does not reach the API.
      {"src/plugins/w/w.cpp", "#include \"helper.hpp\"\nSIM_REGISTER_PLUGIN(\"ALG-EXT-W-v1\", W)\n"},
      {"src/plugins/w/helper.hpp", "#pragma once\n"},
      // A folder without registration, and one whose helper reaches a host header by a relative path.
      {"src/plugins/v/v.cpp", "#include <pharos/plugin_api.hpp>\n// SIM_REGISTER_PLUGIN(\"ALG-EXT-V-v1\", V)\n"},
      {"src/plugins/u/u.cpp", "#include <pharos/plugin_api.hpp>\n#include \"u.hpp\"\nSIM_REGISTER_PLUGIN(\"ALG-EXT-U-v1\", U)\n"},
      {"src/plugins/u/u.hpp", "#pragma once\n#include \"../../core/records/stream_id.hpp\"\n"}};
  const Reader read = [&files](const std::string& f) -> std::optional<std::string> {
    const auto it = files.find(f);
    return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
  };
  CHECK(plugin_folder_violations({"src/plugins/z/helper.hpp", "src/plugins/z/z.cpp"}, read).empty());
  CHECK(plugin_folder_violations({"src/plugins/w/helper.hpp", "src/plugins/w/w.cpp"}, read) ==
        std::vector<std::string>{"src/plugins/w/w.cpp registers the plug-in without include/pharos/plugin_api.hpp"});
  CHECK(plugin_folder_violations({"src/plugins/v/v.cpp"}, read) ==
        std::vector<std::string>{"0 registration translation units, 1 expected"});
  CHECK(plugin_folder_violations({"src/plugins/u/u.cpp", "src/plugins/u/u.hpp"}, read) ==
        std::vector<std::string>{"src/plugins/u/u.cpp reaches the host header src/core/records/stream_id.hpp",
                                 "src/plugins/u/u.hpp reaches the host header src/core/records/stream_id.hpp"});
}

TEST_CASE("CH02 2.1.3, 2.3.1: no host header in the include closure of a built-in plug-in or of the template",
          "[services][headers]") {
  const fs::path plugins = tree_root() / "src" / "plugins";
  std::error_code ec;
  if (!fs::is_directory(plugins, ec)) SKIP("source tree not reachable from __FILE__");
  const Reader read = [](const std::string& f) { return tree_file(f); };
  std::set<std::string> folders;
  for (const fs::directory_entry& d : fs::directory_iterator(plugins)) {
    if (!d.is_directory()) continue;
    const std::string folder = d.path().filename().string();
    folders.insert(folder);
    std::vector<std::string> sources;
    for (const fs::directory_entry& f : fs::recursive_directory_iterator(d.path())) {
      const std::string ext = f.path().extension().string();
      if (!f.is_regular_file() || (ext != ".cpp" && ext != ".hpp" && ext != ".h")) continue;
      sources.push_back("src/plugins/" + folder + "/" + fs::relative(f.path(), d.path()).generic_string());
    }
    INFO(folder);
    CHECK(plugin_folder_violations(sources, read) == std::vector<std::string>{});
  }
  // The nine built-in plug-ins of CH09 and the template of CH02 2.7a.5.
  for (const char* name : {"_template", "dm", "edf", "hpedf", "mwmr", "tb", "vkb", "wb", "wedd", "wmdd"}) {
    INFO(name);
    CHECK(folders.count(name) == 1);
  }
  // The names resolve to tree files: ALG-VKB-v1 reaches two sim_base headers through its source.
  const std::set<std::string> vkb = include_closure("src/plugins/vkb/vkb.cpp", read);
  CHECK(vkb.count("src/core/num/int_bisect.hpp") == 1);
  CHECK(vkb.count("src/core/time.hpp") == 1);
}

TEST_CASE("CH02 2.3.1: the plug-in guard decides a host header that a plug-in reaches by a relative path",
          "[services][headers]") {
  const std::string guard =
      "#if defined(SIM_PLUGIN_TU)\n#error \"plug-in boundary: a host header was included from a plug-in translation "
      "unit (CH02 2.1.3, 2.3.1)\"\n#endif\n";
  const std::map<std::string, std::string> files = {
      {"include/pharos/types.hpp", "#include <cstdint>\n"},
      {"src/core/time.hpp", "#include <pharos/types.hpp>\n"},
      {"src/core/services.hpp", ""},
      // Self-contained: standard headers, the public API, sim_base and a relative name only.
      {"src/core/records/a.hpp", "#pragma once\n#include <cstdint>\n#include \"core/time.hpp\"\n#include \"b.hpp\"\n"},
      {"src/core/records/b.hpp", "#pragma once\n#include <pharos/types.hpp>\n"},
      {"src/core/records/c.hpp", "// SPDX-License-Identifier: MIT\n" + guard + "#pragma once\n#include <cstdint>\n"},
      {"src/core/records/d.hpp", "#pragma once\n#include \"c.hpp\"\n"},
      // A guard counts only above the first include of its file.
      {"src/core/records/e.hpp", "#include <cstdint>\n" + guard},
      // A name that resolves only against src/ (not a plug-in include root) does not compile in a plug-in unit.
      {"src/core/records/f.hpp", "#include \"core/services.hpp\"\n"},
      {"src/core/records/g.hpp", "#include <core/services.hpp>\n"},
      {"src/gui/h.hpp", "#include <imgui.h>\n"}};
  const Reader read = [&files](const std::string& f) -> std::optional<std::string> {
    const auto it = files.find(f);
    return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
  };
  CHECK(plugin_reach("src/core/records/a.hpp", read).files ==
        std::set<std::string>{"include/pharos/types.hpp", "src/core/records/a.hpp", "src/core/records/b.hpp",
                              "src/core/time.hpp"});
  CHECK(reachable_unguarded("src/core/records/a.hpp", read));
  CHECK(reachable_unguarded("src/core/records/b.hpp", read));
  CHECK_FALSE(reachable_unguarded("src/core/records/c.hpp", read));
  CHECK_FALSE(reachable_unguarded("src/core/records/d.hpp", read));
  CHECK(reachable_unguarded("src/core/records/e.hpp", read));
  CHECK_FALSE(reachable_unguarded("src/core/records/f.hpp", read));
  CHECK_FALSE(reachable_unguarded("src/core/records/g.hpp", read));
  CHECK(reachable_unguarded("src/gui/h.hpp", read));
}

TEST_CASE("CH02 2.1.3, 2.3.1: every host header under src/ that a plug-in reaches by a relative path stops it",
          "[services][headers]") {
  const fs::path src = tree_root() / "src";
  std::error_code ec;
  if (!fs::is_directory(src, ec)) SKIP("source tree not reachable from __FILE__");
  const Reader read = [](const std::string& f) { return tree_file(f); };
  std::size_t host = 0;
  for (const fs::directory_entry& f : fs::recursive_directory_iterator(src)) {
    const std::string ext = f.path().extension().string();
    if (!f.is_regular_file() || (ext != ".hpp" && ext != ".h")) continue;
    const std::string header = "src/" + fs::relative(f.path(), src).generic_string();
    if (plugin_includable(header)) continue;
    ++host;
    INFO(header);
    CHECK_FALSE(reachable_unguarded(header, read));
  }
  CHECK(host > 0);
  // The header of the record hasher's stream order is self-contained, so it carries the guard itself.
  const std::string stream_id = source_text("src/core/records/stream_id.hpp");
  CHECK(plugin_guard(stream_id));
  CHECK(stream_id.find('\n') + 1 == stream_id.find("#if defined(SIM_PLUGIN_TU)"));   // right after the SPDX line
}
