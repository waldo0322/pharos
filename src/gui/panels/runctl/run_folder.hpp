// SPDX-License-Identifier: MIT
// Output folder of a GUI run (CH13 13.3.5): the run folder of EQ-13-006, the prefix-collision probability of
// EQ-13-007, and where a Start writes for each answer of the existing-folder question (13.3a.2, REQ-GUI-038).
// Pure functions: the RUN-CONTROL screen shows the computed folder with them, and Algorithm 13.4 step 1 forms
// RunSpec::out_root with out_folder().
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "gui/model/shell_services.hpp"

namespace sim::gui::runctl {

inline constexpr std::size_t kConfigHashDigits = 64;  // H_cfg, CH10 EQ-10-003, lower-case hex
inline constexpr std::size_t kFolderHashDigits = 12;  // hex12 of EQ-13-006 (48 bits)

// True for exactly 64 lower-case hex digits (the text form of H_cfg).
bool is_config_hash(std::string_view hex) noexcept;

// <out> of EQ-13-006 (Algorithm 13.4 step 1): out_root + "/h" + hex12(H_cfg). nullopt when out_root is empty or
// config_hash is not an H_cfg text.
// SPEC-GAP: Algorithm 13.4 concatenates "/h" literally; a root that already ends in '/' or '\' gets no second
// separator, so a drive root "D:\" stays "D:\h<hex12>".
std::optional<std::string> out_folder(std::string_view out_root, std::string_view config_hash);

// CH12 12.1.1 run_id of a single run: <scenario_id>/s<M>-r<rho> with rho padded to at least 5 digits.
std::string run_id(std::string_view scenario_id, std::int64_t master_seed, std::uint32_t run_index);

// EQ-13-006: <out_root>/h<hex12(H_cfg)>/<scenario_id>/s<M>-r<rho>, without a trailing separator. nullopt when an
// input is outside its domain (empty root or scenario ID, no H_cfg text, M < 0).
std::optional<std::string> run_folder(std::string_view out_root, std::string_view config_hash,
                                      std::string_view scenario_id, std::int64_t master_seed,
                                      std::uint32_t run_index);

// Display path and copyable path (empty until the inputs identify a run).
std::pair<std::string, std::string> folder_text(std::string_view root, std::string_view hash, std::string_view scenario,
                                                std::int64_t seed, std::uint32_t index);

// EQ-13-007: p_coll = 1 - exp(-N (N - 1) / (2 * 2^48)), computed as -expm1(.) so that small N keep their digits.
double prefix_collision_probability(double n_configs) noexcept;

// Where one Start writes (Algorithm 13.4 step 1 and the 13.3a.2 overwrite dialog).
struct StartTarget {
  std::string out_root;   // root of the run folder
  bool overwrite = false; // RunSpec::overwrite
};
// choice NONE: session.out_root; OVERWRITE: session.out_root with overwrite; OTHER_ROOT: other_root without
// overwrite. SPEC-GAP: 13.3a.2 does not say whether the other root replaces session.out_root; with
// session_after_choice() it does, so the computed folder on RUN-CONTROL is where the run goes, and an overwrite after
// a second collision stays in the root that collided.
StartTarget start_target(UserEventArgs::StartChoice choice, std::string_view session_out_root,
                         std::string_view other_root);
// session.out_root after the user answered the existing-folder question (unchanged unless OTHER_ROOT with a root).
std::string session_after_choice(UserEventArgs::StartChoice choice, std::string_view session_out_root,
                                 std::string_view other_root);

}  // namespace sim::gui::runctl
