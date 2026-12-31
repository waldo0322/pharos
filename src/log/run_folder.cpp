// SPDX-License-Identifier: MIT
// src/log/run_folder.cpp (sim_log). CH12 12.1.1 folder names, 12.1.3 DONE and its manifest, Algorithm 12.1 rename.
#include "log/run_folder.hpp"

#include <chrono>
#include <system_error>
#include <thread>
#include <vector>

#include "core/serial/number.hpp"
#include "core/utf8_path.hpp"

namespace sim::log {

namespace fs = std::filesystem;

namespace {

void append_padded(std::string& out, std::uint64_t v) {
  std::string digits;
  serial::append_uint(digits, v);
  if (digits.size() < 5) out.append(5 - digits.size(), '0');
  out += digits;
}

// "a/b/" -> "a/b": a run folder given with a trailing separator names the same folder, and its suffixed siblings must
// sit next to it, not inside it.
fs::path folder_name(const fs::path& p) {
  fs::path q = p;
  while (!q.empty() && !q.has_filename() && q.has_relative_path()) q = q.parent_path();
  return q;
}

fs::path with_suffix(const fs::path& p, const wchar_t* suffix) {
  fs::path q = folder_name(p);
  q += suffix;
  return q;
}

}  // namespace

std::string campaign_run_folder(std::string_view campaign_id, std::uint64_t cell, std::uint32_t run) {
  std::string s(campaign_id);
  s += "/c";
  append_padded(s, cell);
  s += "/r";
  append_padded(s, run);
  return s;
}

std::string single_run_folder(std::string_view scenario_id, std::int64_t master_seed, std::uint32_t run) {
  std::string s(scenario_id);
  s += "/s";
  serial::append_int(s, master_seed);
  s += "-r";
  append_padded(s, run);
  return s;
}

fs::path work_folder(const fs::path& run_dir) { return with_suffix(run_dir, L".tmp"); }
fs::path trash_folder(const fs::path& run_dir) { return with_suffix(run_dir, L".trash"); }

fs::path real_output_folder(const fs::path& dir) {
  std::error_code ec;
  fs::path real = fs::weakly_canonical(dir, ec);
  if (ec) real = fs::absolute(dir, ec).lexically_normal();
  return folder_name(real);
}

platform::FileLock lock_output(const fs::path& dir) {
  const fs::path file = with_suffix(real_output_folder(dir), L".lock");
  std::error_code ec;
  if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
  if (ec) return {};
  return platform::FileLock(file);
}

std::string lock_refusal(const platform::FileLock& lock, std::string_view what) {
  const std::string folder(what);
  if (lock.status() == platform::FileLock::Status::busy)
    return "Another PHAROS program is writing this " + folder + ". Wait for it to finish or choose another output folder.";
  return "PHAROS could not lock this " + folder + ". Check the output folder permissions and the .lock file.";
}

RunLock lock_finished_run(const fs::path& run_dir, std::string_view manifest) {
  const serial::JsonParseResult parsed = serial::parse_json(manifest);
  const serial::Value* run = parsed.value.find("run");
  const serial::Value* id = run != nullptr ? run->find("run_id") : nullptr;
  const serial::Value* campaign = run != nullptr ? run->find("campaign") : nullptr;
  std::error_code ec;
  RunLock lock;
  lock.dir = fs::canonical(run_dir, ec);
  if (ec) lock.dir = fs::absolute(run_dir / "manifest.json", ec).lexically_normal().parent_path();
  const char* what = "run";
  if (id != nullptr && id->is_string()) {
    lock.name = id->as_string();
    // A junction named after the campaign can lead to a folder with a different name.
    const fs::path recorded = core::path_from_utf8(lock.name);
    if (campaign != nullptr && campaign->is_object() && recorded.filename() == lock.dir.filename() &&
        recorded.parent_path().filename() == lock.dir.parent_path().filename()) {
      lock.file = lock_output(lock.dir.parent_path().parent_path());
      if (lock.file.status() != platform::FileLock::Status::failed) {
        lock.name = lock.name.substr(0, lock.name.find('/'));
        what = "campaign";
      }
    }
  }
  // A copied cell may have no writable place for a campaign lock. Never bypass a busy writer.
  if (lock.file.status() == platform::FileLock::Status::failed) lock.file = lock_output(lock.dir);
  if (lock.file.status() == platform::FileLock::Status::busy) lock.busy = lock_refusal(lock.file, what);
  return lock;
}

bool open_work_folder(const fs::path& run_dir) noexcept {
  try {
    std::error_code ec;
    const fs::path tmp = work_folder(run_dir);
    if (fs::exists(tmp, ec)) fs::remove_all(tmp, ec);
    if (ec) return false;
    fs::create_directories(tmp, ec);
    return !ec && fs::is_directory(tmp, ec);
  } catch (...) {
    return false;
  }
}

std::string done_text(std::string_view status_token, std::string_view result_hash_hex,
                      std::string_view manifest_sha256_hex) {
  std::string s;
  s += "status=";
  s += status_token;
  s += "\nresult_hash=";
  s += result_hash_hex;
  s += "\nmanifest_sha256=";
  s += manifest_sha256_hex;
  s += '\n';
  return s;
}

std::optional<DoneLines> parse_done(std::string_view text) {
  constexpr std::string_view kStatusTokens[] = {"OK",          "REJECTED", "ABORT_PLUGIN", "ABORT_NUMERIC",
                                                "ABORT_RESOURCE", "ABORT_IO", "ABORT_USER"};
  const auto lower_hex = [](std::string_view s, std::size_t n) {
    if (s.size() != n) return false;
    for (const char c : s) {
      if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
  };
  std::vector<std::string_view> lines;
  std::size_t pos = 0;
  while (pos < text.size()) {
    const std::size_t lf = text.find('\n', pos);
    if (lf == std::string_view::npos) return std::nullopt;  // the last line ends with LF too
    lines.push_back(text.substr(pos, lf - pos));
    pos = lf + 1;
  }
  if (lines.size() != 3) return std::nullopt;
  constexpr std::string_view kKeys[3] = {"status=", "result_hash=", "manifest_sha256="};
  for (std::size_t i = 0; i < 3; ++i) {
    if (!lines[i].starts_with(kKeys[i])) return std::nullopt;
    lines[i].remove_prefix(kKeys[i].size());
  }
  bool known = false;
  for (const std::string_view t : kStatusTokens) known = known || lines[0] == t;
  if (!known) return std::nullopt;
  const bool hash_ok = lines[0] == "REJECTED" ? lines[1].empty() : lower_hex(lines[1], 64);
  if (!hash_ok || !lower_hex(lines[2], 64)) return std::nullopt;
  return DoneLines{std::string(lines[0]), std::string(lines[1]), std::string(lines[2])};
}

std::optional<std::string> done_contradiction(const DoneLines& done, const serial::Value& manifest) {
  const serial::Value* run = manifest.find("run");
  const serial::Value* status = run != nullptr ? run->find("status") : nullptr;
  if (status == nullptr || !status->is_string() || status->as_string() != done.status) return "/run/status";
  const serial::Value* results = manifest.find("results");
  if (done.status == "REJECTED") {
    if (!done.result_hash.empty() || results == nullptr || !results->is_null()) return "/results";
    return std::nullopt;
  }
  if (results == nullptr || !results->is_object()) return "/results";
  const serial::Value* hash = results->find("result_hash");
  if (hash == nullptr || !hash->is_string() || hash->as_string() != done.result_hash) return "/results/result_hash";
  return std::nullopt;
}

platform::IoResult remove_tree(const fs::path& dir) noexcept {
  try {
    std::error_code ec;
    if (fs::is_regular_file(dir / "DONE", ec)) fs::remove(dir / "DONE", ec);
    else ec.clear();
    if (!ec) fs::remove_all(dir, ec);
    if (!ec) return platform::IoResult{};
    // The same classes as the platform layer's rename (CH02 2.4.6): a sharing, lock or access failure is busy. The
    // standard library reports the Win32 errors ERROR_SHARING_VIOLATION and ERROR_ACCESS_DENIED as permission_denied
    // and ERROR_LOCK_VIOLATION as no_lock_available.
    const bool busy = ec == std::errc::permission_denied || ec == std::errc::no_lock_available ||
                      ec == std::errc::device_or_resource_busy;
    return platform::IoResult{busy ? platform::IoStatus::busy : platform::IoStatus::failed,
                              static_cast<std::uint32_t>(ec.value())};
  } catch (...) {
    return platform::IoResult{platform::IoStatus::failed, 0};
  }
}

RenameOutcome publish_run_folder(const fs::path& run_dir, bool overwrite) noexcept {
  try {
    static const RenameSteps kPlatform{
        [](const fs::path& from, const fs::path& to) { return platform::rename_write_through(from, to); },
        [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); },
        [](const fs::path& dir) { return remove_tree(dir); }};
    return publish_run_folder(run_dir, overwrite, kPlatform);
  } catch (...) {
    return RenameOutcome{};
  }
}

namespace {

// "if <name>.trash exists: delete it recursively" of Algorithm 12.1, with the retry of its last comment: a sharing or
// access failure is tried again up to kRenameRetries times, kRenameRetryMs apart. A tree that stays is left for the
// next run of the same folder (its first delete); the caller goes on.
void delete_trash(const fs::path& trash, const RenameSteps& steps, RenameOutcome& out) {
  std::error_code ec;
  out.trash_left = false;
  if (!fs::exists(trash, ec)) return;
  for (int attempt = 0;; ++attempt) {
    const platform::IoResult r = steps.remove ? steps.remove(trash) : remove_tree(trash);
    if (r.ok()) return;
    if (r.status != platform::IoStatus::busy || attempt == kRenameRetries) break;
    ++out.delete_retries;
    steps.wait(kRenameRetryMs);
  }
  out.trash_left = fs::exists(trash, ec);
}

}  // namespace

RenameOutcome publish_run_folder(const fs::path& run_dir, bool overwrite, const RenameSteps& steps) noexcept {
  RenameOutcome out;
  try {
    std::error_code ec;
    const fs::path dir = folder_name(run_dir);
    const fs::path tmp = work_folder(dir);
    const fs::path trash = trash_folder(dir);
    delete_trash(trash, steps, out);   // leftover from a completed replacement
    bool moved_old = false;
    if (overwrite && fs::exists(dir, ec)) {
      out.last = steps.rename(dir, trash);
      if (!out.last.ok()) return out;
      moved_old = true;
    }
    for (int attempt = 0;; ++attempt) {
      out.last = steps.rename(tmp, dir);
      if (out.last.ok()) {
        out.renamed = true;
        break;
      }
      if (out.last.status != platform::IoStatus::busy || attempt == kRenameRetries) break;
      ++out.retries;
      steps.wait(kRenameRetryMs);
    }
    if (!out.renamed) {
      // A failed restoration leaves both folders for single-run recovery.
      if (moved_old) out.restore = steps.rename(trash, dir);
      return out;
    }
    delete_trash(trash, steps, out);
  } catch (...) {
    // Only an allocation failure gets here; `renamed` keeps what the rename did.
  }
  return out;
}

}  // namespace sim::log
