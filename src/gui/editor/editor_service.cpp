// SPDX-License-Identifier: MIT
#include "gui/editor/editor_service.hpp"

#include <limits>
#include <algorithm>
#include <system_error>
#include <utility>

#include "core/config/resolve.hpp"
#include "core/config/hash.hpp"
#include "core/config/writer.hpp"
#include "core/config/values.hpp"
#include "core/hash/sha256.hpp"
#include "core/utf8_path.hpp"
#include "gui/editor/doc_writer.hpp"
#include "gui/model/strings.hpp"

namespace sim::gui::editor {
namespace {

namespace fs = std::filesystem;
using serial::TomlValue;

std::string utf8(const fs::path& p) {
  const std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
}

std::string save_failure(const fs::path& target, SaveOutcome outcome) {
  std::string text = Strings{}.tr(save_error_key(outcome.error));
  if (outcome.os_error) text += " (OS error " + std::to_string(outcome.os_error) + ")";
  if (!target.empty()) text += "\n" + utf8(target);
  if (!outcome.left.empty()) text += "\n" + Strings{}.fmt("editor.save.left", {{"file", utf8(outcome.left)}});
  return text;
}

fs::path normal_abs(const fs::path& p) {
  if (p.empty()) return p;
  std::error_code ec;
  const fs::path a = fs::absolute(p, ec);
  return (ec ? p : a).lexically_normal();
}

std::optional<std::int64_t> int_at(const TomlValue& t, std::string_view path) {
  const TomlValue* v = t.find_path(path);
  return v != nullptr && v->is_int() ? std::optional<std::int64_t>(v->as_int()) : std::nullopt;
}

const TomlValue* source_order(const ScenarioDoc* doc, const ValidationResult* validated) {
  if (doc) if (const auto* own = doc->find("policy.order")) return own;
  if (validated) {
    for (auto it = validated->presets.rbegin(); it != validated->presets.rend(); ++it)
      if (const auto* value = it->tree.find_path("policy.order")) return value;
  }
  return nullptr;
}

std::string sha_hex(std::string_view bytes) { return hash::to_hex(hash::sha256(bytes)); }

}  // namespace

EditorService::EditorService(EditorConfig cfg)
    : cfg_(std::move(cfg)), form_(*cfg_.schema), policy_(*cfg_.registry, cfg_.plugins) {
  vctx_.schema = cfg_.schema;
  vctx_.registry = cfg_.registry;
  vctx_.plugins = cfg_.plugins;
  vctx_.deploy_root = cfg_.deploy_root;
  vctx_.scenario_stage = cfg_.scenario_stage;
  vctx_.files = cfg_.files;
  loop_ = std::make_unique<ValidationLoop>(
      [ctx = vctx_](ValidationInput in, const std::atomic<bool>& cancel) {
        return run_validation(ctx, std::move(in), cancel);
      },
      [this] { return make_input(); }, ValidationLoop::Options{cfg_.debounce_us, cfg_.threaded});
}

EditorService::~EditorService() { loop_.reset(); }

// ------------------------------------------------------------------------------------------------- document

void EditorService::load_doc(ScenarioDoc d, std::optional<std::string> file_hash) {
  loop_->cancel_all();
  copied_policy_parameters.reset();
  clear_policy_override();
  doc_ = std::move(d);
  example_changes_.clear();
  dirty_ = !file_hash.has_value();  // a document from a template is unsaved
  h_file_ = std::move(file_hash);
  unknown_revision_ = UINT64_MAX;
  setup_page = SetupPage::Overview;
  inspected_path.clear();
  selected_cell.reset();
  random_run_only = doc_->standard_origin();
  seed_override_ = index_override_ = false;
  sync_saved_random_inputs();
  previous_.reset();
  last_.reset();
  messages_.clear();
  h_in_.clear();
  h_in_config_hash_.clear();
  queued_.clear();
  last_edit_error_ = EditError::NONE;
  last_save_ = {};
  save_error_.clear();
  save_failed_ = false;
  watch_.clear();
  if (h_file_ && !doc_->file().empty()) watch_.expect(normal_abs(doc_->file()), h_file_);
  loop_->request();
}

bool EditorService::open(const std::string& path) {
  return prepare_open(path) && accept_open(path);
}

bool EditorService::prepare_open(const std::string& path) {
  prepared_open_.reset();
  open_messages_.clear();
  const fs::path p = normal_abs(core::path_from_utf8(path));
  const cfg::DiskFileSource disk;
  std::optional<std::string> bytes = (cfg_.files != nullptr ? *cfg_.files : disk).read(p);
  const std::optional<std::string> hash = bytes ? std::optional<std::string>(sha_hex(*bytes)) : std::nullopt;
  OpenResult r = open_scenario(std::move(bytes), p, cfg::relative_source_path(p, cfg_.deploy_root, p.parent_path()));
  if (!r.doc) {
    open_messages_.assign(r.log.messages().begin(), r.log.messages().end());
    return false;
  }
  prepared_open_ = std::move(r.doc);
  prepared_hash_ = hash;
  return true;
}

bool EditorService::accept_open(const std::string& path) {
  if (!prepared_open_ || normal_abs(core::path_from_utf8(path)) != prepared_open_->file()) return false;
  load_doc(std::move(*prepared_open_), std::move(prepared_hash_));
  prepared_open_.reset();
  return true;
}

Destination EditorService::validation_destination(std::size_t index) const {
  Destination to = IEditorService::validation_destination(index);
  if (!doc_ || !last_ || index >= last_->messages.size()) return to;
  if (validating()) {
    to.detail += "  The inputs have changed since this check.";
    return to;
  }
  const cfg::Message& m = last_->messages[index];
  to.time_us = m.t_us;
  to.target_id = m.target_id;
  if (m.source.rank == cfg::SourceRank::kPreset) {
    const auto presets = doc_->presets();
    const auto name = utf8(core::path_from_utf8(m.source.where).stem());
    if (std::find(presets.begin(), presets.end(), name) != presets.end()) {
      to.kind = DestinationKind::PRESET;
      to.path = name;
    }
    return to;
  }

  const auto element_path = [&](Section section, std::size_t i, const std::string& field) {
    auto path = doc_->element_path(section, i, field);
    if (path.empty()) path = std::string(section_key(section)) + "[" + std::to_string(i) + "]." + field;
    return path;
  };
  if (m.target_id >= 0) {
    if (const auto group = last_->source_groups.find(m.target_id); group != last_->source_groups.end()) {
      if (auto i = doc_->element_by_name(Section::GROUP, group->second)) {
        to.kind = DestinationKind::FIELD;
        to.path = element_path(Section::GROUP, *i, "name");
      }
    } else if (last_->config && last_->provenance) {
      const auto* targets = last_->config->tree.find("target");
      for (std::size_t i = 0; targets && targets->is_array() && i < doc_->element_count(Section::TARGET); ++i) {
        const auto at = last_->provenance->resolved_index(Section::TARGET, i);
        if (!at || *at >= targets->as_array().size()) continue;
        if (int_at(targets->as_array()[*at], "id") == m.target_id) {
          to.kind = DestinationKind::FIELD;
          to.path = element_path(Section::TARGET, i, "name");
          break;
        }
      }
    }
    if (to.kind == DestinationKind::MESSAGE) to.detail += "  No authored source is available for this target.";
    return to;
  }

  const auto loc = form_.locate(m.path, *doc_);
  const auto screen = field_screen(m.path);
  if (!loc || !screen || (loc->section && !loc->element)) return to;
  to.screen = *screen;
  to.kind = DestinationKind::FIELD;
  to.path = loc->field ? loc->field->path : loc->field_path;
  if (const auto star = to.path.find('*'); star != std::string::npos) to.path.replace(star, 1, loc->cls);
  std::string_view source = m.path;
  std::string rel = to.path;
  if (loc->section) {
    if (loc->field) rel.erase(0, rel.find('.') + 1);
    to.path = loc->unknown_key ? std::string(section_key(*loc->section)) + "[" + std::to_string(*loc->element) + "]." + rel
                               : element_path(*loc->section, *loc->element, rel);
    const auto close = source.find("].");
    if (close != std::string_view::npos) source.remove_prefix(close + 2);
  }
  if (source.starts_with(rel)) to.subfield = source.substr(rel.size());
  return to;
}

SetupPage EditorService::page_for(ScreenId screen, const std::optional<Navigation>& nav) const {
  if (rendered_page) return *rendered_page;
  if (screen == ScreenId::RUN_CONTROL) return SetupPage::Run;
  if (nav && nav->to.screen == screen) {
    const auto& to = nav->to;
    if (to.kind == DestinationKind::PRESET) return SetupPage::Presets;
    if (to.kind == DestinationKind::SCREEN) {
      for (const auto& d : setup_destinations) if (d.name == to.path) return d.page;
    }
    if (to.kind == DestinationKind::FIELD && doc_) {
      if (auto loc = form_.locate(to.path, *doc_)) {
        if (loc->unknown_key) return SetupPage::Repair;
        if (loc->field) return field_owner(loc->field->path).page;
      }
    }
    if (to.kind == DestinationKind::SECTION) {
      const auto page = field_owner(to.path + ".").page;
      if (page != SetupPage::None) return page;
    }
  }
  if (setup_page != SetupPage::Overview && destination(setup_page).screen == screen) return setup_page;
  if (screen == ScreenId::POLICY) return SetupPage::Policy;
  return screen == ScreenId::SCENARIO ? SetupPage::Flights : SetupPage::Audit;
}

void EditorService::sync_saved_random_inputs() {
  if (!doc_) return;
  if (!seed_override_) seed_ = int_at(doc_->tree(), "run.master_seed");
  if (!index_override_) {
    const auto index = int_at(doc_->tree(), "run.index").value_or(0);
    run_index_ = index >= 0 && index <= UINT32_MAX ? static_cast<std::uint32_t>(index) : 0;
  }
}

std::optional<ScreenId> EditorService::field_screen(std::string_view path) const {
  if (!doc_) return {};
  const auto loc = form_.locate(path, *doc_);
  if (!loc) return {};
  if (loc->unknown_key || loc->section || !loc->field) return ScreenId::SCENARIO;
  switch (loc->field->screen) {
    case Screen::SETTINGS: return ScreenId::SETTINGS;
    case Screen::POLICY: return ScreenId::POLICY;
    case Screen::SCENARIO: return ScreenId::SCENARIO;
    default: return {};
  }
}

std::vector<std::string> EditorService::open_messages() const {
  std::vector<std::string> out;
  for (const cfg::Message& m : open_messages_) out.push_back(m.line());
  return out;
}

bool EditorService::prepare_template(const UserEventArgs& args) {
  prepared_template_.reset();
  open_messages_.clear();
  const std::string id = args.text.empty() ? "SCN-NEW" : args.text;
  if (!id_error(id).empty()) return false;
  const fs::path path = normal_abs(args.path.empty() ? cfg_.default_template : core::path_from_utf8(args.path));
  const cfg::DiskFileSource disk;
  auto parsed = open_scenario((cfg_.files ? *cfg_.files : disk).read(path), path, utf8(path.filename()));
  if (!parsed.doc) {
    open_messages_.assign(parsed.log.messages().begin(), parsed.log.messages().end());
    return false;
  }
  prepared_template_ = ScenarioDoc::from_template(*parsed.doc, id);
  template_path_ = args.path;
  template_id_ = args.text;
  return true;
}

void EditorService::create(const UserEventArgs& args) {
  if ((!prepared_template_ || args.path != template_path_ || args.text != template_id_) && !prepare_template(args))
    return;
  load_doc(std::move(*prepared_template_), std::nullopt);
  prepared_template_.reset();
}

void EditorService::edit(const UserEventArgs& args) {
  save_error_.clear();
  last_edit_error_ = EditError::NONE;
  using RunField = UserEventArgs::RunField;
  if (args.field == RunField::SEED) {  // 13.2.4: the boxes do not touch the file and do not set dirty
    if (args.value >= 0) { seed_ = args.value; seed_override_ = true; }
    else if (args.value == -1) { seed_override_ = false; sync_saved_random_inputs(); }
  } else if (args.field == RunField::RUN_INDEX) {
    if (args.value >= 0 && args.value <= std::numeric_limits<std::uint32_t>::max()) {
      run_index_ = static_cast<std::uint32_t>(args.value);
      index_override_ = true;
    } else if (args.value == -1) { index_override_ = false; sync_saved_random_inputs(); }
  } else if (args.field == RunField::POLICY) {
    const auto prior_order = std::move(policy_order_override_);
    clear_policy_override();
    if (args.policy_plugins) {
      policy_override_.emplace();
      for (const auto& id : *args.policy_plugins)
        if (std::find(policy_override_->begin(), policy_override_->end(), id) == policy_override_->end())
          policy_override_->push_back(id);
      const auto* order = prior_order ? &*prior_order : source_order(doc_ ? &*doc_ : nullptr,displayed_validation());
      auto recorded = TomlValue::array();
      if (args.policy_delivery_order) {
        for (const auto& id : *args.policy_delivery_order) recorded.as_array().push_back(TomlValue::string(id));
        order = recorded.as_array().empty() ? nullptr : &recorded;
      }
      const auto fields = policy_values(*policy_override_,order);
      if (const auto* next = fields.find("order")) policy_order_override_ = *next;
      else if (args.policy_delivery_order) policy_order_override_ = TomlValue::array();
    }
  } else if (doc_) {
    const std::uint64_t before = doc_->revision();
    if (!args.key.empty()) {
      const EditResult r = doc_->set_value(args.key, args.text);
      if (!r.ok()) last_edit_error_ = r.error;
    } else {
      for (DocEditFn& fn : queued_) {
        const EditResult r = fn(*doc_);
        if (!r.ok()) last_edit_error_ = r.error;
      }
    }
    queued_.clear();
    if (doc_->revision() != before) {
      dirty_ = true;
      if (doc_->standard_origin()) {
        example_changes_ = doc_->changed_settings();
        dirty_ = !example_changes_.empty();
      }
      sync_saved_random_inputs();
    }
  }
  loop_->request();
}

void EditorService::close() {
  selected_cell.reset();
  loop_->cancel_all();
  clear_policy_override();
  doc_.reset();
  dirty_ = false;
  h_file_.reset();
  seed_.reset();
  run_index_ = 0;
  previous_.reset();
  last_.reset();
  messages_.clear();
  h_in_.clear();
  h_in_config_hash_.clear();
  open_messages_.clear();
  queued_.clear();
  watch_.clear();
  save_error_.clear();
  save_failed_ = false;
}

// ------------------------------------------------------------------------------------------------- save

fs::path EditorService::target_of(const UserEventArgs& args) const {
  if (!args.path.empty()) return normal_abs(core::path_from_utf8(args.path));
  return doc_ ? normal_abs(doc_->file()) : fs::path();
}

bool EditorService::save_refused(const UserEventArgs& args, const fs::path& target, bool* allow_replace) const {
  if (!doc_ || target.empty()) return true;
  // Inspect the destination even when the open document is an ordinary copy.
  const auto current = cfg::DiskFileSource{}.read(target);
  if (current) {
    const auto parsed = serial::parse_toml(*current);
    if (parsed.ok() && is_resolved_scenario(parsed.root)) return true;
  }
  // Allow replacement only if the destination could be inspected.
  if (allow_replace) *allow_replace = current.has_value();
  if (!doc_->standard_origin() && !doc_->from_run()) return false;
  // Supplied examples and the files of a run stay as they are.
  std::error_code ec;
  if ((!doc_->file().empty() && target == normal_abs(doc_->file())) || fs::equivalent(target, doc_->file(), ec)) return true;
  // 13.2.1: an edited standard scenario may only be saved with a new, non-standard meta.id.
  return (doc_->standard_edited() || !args.text.empty()) && !id_error(args.text).empty();
}

std::string EditorService::save_bytes(const UserEventArgs& args) const {
  if (args.text.empty()) return save_text(doc_->tree(), *cfg_.schema, cfg_.program_version);
  ScenarioDoc copy = *doc_;  // the new meta.id of SAVE (UserEventArgs::text) enters the document only on success
  copy.identify_copy(args.text);
  return save_text(copy.tree(), *cfg_.schema, cfg_.program_version);
}

IEditorService::SaveCheck EditorService::check_save(const UserEventArgs& args) const {
  SaveCheck c;
  const fs::path target = target_of(args);
  c.same_path = doc_ && !doc_->file().empty() && !target.empty() && target == normal_abs(doc_->file());
  if (save_refused(args, target)) {
    c.same_bytes = false;
    c.same_folder = false;
    return c;
  }
  const std::string bytes = save_bytes(args);
  c.valid = last_ != nullptr && last_->valid && !loop_->busy();
  c.same_bytes = last_ != nullptr && last_->input.bytes == bytes;
  c.same_folder = last_ != nullptr && target.parent_path() == normal_abs(last_->input.path).parent_path();
  return c;
}

void EditorService::save(const UserEventArgs& args) {
  const fs::path target = target_of(args);
  h_in_.clear();  // the inputs change with the write; rows 6 and 8 record H_in again
  h_in_config_hash_.clear();
  std::string bytes;
  bool allow_replace = false;
  if (save_refused(args, target, &allow_replace)) {
    last_save_ = {doc_ && !target.empty() ? SaveError::STANDARD_FILE : SaveError::NO_PATH, 0, {}};
  } else {
    bytes = save_bytes(args);
    last_save_ = save_file_atomic(target, bytes, allow_replace);
  }
  if (!last_save_.ok()) {
    // 13.3.3: the file and the edit state stay as they were and nothing is marked saved. The state machine may
    // already be in READY (row 6 decided before the write), so the next poll raises FILES_CHANGED (rows 10, 38).
    save_error_ = save_failure(target, last_save_);
    save_failed_ = true;
    return;
  }
  save_error_.clear();
  save_failed_ = false;
  if (!args.text.empty()) doc_->identify_copy(args.text);
  doc_->saved_as(target);
  dirty_ = false;
  h_file_ = sha_hex(bytes);
  watch_.expect(target, h_file_);  // the own save raises no FILES_CHANGED (13.3.4)
}

bool EditorService::comment_question_due(const UserEventArgs& save_args) const {
  return doc_ && !doc_->standard_origin() && doc_->comment_question_due(target_of(save_args));
}

void EditorService::answer_comment_question() {
  if (doc_) doc_->comment_question_answered();
}

// ------------------------------------------------------------------------------------------------- Algorithm 13.3

void EditorService::clear_policy_override() {
  if (policy_override_ && last_) previous_ = std::move(last_);
  policy_override_.reset();
  policy_order_override_.reset();
  policy_rev_ = UINT64_MAX;
  h_in_config_hash_.clear();
}

namespace {
std::string assign_components(const std::vector<std::string>& components, const TomlValue* order = nullptr) {
  const auto fields = policy_values(components, order);
  if (order) return "policy=" + cfg::value_text(fields);
  return "policy.plugins=" + cfg::value_text(*fields.find("plugins"));
}

}  // namespace

std::optional<std::string> EditorService::policy_assignment() const {
  return policy_override_ ? std::optional(assign_components(*policy_override_,
      policy_order_override_ ? &*policy_order_override_ : source_order(doc_ ? &*doc_ : nullptr, displayed_validation()))) : std::nullopt;
}

std::vector<std::string> EditorService::effective_components() const {
  if (policy_override_) return *policy_override_;
  std::vector<std::string> ids;
  if (last_ && last_->config) {
    if (auto* plugins = last_->config->find("policy.plugins"); plugins && plugins->is_array())
      for (const auto& v : plugins->as_array()) if (v.is_string()) ids.push_back(v.as_string());
  }
  return ids;
}

bool EditorService::verified_source(const TrialBaseline& a, const std::string& source, bool* other_settings) const {
  if (source.empty() || a.inputs.empty()) return false;
  const auto path = normal_abs(core::path_from_utf8(source));
  const auto digest = file_sha256(path);
  if (!digest || std::none_of(a.inputs.begin(), a.inputs.end(), [&](const auto& f) { return f.second == *digest; }))
    return false;
  cfg::ResolveOptions options;
  options.deploy_root = cfg_.deploy_root;
  options.plugins = cfg_.plugins;
  options.master_seed = a.identity.master_seed;
  options.run_index = a.identity.run_index;
  // An earlier run may itself have overridden an explicit delivery order.
  // A's config hash and all input digests are still verified below.
  const auto evidence = cfg::DiskFileSource{}.read(core::path_from_utf8(a.folder) / "config.resolved.toml");
  const auto recorded = evidence ? serial::parse_toml(*evidence) : serial::TomlParseResult{};
  const auto* order = recorded.ok() ? recorded.root.find_path("policy.order") : nullptr;
  options.set_list.push_back(assign_components(a.components, order));
  const auto r = cfg::resolve_config({path, {}}, options, *cfg_.schema, *cfg_.registry, cfg::DiskFileSource{});
  if (!r.config || r.log.has_error()) return false;
  std::vector<std::string> expected, actual;
  for (const auto& f : a.inputs) expected.push_back(f.second);
  for (const auto& f : r.config->files) actual.push_back(f.sha256);
  if (!std::is_permutation(expected.begin(), expected.end(), actual.begin(), actual.end())) return false;
  if (cfg::full_config_hash(cfg::config_file_tree(r.config->tree, cfg_.version)) == a.config_hash) return true;
  if (other_settings) *other_settings = true;
  return false;
}

std::string EditorService::copy_candidate(const TrialBaseline& a, const UserEventArgs& args) {
  const auto* parameters = last_ && last_->config ? last_->config->tree.find_path("alg") : nullptr;
  const auto original = parameters ? *parameters : TomlValue::table();
  const auto error = write_copy(args,a.identity.scenario_id);
  if (error.empty()) copied_policy_parameters = original;
  return error;
}

std::string EditorService::copy_scenario(const UserEventArgs& args) {
  return write_copy(args,doc_ ? doc_->meta_id() : std::string{});
}

std::string EditorService::write_copy(const UserEventArgs& args,std::string_view protected_id) {
  if (!doc_ || !last_ || !last_->valid || !last_->config || validating()) return "Validate the scenario before copying.";
  const auto id = args.text.empty() ? doc_->meta_id() : args.text;
  if (!id_error(id).empty() || id == protected_id) return "Choose a new, non-standard scenario ID.";
  const auto target = target_of(args);
  std::error_code ec;
  if (target.empty() || fs::exists(target, ec)) return "Choose a new file for the scenario copy.";
  if (ec) return "Could not create the scenario copy. " +
                 save_failure(target, {SaveError::WRITE, static_cast<std::uint32_t>(ec.value()), {}});
  auto copy = *doc_;
  copy.identify_copy(id);
  if (policy_override_) {
    const auto fields = policy_values(*policy_override_, policy_order_override_ ? &*policy_order_override_ : source_order(&*doc_, displayed_validation()));
    for (const auto& field : fields.as_table())
      if (!copy.set("policy." + field.key, field.value).ok()) return "Could not set the policy in the scenario copy.";
  }
  const auto bytes = save_text(copy.tree(),*cfg_.schema,cfg_.program_version);
  ValidationInput in = make_input();
  in.path = target;
  in.saved = false;
  in.bytes = bytes;
  in.policy_assignment.reset();
  ValidationResult trial;
  try {
    trial = run_validation(vctx_, std::move(in), std::atomic<bool>{false});
  } catch (...) {
    return "The input check for the scenario copy failed.";
  }
  if (!trial.valid || !trial.config) return "The copy does not validate in this folder. Check its preset location.";
  const auto& old_files = last_->config->files;
  const auto& new_files = trial.config->files;
  if (old_files.empty() || new_files.size() != old_files.size() ||
      !std::equal(old_files.begin() + 1, old_files.end(), new_files.begin() + 1,
                  [](const auto& l, const auto& r) { return l.sha256 == r.sha256; }))
    return "The destination resolves different presets. Choose another folder.";
  const auto saved = save_file_atomic(target, bytes, false);
  if (!saved.ok()) return "Could not create the scenario copy. " + save_failure(target, saved);
  save_error_.clear();
  save_failed_ = false;
  last_save_ = {};
  copy.saved_as(target);
  doc_ = std::move(copy);
  dirty_ = false;
  h_file_ = sha_hex(bytes);
  watch_.expect(target, h_file_);
  restart_validation();
  return {};
}

ValidationInput EditorService::make_input() const {
  ValidationInput in;
  if (!doc_) return in;
  in.revision = doc_->revision();
  in.policy_assignment = policy_assignment();
  in.master_seed = seed_;
  in.run_index = run_index_;
  in.bytes = save_text(doc_->tree(), *cfg_.schema, cfg_.program_version);
  in.path = normal_abs(doc_->base_path());
  // saved <- (dirty = false) and (SHA-256 of the file on disk = H_file)
  if (!dirty_ && h_file_ && !doc_->file().empty()) {
    const fs::path f = normal_abs(doc_->file());
    if (file_sha256(f) == h_file_) {
      in.saved = true;
      in.path = f;
      in.file_sha256 = h_file_;
    }
  }
  return in;
}

void EditorService::handle_result(std::shared_ptr<const ValidationResult> r, std::vector<SystemEvent>& out) {
  previous_.reset();
  last_ = std::move(r);
  messages_.clear();
  for (const cfg::Message& m : last_->messages) {
    // The sentence is the resolver's text of the rule (CH10 10.5.3); the string table has no msg.* keys.
    messages_.push_back(ValidationMessage{m.severity, m.rule, m.source.text(), m.path, m.value, m.text});
  }
  auto watched = last_->files;
  if (h_file_ && doc_ && !doc_->file().empty()) {
    const auto source = normal_abs(doc_->file());
    auto file = std::find_if(watched.begin(), watched.end(), [&](const auto& f) { return f.path == source; });
    if (file == watched.end()) watched.push_back({source, h_file_});
    else file->sha256 = h_file_;
  }
  watch_.watch(std::move(watched));
  SystemEvent e{GuiEvent::VALIDATION_DONE, {}};
  e.attrs.valid = last_->valid;
  e.attrs.saved = last_->saved;
  out.push_back(e);
}

void EditorService::restart_validation() {
  if (doc_) loop_->request();
}

void EditorService::poll(std::int64_t wall_us, std::vector<SystemEvent>& out) {
  queued_.clear();  // edits whose EDIT_VALUE the state machine ignored
  if (save_failed_) {
    save_failed_ = false;
    out.push_back(SystemEvent{GuiEvent::FILES_CHANGED, {}});
  }
  if (!doc_) return;
  if (std::shared_ptr<const ValidationResult> r = loop_->poll(wall_us)) handle_result(std::move(r), out);
  if (watch_.check(wall_us, cfg_.watch_interval_us)) out.push_back(SystemEvent{GuiEvent::FILES_CHANGED, {}});
}

void EditorService::record_h_in() {
  // A failed save (row 6 decided before the write) records nothing: START then goes to EDIT (row 12).
  if (last_ == nullptr || !last_->valid || !doc_ || save_failed_) return;
  h_in_ = last_->files;
  if (!last_->saved && h_file_ && !doc_->file().empty()) {
    h_in_.push_back({normal_abs(doc_->file()), h_file_});  // row 6: the saved bytes are the validated bytes
  }
  h_in_config_hash_ = last_->config ? last_->config->config_hash : std::string();
}

bool EditorService::hashes_match() const {
  if (h_in_.empty()) return false;
  for (const InputFileState& f : h_in_) {
    if (file_sha256(f.path) != f.sha256) return false;
  }
  return true;
}

// ------------------------------------------------------------------------------------------------- identity, start

bool EditorService::can_next_seed() const { return seed_ && *seed_ < std::numeric_limits<std::int64_t>::max(); }
bool EditorService::can_next_run() const { return run_index_ < std::numeric_limits<std::uint32_t>::max(); }
void EditorService::next_seed() {
  if (can_next_seed()) { ++*seed_; seed_override_ = true; }
}
void EditorService::next_run() {
  if (can_next_run()) { ++run_index_; index_override_ = true; }
}

const GuiParams* EditorService::validated_gui() const {
  return last_ != nullptr && last_->valid && last_->gui ? &*last_->gui : nullptr;
}

ScenarioIdentity EditorService::identity() const {
  ScenarioIdentity id;
  if (!doc_) return id;
  id.scenario_id = doc_->meta_id();
  id.master_seed = seed_.value_or(-1);
  id.run_index = run_index_;
  if (policy_rev_ != doc_->revision() || policy_res_ != last_.get()) {
    // The resolved C has policy.plugins in plug-in order with the default filled; before it, the document's list.
    const TomlValue& tree = last_ != nullptr && last_->config ? last_->config->tree : doc_->tree();
    std::vector<std::string> plugins;
    const TomlValue* list = tree.find_path("policy.plugins");
    if (list == nullptr || !list->is_array()) {
      const cfg::Element* e = cfg_.schema->find("policy.plugins");
      list = e != nullptr && e->default_value ? &*e->default_value : nullptr;
    }
    if (list != nullptr && list->is_array()) {
      for (const TomlValue& v : list->as_array()) {
        if (v.is_string()) plugins.push_back(v.as_string());
      }
    }
    PolicyModel m = policy_;
    m.load(policy_override_.value_or(plugins));
    policy_name_ = m.policy_name();
    policy_rev_ = doc_->revision();
    policy_res_ = last_.get();
  }
  id.policy_name = policy_name_;
  return id;
}

std::string EditorService::file_path() const { return doc_ ? utf8(doc_->file()) : std::string(); }

StartRequest EditorService::start_request(UserEventArgs::StartChoice choice, const std::string& other_root) const {
  StartRequest r;
  r.scenario_file = file_path();
  r.policy_assignment = policy_assignment();
  r.master_seed = seed_.value_or(0);
  r.run_index = run_index_;
  r.out_root = choice == UserEventArgs::StartChoice::OTHER_ROOT && !other_root.empty() ? other_root : cfg_.out_root;
  r.overwrite = choice == UserEventArgs::StartChoice::OVERWRITE;
  if (const GuiParams* g = validated_gui()) r.gui = *g;
  return r;
}

std::shared_ptr<const PreviewData> EditorService::preview() const {
  return last_ && last_->preview ? std::shared_ptr<const PreviewData>(last_, &*last_->preview) : nullptr;
}

std::string EditorService::config_hash() const {
  if (!h_in_config_hash_.empty()) return h_in_config_hash_;
  return last_ != nullptr && last_->valid && last_->config ? last_->config->config_hash : std::string();
}

std::vector<FieldLocation> EditorService::highlighted_fields() const {
  std::vector<FieldLocation> out;
  if (last_ == nullptr || !doc_) return out;
  for (const cfg::Message& m : last_->messages) {
    if (auto loc = form_.locate(m.path, *doc_)) out.push_back(std::move(*loc));
  }
  return out;
}

bool EditorService::high_load_warning() const {
  if (last_ == nullptr) return false;
  for (const cfg::Message& m : last_->messages) {
    if (m.severity == "W-HIGHLOAD") return true;
  }
  return false;
}

std::vector<std::string> EditorService::unknown_keys() const {
  if (!doc_) return {};
  if (unknown_revision_ == doc_->revision()) return unknown_paths_;
  auto paths = editor::unknown_keys(doc_->tree(), *cfg_.schema);
  for (const auto& leaf : doc_->leaf_paths()) {
    const auto* field = form_.match(leaf).field;
    if (field && field->screen == Screen::NONE && std::find(paths.begin(), paths.end(), leaf) == paths.end())
      paths.push_back(leaf);
  }
  // The schema lists only items with a choice. Naming the sole variant of another item is valid input.
  if (const auto* models = doc_->tree().find("models"); models && models->is_table()) {
    for (const auto& model : models->as_table()) {
      const auto* item = cfg_.registry->find(model.key);
      if (!item || item->status != core::registry::Status::kActive || !model.value.is_string()) continue;
      const auto* variant = item->find_variant(model.value.as_string());
      if (variant && variant->implemented) std::erase(paths, "models." + model.key);
    }
  }
  unknown_paths_ = std::move(paths);
  unknown_revision_ = doc_->revision();
  return unknown_paths_;
}

}  // namespace sim::gui::editor
