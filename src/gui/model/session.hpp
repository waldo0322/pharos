// SPDX-License-Identifier: MIT
// GUI session file of CH13 13.6.2: <install_root>/gui/session.toml with the session.* keys. Not a configuration
// file: the engine never reads it, nothing of it enters a run, and its errors are not E-CFG but one status line.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace sim::gui {

enum class Theme : std::uint8_t { DARK, LIGHT };

struct Session {
  Theme theme = Theme::DARK;                 // session.theme
  double font_scale = 1.0;                   // session.font_scale, [0.75, 2.0]
  std::string out_root = "out";              // session.out_root; relative to <install_root>
  std::int64_t validate_debounce_us = 500000;  // session.validate_debounce_us, [0, 10000000]
  std::vector<std::string> recent_files;     // session.recent_files, newest first, at most 16

  std::vector<std::string> recent_results;
  bool start_paused = false;

  bool operator==(const Session&) const = default;
};

inline constexpr std::size_t kMaxRecentFiles = 16;

struct SessionLoad {
  Session session;
  bool found = false;            // the file existed
  bool rewrite = false;          // write the file back (missing, unreadable, or a key fell back to its default)
  std::vector<std::string> problems;  // one entry per problem, for the status line (English, fixed text)
};

// Parses session.toml bytes. A file that is not valid TOML gives all defaults (13.6.2, a file that cannot be read).
// SPEC-GAP: the spec does not say what one bad key does; that key alone falls back to its default and unknown keys
// are reported in problems. A language entry is ignored silently.
SessionLoad parse_session(std::string_view bytes);
std::string write_session(const Session& s);  // TOML text, keys in the 13.6.2 order

// Most recent first, no duplicates, at most kMaxRecentFiles.
void add_recent_result(Session& s, const std::string& path_utf8);
void add_recent_file(Session& s, const std::string& path_utf8);

// File helpers (UTF-8 paths; the development tree sits under a non-ASCII folder name).
SessionLoad load_session_file(const std::filesystem::path& file);
// Writes <file>.tmp and renames it over file. Returns an empty string or a short reason.
std::string save_session_file(const std::filesystem::path& file, const Session& s);

}  // namespace sim::gui
