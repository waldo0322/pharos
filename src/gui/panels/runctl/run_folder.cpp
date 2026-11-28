// SPDX-License-Identifier: MIT
#include "gui/panels/runctl/run_folder.hpp"

#include <algorithm>
#include <cmath>

#include "gui/model/display_text.hpp"

namespace sim::gui::runctl {

namespace {

bool lower_hex(char c) noexcept { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

bool ends_with_separator(std::string_view s) noexcept { return !s.empty() && (s.back() == '/' || s.back() == '\\'); }

// A root written with '\' (a Windows path, also one joined from a '/' path) shows its whole folder with '\', as the
// engine's RunOutcome::run_folder; the same folder either way, without a mixed text.
std::string root_separators(std::string path, std::string_view root) {
  if (root.find('\\') != std::string_view::npos) std::replace(path.begin(), path.end(), '/', '\\');
  return path;
}

}  // namespace

bool is_config_hash(std::string_view hex) noexcept {
  if (hex.size() != kConfigHashDigits) return false;
  for (char c : hex) {
    if (!lower_hex(c)) return false;
  }
  return true;
}

std::optional<std::string> out_folder(std::string_view out_root, std::string_view config_hash) {
  if (out_root.empty() || !is_config_hash(config_hash)) return std::nullopt;
  std::string out(out_root);
  if (!ends_with_separator(out_root)) out += '/';
  out += 'h';
  out += config_hash.substr(0, kFolderHashDigits);
  return out;
}

std::string run_id(std::string_view scenario_id, std::int64_t master_seed, std::uint32_t run_index) {
  std::string id(scenario_id);
  id += '/';
  id += run_tag(master_seed, run_index);
  return id;
}

std::optional<std::string> run_folder(std::string_view out_root, std::string_view config_hash,
                                      std::string_view scenario_id, std::int64_t master_seed,
                                      std::uint32_t run_index) {
  if (scenario_id.empty() || master_seed < 0) return std::nullopt;
  std::optional<std::string> out = out_folder(out_root, config_hash);
  if (!out) return std::nullopt;
  *out += '/';
  *out += run_id(scenario_id, master_seed, run_index);
  return out;
}

// The run folder of EQ-13-006, or its text with the unknown h<hex12> part as "?" (13.3b.6 shows what has not arrived
// as "?"): (text, exact); exact is empty when a part is unknown.
std::pair<std::string, std::string> folder_text(std::string_view root, std::string_view hash, std::string_view scenario,
                                                std::int64_t seed, std::uint32_t index) {
  if (seed < 0) return {};
  if (std::optional<std::string> p = run_folder(root, hash, scenario, seed, index)) {
    std::string shown = root_separators(std::move(*p), root);
    return {shown, shown};
  }
  std::string t(root);
  if (!t.empty() && t.back() != '/' && t.back() != '\\') t += '/';
  t += 'h';
  t.append(kFolderHashDigits, '?');
  t += '/';
  t += run_id(scenario, seed, index);
  return {root_separators(std::move(t), root), {}};
}

double prefix_collision_probability(double n_configs) noexcept {
  const double pairs = n_configs * (n_configs - 1.0) / 2.0;
  return -std::expm1(-pairs / 281474976710656.0);  // 2^48
}

StartTarget start_target(UserEventArgs::StartChoice choice, std::string_view session_out_root,
                         std::string_view other_root) {
  using Choice = UserEventArgs::StartChoice;
  if (choice == Choice::OTHER_ROOT && !other_root.empty()) return StartTarget{std::string(other_root), false};
  return StartTarget{std::string(session_out_root), choice == Choice::OVERWRITE};
}

std::string session_after_choice(UserEventArgs::StartChoice choice, std::string_view session_out_root,
                                 std::string_view other_root) {
  if (choice == UserEventArgs::StartChoice::OTHER_ROOT && !other_root.empty()) return std::string(other_root);
  return std::string(session_out_root);
}

}  // namespace sim::gui::runctl
