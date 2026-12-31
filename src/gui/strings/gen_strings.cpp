// SPDX-License-Identifier: MIT
// Build the embedded English GUI string table and check the keys used by the GUI (CH13 13.5.3).
// pharos_gui_strgen --out <file.cpp> --list <file>
// Each list entry is "en <path>" or "src <path>" (UTF-8).
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/toml_tree.hpp"
#include "gui/model/strings.hpp"

namespace {

using Table = std::map<std::string, std::string>;  // key -> text, sorted by key bytes

struct Inputs {
  std::vector<std::string> en, src;
};

bool read_file(const std::string& path, std::string* out) {
  std::ifstream in(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
  if (!in) return false;
  out->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return true;
}

struct Errors {
  int count = 0;
  void operator()(const std::string& text) {
    std::fprintf(stderr, "gen_strings: error: %s\n", text.c_str());
    ++count;
  }
};

void flatten(const sim::serial::TomlValue& v, const std::string& prefix, const std::string& file, Table& out,
             Errors& error) {
  for (const sim::serial::TomlMember& m : v.as_table()) {
    const std::string key = prefix.empty() ? m.key : prefix + "." + m.key;
    if (m.value.is_table()) {
      flatten(m.value, key, file, out, error);
    } else if (!m.value.is_string()) {
      error(file + ": " + key + " is not a string");
    } else if (!sim::gui::is_string_key(key)) {
      error(file + ": key " + key + " does not match ^[a-z][a-z0-9_]*(\\.[a-z][a-z0-9_]*)+$");
    } else if (!out.emplace(key, m.value.as_string()).second) {
      error(file + ": key " + key + " is defined twice");
    }
  }
}

Table load(const std::vector<std::string>& files, Errors& error) {
  Table t;
  for (const std::string& f : files) {
    std::string bytes;
    if (!read_file(f, &bytes)) {
      error("cannot read " + f);
      continue;
    }
    const sim::serial::TomlParseResult r = sim::serial::parse_toml(bytes);
    if (!r.ok()) {
      error(f + ": " + r.issues.front().detail);
      continue;
    }
    flatten(r.root, "", f, t, error);
  }
  return t;
}

bool ident_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// Keys of the call forms tr("..."), fmt("...", ...) and K("...").
void scan(const std::string& text, std::set<std::string>& used) {
  for (std::string_view name : {std::string_view("tr(\""), std::string_view("fmt(\""), std::string_view("K(\"")}) {
    for (std::size_t i = text.find(name); i != std::string::npos; i = text.find(name, i + 1)) {
      if (i > 0 && ident_char(text[i - 1])) continue;
      const std::size_t a = i + name.size();
      const std::size_t b = text.find('"', a);
      if (b == std::string::npos) break;
      const std::string key = text.substr(a, b - a);
      if (sim::gui::is_string_key(key)) used.insert(key);  // other literals (comments with examples) are not keys
    }
  }
}

// Table lookups also use literal keys, keys with a tooltip suffix and prefixes completed at run time.
void scan_literals(const std::string& text, const Table& en, std::set<std::string>& used) {
  for (std::size_t i = text.find('"'); i != std::string::npos; i = text.find('"', i + 1)) {
    const auto end = text.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.", i + 1);
    if (end == std::string::npos || end == i + 1 || text[end] != '"') continue;
    const auto key = text.substr(i + 1, end - i - 1);
    if (key.ends_with('.')) {
      // Screen titles have explicit keys. The geo prefix here is a configuration path.
      if (key == "panel." || key == "geo.") continue;
      for (auto it = en.lower_bound(key); it != en.end() && it->first.starts_with(key); ++it)
        used.insert(it->first);
    } else {
      if (en.contains(key)) used.insert(key);
      if (en.contains(key + "_tip")) used.insert(key + "_tip");
    }
  }
}

std::string literal(const std::string& s) {
  std::string o = "\"";
  bool after_octal = false;
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') {
      o += '\\';
      o += static_cast<char>(c);
      after_octal = false;
    } else if (c >= 0x20 && c < 0x7F) {
      // A digit right after an octal escape would read as part of it to the reader (MSVC warns C4125): the literal
      // is closed and continued ("\223" "31").
      if (after_octal && c >= '0' && c <= '9') o += "\" \"";
      o += static_cast<char>(c);
      after_octal = false;
    } else {
      char buf[8];
      std::snprintf(buf, sizeof buf, "\\%03o", c);
      o += buf;
      after_octal = true;
    }
  }
  return o + "\"";
}

}  // namespace

// wmain: the paths on the command line may hold non-ASCII folder names (the project folder does).
int wmain(int argc, wchar_t** argv) {
  const auto utf8 = [](const wchar_t* w) {
    const std::u8string u = std::filesystem::path(w).u8string();
    return std::string(u.begin(), u.end());
  };
  std::string out_path, list_path;
  for (int i = 1; i < argc; ++i) {
    const std::wstring a = argv[i];
    if (a == L"--out" && i + 1 < argc) {
      out_path = utf8(argv[++i]);
    } else if (a == L"--list" && i + 1 < argc) {
      list_path = utf8(argv[++i]);
    } else {
      std::fputs("usage: pharos_gui_strgen --out <file.cpp> --list <file>\n", stderr);
      return 2;
    }
  }
  std::string list;
  if (out_path.empty() || !read_file(list_path, &list)) {
    std::fprintf(stderr, "gen_strings: cannot read the input list\n");
    return 2;
  }
  Inputs in;
  std::size_t pos = 0;
  while (pos < list.size()) {
    std::size_t end = list.find('\n', pos);
    if (end == std::string::npos) end = list.size();
    std::string line = list.substr(pos, end - pos);
    pos = end + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.size() < 4) continue;
    const std::string kind = line.substr(0, line.find(' '));
    const std::string path = line.substr(line.find(' ') + 1);
    if (kind == "en") in.en.push_back(path);
    else if (kind == "src") in.src.push_back(path);
  }
  Errors error;
  const Table en = load(in.en, error);
  std::set<std::string> used;
  for (const std::string& f : in.src) {
    std::string text;
    if (read_file(f, &text)) {
      scan(text, used);
      scan_literals(text, en, used);
    }
  }
  for (const std::string& k : used) {
    if (!en.contains(k)) error("key " + k + " is used in the sources but not in en");
  }
  if (error.count > 0) return 2;

  std::string out =
      "// Generated by src/gui/strings/gen_strings.cpp from src/gui/strings/*.toml. Do not edit.\n"
      "#include \"gui/model/strings.hpp\"\n\nnamespace sim::gui {\n\nstd::span<const StringRow> string_rows() noexcept {\n"
      "  static constexpr StringRow kRows[] = {\n";
  for (const auto& [k, v] : en) {
    if (!used.contains(k)) std::printf("gen_strings: unused key %s\n", k.c_str());
    out += "      {" + literal(k) + ", " + literal(v) + "},\n";
  }
  out += "  };\n  return kRows;\n}\n\n}  // namespace sim::gui\n";
  std::ofstream o(std::filesystem::path(std::u8string(out_path.begin(), out_path.end())), std::ios::binary | std::ios::trunc);
  o.write(out.data(), static_cast<std::streamsize>(out.size()));
  if (!o) {
    std::fprintf(stderr, "gen_strings: cannot write %s\n", out_path.c_str());
    return 2;
  }
  std::printf("gen_strings: %zu keys, %zu used in the sources\n", en.size(), used.size());
  return 0;
}
