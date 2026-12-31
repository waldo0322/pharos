// SPDX-License-Identifier: MIT
// src/log/run_folder.hpp (sim_log). The run folder of CH12 12.1: folder names (12.1.1), the work folder <name>.tmp
// (Algorithm 12.1, CH02 Algorithm 2.3), the DONE file (12.1.3), DONE against its manifest (12.1.3, 12.7.1) and the
// final rename with retry (Algorithm 12.1).
// Paths are std::filesystem::path throughout, so folders under non-ASCII names work (CH02 2.10.4).
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "app/platform/platform.hpp"
#include "core/serial/json.hpp"

namespace sim::log {

// CH12 12.1.1: the run folder relative to <out>; <cell> and <run> are zero-padded to at least 5 digits, <M> has no
// leading zeros. The IDs must already satisfy their patterns (campaign.id, meta.id).
std::string campaign_run_folder(std::string_view campaign_id, std::uint64_t cell, std::uint32_t run);
std::string single_run_folder(std::string_view scenario_id, std::int64_t master_seed, std::uint32_t run);

// <name>.tmp and <name>.trash next to the run folder; a trailing separator of run_dir is ignored ("a/b/" is "a/b").
std::filesystem::path work_folder(const std::filesystem::path& run_dir);
std::filesystem::path trash_folder(const std::filesystem::path& run_dir);

// Resolve links and short names even when the last part of the output path does not exist yet.
std::filesystem::path real_output_folder(const std::filesystem::path& dir);
// Create only the parent, then lock <name>.lock beside the real run or campaign folder (CH12 12.1.1).
[[nodiscard]] platform::FileLock lock_output(const std::filesystem::path& dir);
// Why a command cannot write to a "run" or "campaign" whose lock it did not get, for the E-IO OUTPUT_CREATE line.
std::string lock_refusal(const platform::FileLock& lock, std::string_view what);

// The lock for a command that adds files to a finished run folder (CH12 12.1.1). manifest: the text of its manifest.json.
// A campaign run at its recorded c<cell>/r<run> takes the lock of the folder two levels above it.
struct RunLock {
  platform::FileLock file;
  std::filesystem::path dir;   // the real run folder for reading the manifest and writing the cards
  std::string name;   // the run path or campaign ID that the lock covers
  std::string busy;   // why the command has to stop while another program holds the lock, else empty
};
[[nodiscard]] RunLock lock_finished_run(const std::filesystem::path& run_dir, std::string_view manifest);

// CH02 Algorithm 2.3 "if path + '.tmp' exists: delete it recursively; create path + '.tmp'": removes a stale work
// folder and creates a new empty one (parents included). false on failure (the caller reports E-IO OUTPUT_CREATE).
bool open_work_folder(const std::filesystem::path& run_dir) noexcept;

// The three DONE lines of CH12 12.1.3, LF terminated. result_hash_hex is empty for REJECTED.
std::string done_text(std::string_view status_token, std::string_view result_hash_hex,
                      std::string_view manifest_sha256_hex);

// The DONE file read back (CH12 12.1.3), the one rule of every reader (campaign aggregation, replay, comparison,
// results): exactly three LF-terminated lines "status=<token>", "result_hash=<hash>", "manifest_sha256=<64 hex>" in
// this order, with one of the seven status tokens, a result hash of 64 lowercase hex digits (empty when the status is
// REJECTED) and a manifest hash of 64 lowercase hex digits; nullopt for any other text.
struct DoneLines {
  std::string status;           // run status token
  std::string result_hash;      // 64 lowercase hex digits (SHA256-RECORDS); empty when status is REJECTED
  std::string manifest_sha256;  // 64 lowercase hex digits
};
std::optional<DoneLines> parse_done(std::string_view text);

// DONE against the manifest it authenticates (CH12 12.1.3, 12.7.1, 12.7.5), the one check of every reader (campaign
// aggregation, the verified resume, replay, comparison, results): DONE's status is the manifest's run.status; for
// REJECTED its result hash is empty and results is null, otherwise its result hash is results.result_hash. The JSON
// Pointer of the first manifest member DONE contradicts ("/run/status", "/results" or "/results/result_hash");
// nullopt when they agree.
std::optional<std::string> done_contradiction(const DoneLines& done, const serial::Value& manifest);

// Algorithm 12.1, last steps: after single-run recovery, discard leftover .trash from a completed replacement.
// With overwrite, move the destination to .trash. Publish .tmp with a write-through rename. On failure keep .tmp
// and try once to restore the displaced folder. Report a failed restoration and leave .trash for recovery.
// Only the publication rename and the two .trash deletes retry a busy failure, kRenameRetries times kRenameRetryMs
// apart.
inline constexpr int kRenameRetries = 10;
inline constexpr int kRenameRetryMs = 100;
struct RenameOutcome {
  bool renamed = false;
  int retries = 0;                    // rename retries used (wall clock only; never in a result, CH12 12.1.3)
  platform::IoResult last{};          // the last rename result before restoration
  std::optional<platform::IoResult> restore{};   // present when restoration was attempted
  int delete_retries = 0;             // retries of the two .trash deletes together
  bool trash_left = false;            // a .trash folder could not be deleted (it stays; the next run tries again)
};
RenameOutcome publish_run_folder(const std::filesystem::path& run_dir, bool overwrite) noexcept;

// The recursive delete of a folder with the outcome classes of the platform layer: ok (deleted, or not there), busy
// (a sharing, lock or access failure: another process holds a file below it), failed. The tree may be partly
// deleted after a failure. DONE goes first, so what a failed deletion leaves is never taken for a run.
platform::IoResult remove_tree(const std::filesystem::path& dir) noexcept;

// The platform steps of publish_run_folder: the write-through rename, the wait between attempts and the recursive
// delete. The overload below takes them as arguments so that the retry paths can be tested without racing the wall
// clock; the one above uses platform::rename_write_through, a sleep and remove_tree. An empty `remove` means
// remove_tree.
struct RenameSteps {
  std::function<platform::IoResult(const std::filesystem::path& from, const std::filesystem::path& to)> rename;
  std::function<void(int ms)> wait;
  std::function<platform::IoResult(const std::filesystem::path& dir)> remove{};
};
RenameOutcome publish_run_folder(const std::filesystem::path& run_dir, bool overwrite,
                                 const RenameSteps& steps) noexcept;

}  // namespace sim::log
