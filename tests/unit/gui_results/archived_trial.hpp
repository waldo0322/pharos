// SPDX-License-Identifier: MIT
#pragma once

#include "gui/model/demo_services.hpp"
#include "gui/replay/run_files.hpp"

namespace grt {
// The result screens consume a completed candidate and its verified baseline. Supply the
// recorded input identities at the editor boundary without re-executing either policy.
class ArchivedInputs final : public sim::gui::IEditorService {
 public:
  using Args = sim::gui::UserEventArgs;
  using Baseline = sim::gui::TrialBaseline;
  ArchivedInputs(Baseline a, Baseline b, std::string root)
      : a_(std::move(a)), b_(std::move(b)), root_(std::move(root)), components_(a_.components) {
    editor_.set_out_root(root_);
  }
  bool open(const std::string& path) override { return editor_.open(path); }
  bool prepare_open(const std::string& path) override { return editor_.prepare_open(path); }
  std::vector<std::string> open_messages() const override { return editor_.open_messages(); }
  void create(const Args& a) override { editor_.create(a); }
  void edit(const Args& a) override {
    if (a.field == Args::RunField::POLICY) {
      components_ = a.policy_plugins.value_or(a_.components);
      editor_.restart_validation();
    }
    else editor_.edit(a);
  }
  SaveCheck check_save(const Args& a) const override { return editor_.check_save(a); }
  void save(const Args& a) override { editor_.save(a); }
  bool hashes_match() const override { return editor_.hashes_match(); }
  void record_h_in() override { editor_.record_h_in(); }
  void restart_validation() override { editor_.restart_validation(); }
  bool has_unsaved_edits() const override { return editor_.has_unsaved_edits(); }
  void close() override { editor_.close(); }
  bool can_next_seed() const override { return editor_.can_next_seed(); }
  bool can_next_run() const override { return editor_.can_next_run(); }
  void next_seed() override { editor_.next_seed(); }
  void next_run() override { editor_.next_run(); }
  void poll(std::int64_t wall, std::vector<sim::gui::SystemEvent>& out) override { editor_.poll(wall, out); }
  const sim::gui::GuiParams* validated_gui() const override { return editor_.validated_gui(); }
  sim::gui::ScenarioIdentity identity() const override { return record().identity; }
  std::string file_path() const override { return editor_.file_path(); }
  sim::gui::StartRequest start_request(Args::StartChoice choice, const std::string& root) const override {
    return editor_.start_request(choice, root);
  }
  std::shared_ptr<const sim::gui::PreviewData> preview() const override { return {}; }
  std::string config_hash() const override { return record().config_hash; }
  bool has_policy_override() const override { return components_ == b_.components; }
  std::vector<std::string> effective_components() const override { return components_; }
  std::unique_ptr<IEditorService> candidate_editor() const override { return std::make_unique<ArchivedInputs>(a_, b_, root_); }
  bool verified_source(const Baseline& baseline, const std::string& source, bool* = nullptr) const override {
    const auto file = sim::gui::replay::path_from_utf8(source);
    const auto bytes = sim::gui::replay::read_whole_file(file);
    if (!bytes) return false;
    const auto digest = sim::gui::replay::sha256_hex(*bytes);
    return std::any_of(baseline.inputs.begin(), baseline.inputs.end(), [&](const auto& input) {
      return file.filename() == sim::gui::replay::path_from_utf8(input.first).filename() && digest == input.second;
    });
  }
 private:
  const Baseline& record() const { return components_ == b_.components ? b_ : a_; }
  Baseline a_, b_;
  std::string root_;
  std::vector<std::string> components_;
  sim::gui::DemoEditor editor_{0};
};
}  // namespace grt
