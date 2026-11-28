// SPDX-License-Identifier: MIT
// The run-folder files the RESULTS, MANIFEST and MODEL-CARD screens read (CH13 13.2.12, 13.2.14): DONE (CH12
// 12.1.3), manifest.json (12.7), summary.csv, targets.csv, tracks.csv (12.6) and model_card.md (12.9.1). Every file is
// read whole into memory and closed at once, so an overwrite can rename the folder while a screen shows it (13.3a.2,
// ADR-0134). Nothing here writes.
#pragma once

#include <cstdint>
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "core/serial/json.hpp"

namespace sim::gui::results {

// The three lines of DONE (CH12 12.1.3): status=<token>, result_hash=<64 hex>, manifest_sha256=<64 hex>.
struct DoneFile {
  bool present = false;
  bool well_formed = false;    // the strict form of replay::parse_done (gui/replay/run_files.hpp)
  std::string status;
  std::string result_hash;
  std::string manifest_sha256;
  std::string format_issue;
};
// The DONE bytes read by replay::parse_done; status and hashes stay empty when the text is not well formed.
DoneFile parse_done(std::string_view bytes);

struct FileText {
  bool present = false;        // the bytes were read
  std::string bytes;           // content
  bool unreadable = false;
  bool ok() const noexcept { return present; }
};

struct RunFiles {
  std::string folder;          // UTF-8, as the screen was given it
  DoneFile done;
  FileText manifest_json;
  std::optional<serial::Value> manifest;  // parsed manifest.json
  std::string manifest_error;             // JSON reader message when manifest.json is not JSON
  bool manifest_hash_differs = false;     // SHA-256 of manifest.json differs from DONE manifest_sha256
  // The manifest member a well-formed DONE contradicts although its manifest_sha256 authenticates the manifest
  // (log::done_contradiction: "/run/status", "/results" or "/results/result_hash"); nullopt otherwise.
  std::optional<std::string> done_contradiction;
  FileText summary;
  FileText targets;
  FileText tracks;
  FileText model_card_md;
  bool model_card_tex = false;            // model_card.tex exists
};

// Reads the files of the run folder dir (a missing file is marked, never an exception).
std::string display_path(const std::filesystem::path& path);
RunFiles load_run_files(const std::filesystem::path& dir);

// Stamp of the files a screen depends on: DONE and manifest.json (size and write time), and whether the two model-card
// files exist. A changed stamp means the folder was rewritten (RERUN_SAME with overwrite) or a card was made.
struct FolderStamp {
  std::int64_t done_size = -1, done_time = 0;
  std::int64_t manifest_size = -1, manifest_time = 0;
  std::array<std::int64_t, 6> report_times{};
  std::int64_t directory_time = 0;
  bool card_md = false, card_tex = false;
  bool operator==(const FolderStamp&) const = default;
};
FolderStamp folder_stamp(const std::filesystem::path& dir);

// Decides when a screen reloads its folder: at once for another folder, else when the stamp changed, checked at most
// once per check period of wall time (the stamp costs a few file-system calls).
class FolderWatch {
 public:
  static constexpr std::int64_t kCheckPeriodUs = 1'000'000;
  // True when folder must be (re)read now. The first call for a folder is always true.
  bool due(const std::string& folder, std::int64_t wall_us);
  void forget() noexcept { folder_.clear(); }   // the next due() reloads

 private:
  std::string folder_;
  FolderStamp stamp_;
  std::int64_t checked_us_ = 0;
};

}  // namespace sim::gui::results
