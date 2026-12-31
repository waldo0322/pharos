// SPDX-License-Identifier: MIT
#include "app/policy_comparison.hpp"
#include "gui/panels/compare/compare_service.hpp"

#include <algorithm>
#include <iterator>
#include <utility>
#include <charconv>
#include "gui/panels/compare/compare_folder.hpp"

#include "core/config/hash.hpp"
#include "core/config/schema.hpp"
#include "gui/panels/compare/compare_text.hpp"
#include "gui/replay/run_files.hpp"

namespace sim::gui::compare {

namespace {

std::vector<std::string> k0_or_empty(std::string& error) {
  std::optional<std::vector<std::string>> k0 = embedded_result_key_exclusions(&error);
  return k0 ? std::move(*k0) : std::vector<std::string>{};
}

}  // namespace

std::optional<std::vector<std::string>> embedded_result_key_exclusions(std::string* error) {
  std::optional<core::config::Schema> s = core::config::Schema::load_embedded(error);
  if (!s) return std::nullopt;
  return result_key_exclusions(core::config::hash_exclusions(*s));
}

CompareService::CompareService(const Strings& strings, replay::RunStaticBuilder run_static)
    : strings_(&strings), replay_(strings, run_static), k0_(k0_or_empty(setup_error_)), run_static_(run_static),
      pair_(std::make_unique<CompareSession>(k0_, run_static_)) {
  std::string err;
  schema_ = replay::embedded_manifest_schema(&err);
  if (!schema_ && setup_error_.empty()) setup_error_ = err;
}

CompareService::~CompareService() { close(); }

std::optional<TrialBaseline> CompareService::read_baseline(const std::string& path) const {
  if (!schema_ || path.empty()) return {};
  std::error_code ec;
  const auto dir = std::filesystem::canonical(replay::path_from_utf8(path), ec);
  CompareFolder verified;
  auto& run = verified.folder;
  TrialBaseline a;
  if (ec || !check_compare_folder(dir, *schema_, verified).ok() || run.done_status != "OK") return {};
  a.manifest_hash = verified.manifest_hash;
  const auto& config = *run.manifest.find("config");
  const auto& identity = *run.manifest.find("run");
  a.folder = replay::path_to_utf8(dir);
  a.result_hash = run.result_hash;
  a.config_hash = config.find("hash")->as_string();
  a.identity.scenario_id = identity.find("scenario_id")->as_string();
  a.identity.policy_name = run_head(run).policy_name;
  const auto& seed = identity.find("master_seed")->as_string();
  const auto parsed = std::from_chars(seed.data(), seed.data() + seed.size(), a.identity.master_seed);
  if (parsed.ec != std::errc{} || parsed.ptr != seed.data() + seed.size() || a.identity.master_seed < 0) return {};
  a.identity.run_index = static_cast<std::uint32_t>(identity.find("run_index")->as_int());
  if (!app::campaign::role_owner(run.manifest, "L1")) return {};
  for (const auto& plugin : run.manifest.find("plugins")->as_array()) {
    const auto& id = plugin.find("alg_id")->as_string();
    if (std::find(a.components.begin(), a.components.end(), id) == a.components.end()) a.components.push_back(id);
  }
  const auto* resolved = config.find("resolved");
  const auto* policy = resolved ? resolved->find("policy") : nullptr;
  if (const auto* order = policy ? policy->find("order") : nullptr; order && order->is_array()) {
    a.delivery_order.emplace();
    for (const auto& id : order->as_array()) {
      if (!id.is_string()) return {};
      a.delivery_order->push_back(id.as_string());
    }
  }
  // The two resolved files that the run wrote are not its inputs. A run made from a resolved file lists that input
  // before the written file of the same name (CH12 12.7.1), so only the last entry of each name is left out.
  const auto& files = config.find("files")->as_array();
  for (auto f = files.begin(); f != files.end(); ++f) {
    const auto& name = f->find("path")->as_string();
    const bool written = (name == "config.resolved.toml" || name == "scenario.resolved.toml") &&
        std::none_of(std::next(f), files.end(), [&](const auto& later) { return later.find("path")->as_string() == name; });
    if (!written) a.inputs.emplace_back(name, f->find("sha256")->as_string());
  }
  return a;
}

bool CompareService::open_run(const std::string& folder) {
  pair_->close();
  setup_refused_ = false;
  mode_ = Mode::RUN;
  return replay_.open_run(folder);
}

std::string CompareService::stage_replacement(const std::string& a, const std::string& b, bool keep_baseline) {
  if (!schema_ || !pair_->is_open()) return "The original comparison is unavailable.";
  auto verified = std::make_unique<CompareSession>(k0_, run_static_);
  verified->generation_ = pair_->generation();
  if (!verified->open(replay::path_from_utf8(a), replay::path_from_utf8(b), *schema_))
    return refusals_text(*strings_, verified->refusals());
  const auto& original = pair_->report()->runs[0];
  const auto& candidate = verified->report()->runs[0];
  std::error_code ec;
  if (keep_baseline && (!std::filesystem::equivalent(replay::path_from_utf8(original.folder_path), replay::path_from_utf8(a), ec) ||
      original.manifest_hash != candidate.manifest_hash))
    return "Baseline A changed. Restore the original verified run folder.";
  if (verified->report()->runs[0].scenario_id != verified->report()->runs[1].scenario_id)
    return "The selected candidate must have the same scenario as Baseline A.";
  replacement_ = std::move(verified);
  replacement_paths_ = {a,b};
  return {};
}

bool CompareService::open_pair(const std::string& a, const std::string& b) {
  mode_ = Mode::PAIR;
  setup_refused_ = !setup_error_.empty() || !schema_;
  if (setup_refused_) return false;
  if (replacement_ && replacement_paths_ == std::array{a,b}) {
    pair_ = std::move(replacement_);
    replacement_paths_ = {};
  } else if (!pair_->open(replay::path_from_utf8(a), replay::path_from_utf8(b), *schema_)) return false;
  replay_.close();
  return true;
}

std::string CompareService::last_error() const {
  switch (mode_) {
    case Mode::RUN: return replay_.last_error();
    case Mode::PAIR:
      if (setup_refused_) return strings_->fmt("compare.refuse.setup", {{"detail", setup_error_}});
      return pair_->refusals().empty() ? std::string() : refusals_text(*strings_, pair_->refusals());
    case Mode::NONE: break;
  }
  return {};
}

void CompareService::close() {
  replay_.close();
  pair_->close();
  mode_ = Mode::NONE;
  setup_refused_ = false;
}

void CompareService::fill(ViewModel& vm, std::int64_t wall_us) {
  switch (mode_) {
    case Mode::RUN: replay_.fill(vm, wall_us); return;
    case Mode::PAIR:
      if (pair_->is_open()) {
        pair_->frame(vm, wall_us);
        vm = pair_->view(Side::A);
        vm.compare = pair_.get();  // the COMPARE screen draws the two view models of the pair
        return;
      }
      break;
    case Mode::NONE: break;
  }
  vm.source = ViewSource::REPLAY;
  vm.wall_us = wall_us;
}

void CompareService::set_speed(std::int64_t s_pm, std::int64_t wall_us) {
  if (mode_ == Mode::RUN) replay_.set_speed(s_pm, wall_us);
  if (mode_ == Mode::PAIR) pair_->set_speed(s_pm, wall_us);
}

void CompareService::seek(Time t_us, std::int64_t wall_us) {
  if (mode_ == Mode::RUN) replay_.seek(t_us, wall_us);
  if (mode_ == Mode::PAIR) pair_->seek(t_us, wall_us);
}

void CompareService::toggle(std::int64_t wall_us) {
  if (mode_ == Mode::RUN) replay_.toggle(wall_us);
  if (mode_ == Mode::PAIR && pair_->axis_phase() == AxisPhase::READY &&
      (pair_->showing_playback || pair_->clock().playing())) pair_->toggle(wall_us);
}

const GuiParams* CompareService::run_gui() const noexcept {
  switch (mode_) {
    case Mode::RUN: return replay_.run_gui();
    case Mode::PAIR: return pair_->run_gui();
    case Mode::NONE: break;
  }
  return nullptr;
}

}  // namespace sim::gui::compare
