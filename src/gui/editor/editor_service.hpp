// SPDX-License-Identifier: MIT
// IEditorService of the shell (gui/model/shell_services.hpp) on the real configuration resolver and registry: the
// scenario document (13.2.1), the save of 13.3.3, CH13 Algorithm 13.3 (dirty, H_file, H_in, debounce, cancel, worker,
// file watch) and the inputs of Algorithm 13.4. The shell's state machine decides the rows of 13.3a.2; this class gives
// their conditions and does their actions. The three editor screens read the document, the form and policy models and
// the last validation through the accessors below and change the document only through queue_edit().
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "app/preview.hpp"
#include "core/config/writer.hpp"
#include "gui/editor/atomic_save.hpp"
#include "gui/editor/form_model.hpp"
#include "gui/editor/setup_pages.hpp"
#include "gui/editor/policy_model.hpp"
#include "gui/editor/scenario_doc.hpp"
#include "gui/editor/validate_loop.hpp"
#include "gui/editor/validation.hpp"
#include "gui/model/shell_services.hpp"

namespace sim::gui::editor {

struct EditorConfig {
  const cfg::Schema* schema = nullptr;                   // the embedded schema (Schema::load_embedded)
  const core::registry::Registry* registry = nullptr;    // the embedded registry
  cfg::RegistrationTable plugins;                        // the build's plug-in registration table
  std::filesystem::path deploy_root;                     // CH10 10.1.2 second preset root; base of <rel_path>
  std::filesystem::path default_template;                // NEW without a path (13.2.1 "New from template")
  const app::IScenarioStage* scenario_stage = nullptr;   // stage S3 and the preview; nullptr: S0 - S2 only
  const cfg::FileSource* files = nullptr;                // validation reads; nullptr: the disk
  std::string version = cfg::kResolvedFileVersion;       // resolved-file version for the configuration hash
  std::string program_version = "0.0.0";                 // build tag, commit or program version for the saved header
  std::int64_t debounce_us = 300000;                     // session.validate_debounce_us (13.6.2)
  std::int64_t watch_interval_us = 500000;               // file watch period (13.3.4)
  bool threaded = true;                                  // false: the validation runs inside poll()
  std::string out_root = "out";                          // session.out_root (13.6.2)
};

// A change of the document queued by a screen. It is applied by the EDIT_VALUE event the screen raises next with an
// empty key (13.3a.2 rows 5, 10), so it reaches the document only in the states where the state machine accepts the
// edit (13.3.1, REQ-GUI-006). Edits not consumed by the end of the frame are dropped at the next poll.
using DocEditFn = std::function<EditResult(ScenarioDoc&)>;

struct SelectedSetupCell {
  std::string field;
  std::string cell;
  std::string source;
  std::string exact;
};

class EditorService final : public IEditorService {
 public:
  explicit EditorService(EditorConfig cfg);
  ~EditorService() override;

  // ---- IEditorService (rows of 13.3a.2)
  bool open(const std::string& path) override;
  bool prepare_open(const std::string& path) override;
  bool accept_open(const std::string& path) override;
  std::vector<std::string> open_messages() const override;
  void create(const UserEventArgs& args) override;
  // Hold the parsed copy across the shell's discard confirmation.
  bool prepare_template(const UserEventArgs& args);
  void edit(const UserEventArgs& args) override;
  SaveCheck check_save(const UserEventArgs& args) const override;
  void save(const UserEventArgs& args) override;
  bool hashes_match() const override;
  void record_h_in() override;
  void restart_validation() override;
  bool has_unsaved_edits() const override { return doc_.has_value() && dirty_; }
  void close() override;
  bool can_next_seed() const override;
  bool can_next_run() const override;
  void next_seed() override;
  void next_run() override;
  void poll(std::int64_t wall_us, std::vector<SystemEvent>& out) override;
  const GuiParams* validated_gui() const override;
  ScenarioIdentity identity() const override;
  std::string file_path() const override;
  std::filesystem::path changed_file() const { return watch_.changed_file(); }
  StartRequest start_request(UserEventArgs::StartChoice choice, const std::string& other_root) const override;
  std::shared_ptr<const PreviewData> preview() const override;
  std::span<const ValidationMessage> validation_messages() const override { return messages_; }

  // Setup selection belongs to the open document. Run overrides have independent scope.
  SetupPage page_for(ScreenId screen, const std::optional<Navigation>& navigation) const;
  SetupPage setup_page = SetupPage::Overview;
  std::optional<SetupPage> rendered_page;
  std::optional<std::pair<std::int64_t, Time>> visible_preview_subject;
  std::optional<std::vector<std::string>> baseline_components;
  std::optional<TomlValue> copied_policy_parameters;
  std::optional<std::pair<std::int64_t,std::int64_t>> baseline_random_inputs;
  bool duration_visible = false, seed_visible = false, index_visible = false;
  std::string inspected_path;
  std::optional<std::string> requested_parameter_copy;
  std::optional<SelectedSetupCell> selected_cell;
  bool random_run_only = false;
  bool random_inputs_open = true;
  bool destination_protects_baseline = false;
  bool seed_overridden() const { return seed_override_; }
  bool index_overridden() const { return index_override_; }

  // ---- screens
  const ScenarioDoc* doc() const noexcept { return doc_ ? &*doc_ : nullptr; }
  const FormModel& form() const noexcept { return form_; }
  const PolicyModel& policy() const noexcept { return policy_; }  // copy it to edit the slots, then write_policy
  void queue_edit(DocEditFn fn) { queued_.push_back(std::move(fn)); }
  const std::vector<std::string>& example_changes() const { return example_changes_; }
  // The last finished validation (messages for EVENTS, resolved values and layers for the key rows); nullptr before
  // the first one finished.
  const ValidationResult* last_validation() const noexcept { return last_.get(); }
  const ValidationResult* displayed_validation() const noexcept { return last_ ? last_.get() : previous_.get(); }
  Destination validation_destination(std::size_t index) const override;
  std::optional<ScreenId> field_screen(std::string_view path) const override;
  std::unique_ptr<IEditorService> candidate_editor() const override { return std::make_unique<EditorService>(cfg_); }
  EditorService* panel_editor() override { return this; }
  bool verified_source(const TrialBaseline& a, const std::string& source, bool* other_settings = nullptr) const override;
  std::vector<std::string> effective_components() const override;
  std::string copy_scenario(const UserEventArgs& args);
  std::string copy_candidate(const TrialBaseline& a, const UserEventArgs& args) override;
  bool has_policy_override() const override { return policy_override_.has_value(); }
  void clear_policy_override() override;
  const auto& policy_override() const { return policy_override_; }
  bool save_requires_copy() const override { return doc_ && (doc_->standard_origin() || doc_->from_run()); }
  bool needs_new_id() const override { return dirty_ && doc_ && doc_->standard_origin(); }
  std::string_view id_error(std::string_view id) const override { return new_id_error(form_, id); }
  bool validating() const noexcept override { return loop_->busy(); }
  // REQ-GUI-037: the field of every message of the last validation that has a path, message order.
  std::vector<FieldLocation> highlighted_fields() const;
  std::vector<cfg::Message> open_failure() const { return open_messages_; }  // S0 rows of the failed open
  std::vector<std::string> unknown_keys() const;                           // 13.3.3 unknown-keys list
  bool high_load_warning() const;  // 13.3.4: W-HIGHLOAD of the last validation, also shown in the status bar
  // 13.3.3: the first save of a commented file to its own path asks first (the screen or the shell asks, then saves).
  bool comment_question_due(const UserEventArgs& save_args) const override;
  void answer_comment_question() override;
  EditError last_edit_error() const noexcept { return last_edit_error_; }
  const SaveOutcome& last_save() const noexcept { return last_save_; }
  const std::string& save_error() const noexcept { return save_error_; }

  // ---- run control (13.2.4) and Algorithm 13.4
  std::optional<std::int64_t> master_seed() const noexcept { return seed_; }  // the seed box; nullopt when empty
  std::uint32_t run_index() const noexcept { return run_index_; }
  // H_cfg recorded with H_in (Algorithm 13.4 step 1), else of the last passed validation; empty when none.
  std::string config_hash() const override;
  const std::string& out_root() const noexcept { return cfg_.out_root; }
  void set_out_root(std::string root) { cfg_.out_root = std::move(root); }
  void set_debounce(std::int64_t us) noexcept { loop_->set_debounce(us); }

 private:
  std::optional<std::string> policy_assignment() const;
  ValidationInput make_input() const;
  void handle_result(std::shared_ptr<const ValidationResult> r, std::vector<SystemEvent>& out);
  void load_doc(ScenarioDoc d, std::optional<std::string> file_hash);
  std::string write_copy(const UserEventArgs& args,std::string_view protected_id);
  std::filesystem::path target_of(const UserEventArgs& args) const;
  bool save_refused(const UserEventArgs& args, const std::filesystem::path& target, bool* allow_replace = nullptr) const;
  std::string save_bytes(const UserEventArgs& args) const;

  EditorConfig cfg_;
  ValidationContext vctx_;
  FormModel form_;
  PolicyModel policy_;
  std::optional<ScenarioDoc> doc_;
  std::optional<ScenarioDoc> prepared_template_, prepared_open_;
  std::optional<std::string> prepared_hash_;
  std::string template_path_, template_id_;
  std::optional<std::vector<std::string>> policy_override_;
  std::optional<serial::TomlValue> policy_order_override_;
  mutable std::uint64_t unknown_revision_ = UINT64_MAX;
  mutable std::vector<std::string> unknown_paths_;
  bool seed_override_ = false, index_override_ = false;
  void sync_saved_random_inputs();
  bool dirty_ = false;
  std::vector<std::string> example_changes_;
  std::optional<std::string> h_file_;            // SHA-256 of the file at the last OPEN_SCENARIO or SAVE
  std::optional<std::int64_t> seed_;              // M of the seed box
  std::uint32_t run_index_ = 0;                   // rho of the run-index box
  std::shared_ptr<const ValidationResult> previous_;  // display only during policy validation
  std::shared_ptr<const ValidationResult> last_;  // last finished validation
  std::vector<ValidationMessage> messages_;       // its messages in the form of EVENTS (13.3.4)
  std::vector<InputFileState> h_in_;              // H_in
  std::string h_in_config_hash_;                  // H_cfg of the validation H_in was recorded with
  std::vector<cfg::Message> open_messages_;
  std::vector<DocEditFn> queued_;
  EditError last_edit_error_ = EditError::NONE;
  SaveOutcome last_save_;
  std::string save_error_;
  bool save_failed_ = false;                      // raise FILES_CHANGED at the next poll (see save())
  FileWatch watch_;
  mutable std::string policy_name_;               // identity() cache, valid for (doc revision, last_)
  mutable std::uint64_t policy_rev_ = UINT64_MAX;
  mutable const ValidationResult* policy_res_ = nullptr;
  std::unique_ptr<ValidationLoop> loop_;          // last member: its worker thread stops first
};

}  // namespace sim::gui::editor
