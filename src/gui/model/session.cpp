// SPDX-License-Identifier: MIT
#include "gui/model/session.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iterator>
#include <system_error>
#include <thread>

#include "core/serial/toml_tree.hpp"
#include "core/utf8_path.hpp"

namespace sim::gui {

namespace {

using serial::TomlValue;

void problem(SessionLoad& r, std::string text) {
  r.problems.push_back(std::move(text));
  r.rewrite = true;
}

}  // namespace

SessionLoad parse_session(std::string_view bytes) {
  SessionLoad r;
  r.found = true;
  const serial::TomlParseResult parsed = serial::parse_toml(bytes);
  if (!parsed.ok()) {
    problem(r, "session.toml is not readable TOML; defaults are used");
    return r;
  }
  const TomlValue* sec = parsed.root.find("session");
  if (sec == nullptr || !sec->is_table()) {
    problem(r, "session.toml has no [session] table; defaults are used");
    return r;
  }
  Session& s = r.session;
  for (const serial::TomlMember& m : sec->as_table()) {
    const TomlValue& v = m.value;
    if (m.key == "language") continue;  // language is not a setting of this GUI; the entry is skipped.
    if (m.key == "theme") {
      if (v.is_string() && v.as_string() == "DARK") {
        s.theme = Theme::DARK;
      } else if (v.is_string() && v.as_string() == "LIGHT") {
        s.theme = Theme::LIGHT;
      } else {
        problem(r, "session.theme is not DARK or LIGHT; DARK is used");
      }
    } else if (m.key == "font_scale") {
      if (v.is_float() && v.as_float() >= 0.75 && std::isfinite(v.as_float())) {
        s.font_scale = std::min(2.0, v.as_float());
      } else {
        problem(r, "session.font_scale is not a finite scale of at least 0.75; 1.0 is used");
      }
    } else if (m.key == "start_paused") {
      if (v.is_bool()) s.start_paused = v.as_bool();
      else problem(r, "session.start_paused must be true or false");
    } else if (m.key == "out_root") {
      if (v.is_string() && !v.as_string().empty()) {
        s.out_root = v.as_string();
      } else {
        problem(r, "session.out_root is not a non-empty string; \"out\" is used");
      }
    } else if (m.key == "validate_debounce_us") {
      if (v.is_int() && v.as_int() >= 0 && v.as_int() <= 10000000) {
        s.validate_debounce_us = v.as_int();
      } else {
        problem(r, "session.validate_debounce_us is not an integer in [0, 10000000]; 500000 is used");
      }
    } else if (m.key == "recent_files" || m.key == "recent_results") {
      bool ok = v.is_array() && v.as_array().size() <= kMaxRecentFiles;
      if (ok) {
        for (const TomlValue& e : v.as_array()) ok = ok && e.is_string();
      }
      if (ok) {
        auto& list = m.key == "recent_files" ? s.recent_files : s.recent_results;
        for (const TomlValue& e : v.as_array()) list.push_back(e.as_string());
      } else {
        problem(r, "session." + m.key + " is not an array of at most 16 strings; it is cleared");
      }
    } else {
      problem(r, "session." + m.key + " is not a session key; it is ignored");
    }
  }
  return r;
}

std::string write_session(const Session& s) {
  std::string out = "# PHAROS GUI session (CH13 13.6.2). Not a configuration file; the engine never reads it.\n";
  out += "[session]\ntheme = ";
  serial::append_toml_string(out, s.theme == Theme::LIGHT ? "LIGHT" : "DARK");
  out += "\nfont_scale = ";
  if (!serial::append_toml_value(out, TomlValue::real(s.font_scale))) out += "1.0";
  out += s.start_paused ? "\nstart_paused = true" : "\nstart_paused = false";
  out += "\nout_root = ";
  serial::append_toml_string(out, s.out_root);
  out += "\nvalidate_debounce_us = " + std::to_string(s.validate_debounce_us);
  auto paths = [&](const char* key, const std::vector<std::string>& entries) {
    out += std::string("\n") + key + " = [";
    for (std::size_t i = 0; i < entries.size(); ++i) {
      if (i) out += ", ";
      serial::append_toml_string(out, entries[i]);
    }
    out += "]";
  };
  paths("recent_files", s.recent_files);
  paths("recent_results", s.recent_results);
  out += "\n";
  return out;
}

static void remember(std::vector<std::string>& v, const std::string& path_utf8) {
  v.erase(std::remove(v.begin(), v.end(), path_utf8), v.end());
  v.insert(v.begin(), path_utf8);
  if (v.size() > kMaxRecentFiles) v.resize(kMaxRecentFiles);
}

void add_recent_file(Session& s, const std::string& path) { remember(s.recent_files, path); }
void add_recent_result(Session& s, const std::string& path) {
  if (path.empty()) return;
  const auto folder = core::path_from_utf8(path);
  std::erase_if(s.recent_results, [&](const std::string& other) {
    std::error_code ec;
    return other == path || std::filesystem::equivalent(folder, core::path_from_utf8(other), ec);
  });
  remember(s.recent_results, path);
}

SessionLoad load_session_file(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) {
    SessionLoad r;
    r.rewrite = true;  // 13.6.2: no file -> defaults and a new file
    return r;
  }
  const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return parse_session(bytes);
}

std::string save_session_file(const std::filesystem::path& file, const Session& s) {
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  std::filesystem::path tmp = file;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) return "cannot write session.toml.tmp";
    const std::string text = write_session(s);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out) return "cannot write session.toml.tmp";
  }
  // An indexer, virus scanner or sync client may hold session.toml for a moment: retry the replace briefly.
  for (int attempt = 0; attempt < 10; ++attempt) {
    std::filesystem::rename(tmp, file, ec);
    if (!ec) return {};
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return "cannot replace session.toml";
}

}  // namespace sim::gui
