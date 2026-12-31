// SPDX-License-Identifier: MIT
#include "gui/panels/results/manifest_panel.hpp"
#include "gui/display/policy_identity.hpp"
#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"
#include <map>
#include <format>

#include <algorithm>
#include <array>
#include "core/serial/toml_tree.hpp"
#include "gui/panels/results/results_model.hpp"
#include <utility>

#include <imgui.h>
#include "gui/panels/results/series_export.hpp"

#include "gui/panels/tables/table_draw.hpp"
#include "gui/panels/tables/table_common.hpp"
#include "gui/replay/run_files.hpp"

namespace sim::gui::results {

namespace {

constexpr std::size_t kMaxHits = 500;

std::string with_id(const char* text, const char* id) { return std::string(text) + "###" + id; }

bool is_group(const JsonNode& node) {
  if (node.kind == serial::Kind::kObject) return true;
  if (node.kind != serial::Kind::kArray || !node.value) return false;
  return std::any_of(node.value->as_array().begin(), node.value->as_array().end(),
                     [](const auto& member) { return member.is_object() || member.is_array(); });
}

void tip(const char* text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ForTooltip) ||
      (ImGui::GetIO().NavVisible && ImGui::IsItemFocused())) ImGui::SetTooltip("%s", text);
}

void headers(std::initializer_list<const char*> tips) {
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
  int index = 0;
  for (auto help : tips) {
    if (ImGui::TableSetColumnIndex(index)) {
      ImGui::TableHeader(ImGui::TableGetColumnName(index));
      if (help) tip(help);
    }
    ++index;
  }
}

std::string setting_key(const JsonNode& n) {
  if (!n.path.starts_with("config.resolved.")) return {};
  std::string key = n.path.substr(std::string_view("config.resolved.").size());
  constexpr std::string_view model = "models[\"";
  if (key.starts_with(model) && key.ends_with("\"]")) key = "models." + key.substr(model.size(), key.size() - model.size() - 2);
  // The Setup glossary uses schema names for array members and named track classes.
  for (auto open = key.find('['); open != key.npos; open = key.find('[', open)) {
    const auto close = key.find(']', open);
    if (close == key.npos) break;
    if (!cell_int(std::string_view(key).substr(open + 1, close - open - 1))) break;
    key.erase(open, close - open + 1);
  }
  for (std::string_view group : {"track_class.", "alg.edf."}) {
    if (!key.starts_with(group)) continue;
    const auto member = key.find('.', group.size());
    if (member != key.npos) key.replace(group.size(), member - group.size(), "class");
  }
  for (char& c : key) {
    if (c == '.' || c == '-') c = '_';
    else if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
  }
  return key;
}

struct FindingText {
  std::string rule, input, sentence;
};

std::optional<tables::TargetLocation> finding_location(const ValidationMessage& m) {
  auto where = tables::target_location(m.source);
  if (!where) {
    const auto start = m.text.find("target[");
    if (start != m.text.npos)
      where = tables::target_location(m.text.substr(start, m.text.find(' ', start) - start));
  }
  return where;
}

// The reason at the end of "<severity> <rule> <source> <setting> = <value>: <reason>". A text in the value can hold ": ".
std::string_view recorded_reason(std::string_view line) {
  bool quoted = false;
  for (std::size_t i = 0; i < line.size(); ++i) {
    if (quoted && line[i] == '\\') ++i;
    else if (line[i] == '"') quoted = !quoted;
    else if (!quoted && line.substr(i).starts_with(": ")) return line.substr(i + 2);
  }
  return line;
}

FindingText finding_text(const ValidationMessage& m, const Strings& strings, const serial::Value* record) {
  const auto where = finding_location(m);
  std::string input = "Scenario inputs";
  if (where) input = affected_target(where->target_id, where->name);
  else if (m.path != "-" && !m.path.empty()) {
    auto key = m.path;
    std::replace(key.begin(), key.end(), '.', '_');
    key = "editor_fields." + key;
    if (std::string_view(strings.tr(key)) != key) input = strings.tr(key);
  }
  if (m.cls == "W-MINSEP") {
    if (where) {
      constexpr std::string_view marker = "with target id ";
      const auto at = m.text.find(marker);
      const auto other = at == m.text.npos ? std::nullopt : cell_int(std::string_view(m.text).substr(at + marker.size()));
      auto sentence = "Target " + input + " comes closer than the minimum separation";
      if (other) sentence += " to target " + recorded_target(record, *other);
      return {strings.tr("variant.v_w_minsep.name"), input, sentence + "."};
    }
    return {strings.tr("variant.v_w_minsep.name"), input, "Two targets come closer than the configured minimum separation."};
  }
  if (!where && input != "Scenario inputs")
    if (auto unused = unused_setting(input, m.path, m.text); !unused.empty()) return {input + " check", input, unused};
  auto description = std::string(recorded_reason(m.text));
  if (description.empty() || description == "-") description = "A recorded input check requires review.";
  else description = where ? target_finding(m.rule, input, description) : plain_reason(m.rule, description);
  return {input + " check", input, description};
}

}  // namespace

ManifestPanel::ManifestPanel(RunFolderSource source) : source_(std::move(source)) {}

void ManifestPanel::recover_inputs(const std::filesystem::path& dir, serial::Value& document) {
  auto bytes = replay::read_whole_file(dir / "config.resolved.toml");
  if (!bytes) return;
  auto parsed = serial::parse_toml(*bytes);
  if (!parsed.ok()) return;
  if (!document.is_object()) document = serial::Value::object();
  auto* config = document.find("config");
  if (!config || !config->is_object()) config = &document.set("config", serial::Value::object());
  config->set("resolved", serial::to_json(parsed.root));
  recovered_ = true;
}

void ManifestPanel::reload(const std::string& folder) {
  recovered_ = false;
  policy_.clear();
  input_identity_ = "Unverified run record";
  saved_stamp_ = saved_time(folder);
  identity_ = {};
  exports_checked_ = -1;
  finding_.reset();
  tree_ = JsonTree();
  messages_.clear();
  note_key_.clear();
  note_detail_.clear();
  hits_.clear();
  hits_query_.clear();
  chosen_.reset();
  open_to_.clear();
  const auto dir = replay::path_from_utf8(folder);
  files_.clear();
  columns_.clear();
  hash_cell_.clear();
  std::error_code ec;
  for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->is_regular_file(ec)) files_.push_back(replay::path_to_utf8(it->path().filename()));
  }
  scan_error_ = ec ? ec.message() : "";
  std::sort(files_.begin(), files_.end());
  if (std::find(files_.begin(), files_.end(), selected_file_) == files_.end()) selected_file_.clear();
  if (selected_file_.ends_with(".csv")) columns_ = read_csv_header(dir / replay::path_from_utf8(selected_file_));
  const auto marker = replay::read_whole_file(dir / "DONE");
  const auto done = marker ? parse_done(*marker) : DoneFile{};
  integrity_ = !done.present ? "Completion marker missing." :
               !done.well_formed ? "DONE is damaged (" + done.format_issue + ")." : "Run record unavailable.";
  const std::optional<std::string> bytes = replay::read_whole_file(replay::path_from_utf8(folder) / "manifest.json");
  if (!bytes) {
    note_key_ = K("panel.results.note.no_manifest");
    serial::Value document;
    recover_inputs(dir, document);
    if (recovered_) tree_ = JsonTree(std::move(document));
    return;
  }
  serial::JsonParseResult p = serial::parse_json(*bytes);
  if (!p.ok || !p.value.is_object()) {
    note_key_ = K("panel.results.note.manifest_json");
    note_detail_ = p.ok ? "expected a run record object" : "line " + std::to_string(p.error.line) + ", column " + std::to_string(p.error.column) + ": " +
                   p.error.message;
    serial::Value document;
    recover_inputs(dir, document);
    if (recovered_) tree_ = JsonTree(std::move(document));
    return;
  }
  policy_ = display::policy_identity(p.value);
  if (const auto* config = p.value.find("config")) {
    if (const auto* hash = config->find("hash_cell"); hash && hash->is_string()) hash_cell_ = hash->as_string();
  }
  bool verified = false;
  if (done.well_formed) {
    if (replay::sha256_hex(*bytes) != done.manifest_sha256) integrity_ = "Run record differs from its recorded checksum.";
    else if (auto diff = log::done_contradiction({done.status, done.result_hash, done.manifest_sha256}, p.value))
      integrity_ = "Completion marker conflicts with the run record at " + *diff;
    else {
      verified = true;
      integrity_ = done.status == "OK" ? "Run complete and verified (DONE matches manifest.json)." :
                                        "Recorded stop verified (DONE matches manifest.json).";
    }
  }
  RunFiles record;
  record.manifest = p.value;
  const auto h = read_header(record);
  const auto* run_record = p.value.find("run");
  const auto* number = run_record ? run_record->find("run_index") : nullptr;
  const auto status = !verified ? "Unverified run record" : h.status == "OK" ? "Completed" :
      h.status == "ABORT_USER" ? "Stopped by user" : "Failed";
  input_identity_ = run_identity(h.scenario_id, h.policy_name, h.master_seed,
      number && number->is_int() ? std::to_string(number->as_int()) : "Unavailable",
      h.t_end_us >= 0 ? std::optional<std::int64_t>(h.t_end_us) : std::nullopt, h.log_level, status);
  if (const auto* run = p.value.find("run"); verified && run && run->find("run_index") && run->find("run_index")->is_int())
    identity_ = {h.result_hash, h.config_hash, h.h_cfg, h.spec_version, h.scenario_id, h.master_seed, h.run_index};
  messages_ = validation_rows(p.value);
  const auto* config = p.value.find("config");
  const auto* resolved = config ? config->find("resolved") : nullptr;
  if (!resolved || !resolved->is_object()) recover_inputs(dir, p.value);
  tree_ = JsonTree(std::move(p.value));
}

void ManifestPanel::choose(std::size_t node) {
  if (node >= tree_.nodes().size()) return;
  feedback_.clear();
  chosen_ = node;
  open_to_ = tree_.ancestors(node);
  scroll_to_chosen_ = true;
}

std::span<const std::size_t> ManifestPanel::hits() {
  if (query_ != hits_query_ || hits_inputs_only_ != inputs_only_) {
    hits_.clear();
    const auto nodes = tree_.nodes();
    for (std::size_t i = 1; !query_.empty() && i < nodes.size(); ++i) {
      const auto& node = nodes[i];
      if (inputs_only_ && !node.path.starts_with("config.resolved.")) continue;
      if (tables::contains_ascii_nocase(node.path, query_) || tables::contains_ascii_nocase(node.text, query_) ||
          (i < captions_.size() && tables::contains_ascii_nocase(captions_[i], query_))) hits_.push_back(i);
      if (hits_.size() > kMaxHits) break;
    }
    hits_query_ = query_;
    hits_inputs_only_ = inputs_only_;
  }
  return hits_;
}

void ManifestPanel::draw(PanelContext& ctx) {
  const int frame = ImGui::GetFrameCount();
  auto* memory = ImGui::GetStateStorage();
  const auto last = ImGui::GetID("##manifest_last_visible");
  if (memory->GetInt(last, frame - 1) != frame - 1 || ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    feedback_.clear();
  memory->SetInt(last, frame);
  std::optional<RunFolderRef> ref;
  if ((ctx.read_only_report || shows_run_files(ctx.vm.state)) && source_) ref = source_(ctx);
  if (draw_no_folder(ctx, ref.has_value())) {
    folder_.reset();
    return;
  }
  if (feedback_page_ != page) {
    feedback_.clear();
    feedback_page_ = page;
  }
  const bool changed_source = !folder_ || *folder_ != ref->folder;
  if (changed_source) {
    feedback_.clear();
    query_.clear();
    filter_ = {};
    reading_readme_ = show_columns_ = false;
    readme_.reset();
    selected_file_.clear();
  }
  if (watch_.due(ref->folder, ctx.vm.wall_us) || changed_source) {
    reload(ref->folder);
    captions_.clear();
    for (const auto& node : tree_.nodes()) captions_.push_back(caption(node, ctx.str));
  }
  folder_ = ref->folder;
  const Strings& s = ctx.str;
  if (in_files && page == FilePage::Contents) { draw_inventory(ctx); return; }
  if (in_files && page == FilePage::Exports) { draw_exports(ctx); return; }
  if (!note_key_.empty()) {
    draw_file_note(s, note_key_, "manifest.json", note_detail_);
    if (!recovered_) return;
  }
  if (recovered_) ImGui::TextWrapped("%s", note_key_.empty()
      ? "Read from config.resolved.toml because the manifest has no recorded inputs. Provenance is unverified."
      : "Read from config.resolved.toml because manifest.json could not be read. Provenance is unverified.");
  if (ctx.portion == PanelContext::Portion::RecordedInputs || !note_key_.empty()) { draw_inputs(ctx); return; }
  if (show_validation_) record_tab_ = *show_validation_ ? 1 : 2;
  show_validation_.reset();
  const std::array<std::string, 3> labels{"Recorded inputs", s.fmt("panel.manifest.tab.validation",
      {{"n", std::to_string(messages_.size())}}), s.tr("panel.manifest.tab.tree")};
  constexpr std::array tips{"Inspect the effective input configuration.", "Inspect validation findings recorded before execution.",
                            "Browse all recorded fields and values for this run."};
  for (int i = 0; i < 3; ++i) {
    if (ui::tab(labels[i].c_str(), record_tab_ == i, i == 0, ui::TabLevel::Nested) && record_tab_ != i) {
      if (ctx.navigation) ctx.navigation->remember_location();
      feedback_.clear();
      record_tab_ = i;
      chosen_.reset();
      query_.clear();
      hits_query_.clear();
    }
    if (i == 1) tip((count_text(messages_.size(), "finding", "findings") + " from the input checks before the run started.").c_str());
    else tip(tips[i]);
  }
  if (record_tab_ == 0) draw_inputs(ctx);
  else if (record_tab_ == 1) draw_validation(ctx);
  else { inputs_only_ = false; draw_tree(ctx); }
}

void ManifestPanel::draw_inputs(PanelContext& ctx) {
  inputs_only_ = true;
  if (ctx.portion == PanelContext::Portion::RecordedInputs && folder_) {
    const auto side = ctx.navigation ? ctx.navigation->source().side : Evidence::Current;
    const auto source = side == Evidence::Baseline ? "Baseline A" : side == Evidence::Candidate ? "Candidate B" : "Saved run";
    ui::saved_identity(std::string("Recorded inputs · ") + source + " · " + input_identity_, saved_stamp_, *folder_);
  }
  ImGui::TextWrapped("%s", recovered_ ? "Read-only · config.resolved.toml" :
                                        "Read-only · Effective inputs from manifest.json, which records the settings in config.resolved.toml.");
  draw_tree(ctx);
}

void ManifestPanel::select_file(std::string_view name) {
  if (!folder_ || std::find(files_.begin(), files_.end(), name) == files_.end()) return;
  selected_file_ = name;
  feedback_.clear();
  reading_readme_ = false;
  show_columns_ = false;
  columns_.clear();
  if (name.ends_with(".csv"))
    columns_ = read_csv_header(replay::path_from_utf8(*folder_) / replay::path_from_utf8(name));
}

void ManifestPanel::draw_inventory(PanelContext& ctx) {
  ImGui::TextUnformatted("Run folder");
  ui::path_text(*folder_);
  if (ImGui::Button("Copy folder path")) { ctx.actions.copy_text(*folder_); feedback_ = "Run folder path copied."; }
  tip("Copy the full path of this run folder.");
  ImGui::SameLine();
  if (ImGui::Button(ctx.str.tr("panel.results.button.open_folder")))
    feedback_ = (folder_opener ? folder_opener(*folder_) : open_in_explorer(*folder_)) ?
        "Opened run folder in Explorer." : ctx.str.tr("panel.results.msg.open_failed");
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("Open the identified run’s directory in Windows Explorer.");
  const bool damaged_done = integrity_.starts_with("DONE is damaged");
  ImGui::SameLine();
  ui::status_slot(feedback_ == "File path copied." ? "" : feedback_);
  if (!damaged_done) ImGui::TextWrapped("%s", integrity_.c_str());
  if (!scan_error_.empty()) ImGui::TextWrapped("%s", scan_error_.c_str());
  if (reading_readme_ && selected_file_ == "README.txt") {
    if (ui::link("Back to folder contents")) {
      if (ctx.navigation) ctx.navigation->remember_location();
      reading_readme_ = false;
      return;
    }
    tip("Return to the selected README in this run folder.");
    ImGui::SeparatorText("README.txt");
    ImGui::TextDisabled("Guide as written with this run.");
    if (ImGui::BeginChild("##readme", {}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
      auto* atlas = ImGui::GetIO().Fonts;
      ImFont* mono = nullptr;
      for (auto* font : atlas->Fonts)
        if (std::string_view(font->GetDebugName()) == "ProggyForever.ttf") { mono = font; break; }
      if (!mono) mono = atlas->AddFontDefaultVector();
      ImGui::PushFont(mono, ImGui::GetStyle().FontSizeBase);
      ImGui::PushTextWrapPos(-1.f);
      ImGui::TextUnformatted(readme_ ? readme_->c_str() : "README.txt could not be read.");
      ImGui::PopTextWrapPos();
      ImGui::PopFont();
    }
    ImGui::EndChild();
    return;
  }
  const float actions_height = ImGui::GetFrameHeightWithSpacing() * (selected_file_.ends_with(".csv") ? 2 : 1);
  const float reserved = show_columns_ ? std::max(actions_height, ImGui::GetContentRegionAvail().y * .45f) : actions_height;
  if (ImGui::BeginTable("##inventory", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY,
                        {0, ui::table_height(static_cast<int>(files_.size()), 1, reserved)})) {
    ImGui::TableSetupScrollFreeze(0, 1);
    const auto widest = std::max_element(files_.begin(), files_.end(), [](const auto& a, const auto& b) {
      return ImGui::CalcTextSize(a.c_str()).x < ImGui::CalcTextSize(b.c_str()).x;
    });
    ui::table_column("File", false, widest == files_.end() ? "" : widest->c_str());
    ui::table_column("Contents", true);
    ImGui::TableHeadersRow();
    const auto selected = std::find(files_.begin(), files_.end(), selected_file_);
    const bool reveal = reveal_selection(selected == files_.end() ? -1 : static_cast<int>(selected - files_.begin()));
    for (const auto& name : files_) {
      ImGui::TableNextColumn();
      if (ui::selected_row(name.c_str(), name == selected_file_)) {
        if (ctx.navigation && selected_file_ != name) ctx.navigation->remember_location();
        select_file(name);
      }
      if (reveal && name == selected_file_) ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
      ImGui::TableNextColumn();
      if (damaged_done && name == "DONE") ui::warning_text(integrity_.c_str());
      else ImGui::TextWrapped("%s", file_role(name).data());
    }
    ImGui::EndTable();
  }
  const auto path = display_path(replay::path_from_utf8(*folder_) / replay::path_from_utf8(selected_file_));
  ImGui::BeginDisabled(selected_file_.empty());
  if (ui::ordinary_action("Copy file path")) { ctx.actions.copy_text(path); feedback_ = "File path copied."; }
  ImGui::EndDisabled();
  tip(selected_file_.empty() ? "Select a file first." : "Copy the selected file’s full path.");
  if (selected_file_.empty()) {
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("No file selected");
  } else {
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    const auto width = ImGui::GetContentRegionAvail().x;
    std::string visible = path;
    if (ImGui::CalcTextSize(visible.c_str()).x > width) {
      const auto file = replay::path_from_utf8(path);
      const auto tail = file.parent_path().filename() / file.filename();
      visible = display_path(file.root_path() / replay::path_from_utf8("…") / tail);
      if (ImGui::CalcTextSize(visible.c_str()).x > width) visible = selected_file_;
    }
    ImGui::TextDisabled("%s", visible.c_str());
    tip(path.c_str());
    if (feedback_ == "File path copied.") {
      ui::same_line_if_fits(feedback_.c_str());
      ImGui::TextUnformatted(feedback_.c_str());
    }
    if (selected_file_ == "README.txt") {
      ui::same_line_if_fits("Read folder guide");
      if (ui::link("Read folder guide")) {
        if (ctx.navigation) ctx.navigation->remember_location();
        readme_ = replay::read_whole_file(replay::path_from_utf8(*folder_) / "README.txt");
        reading_readme_ = true;
      }
      tip("Read the README.txt stored in this run folder.");
    }
    if (selected_file_ == "config.resolved.toml") {
      ui::same_line_if_fits("Open recorded inputs");
      if (ui::link("Open recorded inputs")) {
        if (ctx.navigation) ctx.navigation->remember_location();
        record_tab_ = 0;
        page = FilePage::Record;
        chosen_.reset();
        query_.clear();
      }
      tip("Read this run’s effective inputs and their recorded source.");
    }
    if (selected_file_ == "manifest.json") {
      ui::same_line_if_fits("Open run record");
      if (ui::link("Open run record")) {
        if (ctx.navigation) ctx.navigation->remember_location();
        page = FilePage::Record;
      }
      tip("Read inputs, checks and other recorded information from the selected manifest.");
    }
    if (selected_file_ == "model_card.md" || selected_file_ == "model_card.tex") {
      ui::same_line_if_fits("Open model card");
      if (ui::link("Open model card")) ctx.actions.open_screen(ScreenId::MODEL_CARD);
      tip("Read the models and limitations recorded for this run.");
    }
    if (selected_file_.ends_with(".csv")) {
      if (columns_.empty()) ImGui::TextDisabled("Unreadable CSV header");
      else {
        ImGui::SetNextItemOpen(show_columns_, ImGuiCond_Always);
        show_columns_ = ui::disclosure("Columns", ImGuiTreeNodeFlags_SpanLabelWidth);
        tip("Show the selected file’s recorded column names, units and definitions.");
      }
    }
  }
  if (show_columns_ && !columns_.empty() && ImGui::BeginTable("##columns", 3,
      ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY,
      {0, ui::table_height(static_cast<int>(columns_.size()))})) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Column", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Unit", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Meaning", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableHeadersRow();
    for (const auto& column : columns_) {
      ImGui::TableNextColumn(); ImGui::TextUnformatted(column.name.c_str());
      ImGui::TableNextColumn(); ImGui::TextUnformatted(column.unit == "none" ? "—" :
          column.unit.empty() ? "Unavailable" : std::string(column.unit).c_str());
      ImGui::TableNextColumn(); ImGui::TextWrapped("%s", column.meaning.empty() ? "No definition in the run-folder guide." : std::string(column.meaning).c_str());
    }
    ImGui::EndTable();
  }
}

void ManifestPanel::draw_exports(PanelContext& ctx) {
  const auto dest = export_folder(ctx.vm.out_root, identity_.h_cfg);
  if (!dest) { ImGui::TextWrapped("Export location unavailable for this run."); return; }
  const auto path = display_path(*dest);
  const int frame = ImGui::GetFrameCount();
  const bool opened = exports_frame_ != frame - 1;
  exports_frame_ = frame;
  if (opened || exports_checked_ < 0 || path != exports_key_ || ctx.vm.wall_us - exports_checked_ >= FolderWatch::kCheckPeriodUs) {
    scan_error_.clear();
    exports_ = discover_exports(*dest, identity_, scan_error_);
    exports_key_ = path;
    exports_checked_ = ctx.vm.wall_us;
  }
  const bool lifetimes = ctx.navigation && std::find(files_.begin(), files_.end(), "targets.csv") != files_.end();
  auto open_lifetimes = [&] {
    ctx.navigation->remember_location();
    ctx.navigation->set_viewpoint(ctx.navigation->source(), true);
    ctx.actions.reveal({ScreenId::RESULTS, DestinationKind::SECTION, "lifetimes"});
  };
  if (!last_export_recovery.empty()) {
    ImGui::SeparatorText("Last export attempt");
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ui::text_color(ui::Tone::Error), "Export failed:");
    ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
    ImGui::TextWrapped("%s", last_export_recovery.c_str());
    const char* retry = "Target lifetimes > Export displayed series...";
    ui::same_line_if_fits(retry);
    if (lifetimes) {
      if (ui::link(retry)) open_lifetimes();
      tip("Open Target lifetimes to retry the export with Export displayed series...");
    } else ImGui::TextWrapped("%s", retry);
  }
  ImGui::TextUnformatted("Export folder");
  ui::path_text(path);
  bool attributed = false;
  for (const auto& series : exports_) {
    ImGui::SeparatorText(series_label(series.name).c_str());
    if (series.name == "RESULTS_COVERED_TARGETS" || series.name == "RESULTS_TRACKED_TARGETS")
      ImGui::TextDisabled("From Results > Target lifetimes");
    ImGui::TextUnformatted(series.attributed && series.state == "Complete" && earlier_export_unchanged
        ? "Earlier export · complete (unchanged)" : series.state.c_str());
    for (const auto& file : series.files) ImGui::TextWrapped("%s", replay::path_to_utf8(file.filename()).c_str());
    attributed |= series.attributed;
  }
  if (!attributed) {
    ImGui::TextWrapped("No matching exports in this location");
    if (lifetimes) {
      const char* label = ctx.vm.truth_shown ? "Open target lifetimes" : "Open target lifetimes in Analyst view";
      if (ui::link(label)) open_lifetimes();
      tip("Open the lifetime report for this run to select and export a population.");
    }
  }
  else {
    if (ui::ordinary_action("Show export folder in Explorer"))
      feedback_ = (folder_opener ? folder_opener(path) : open_in_explorer(path)) ?
          ctx.str.tr("panel.results.msg.export_opened") : ctx.str.tr("panel.results.msg.export_open_failed");
    tip("Open the folder with the exported series in Windows Explorer.");
    ui::status_slot(feedback_);
  }
  if (!scan_error_.empty()) ImGui::TextWrapped("%s", scan_error_.c_str());
}

void ManifestPanel::draw_tree(PanelContext& ctx) {
  const Strings& s = ctx.str;
  const float fs = ImGui::GetFontSize();
  ui::label_control(inputs_only_ ? s.tr("panel.manifest.label.search") : "Find field or value");
  if (focus_search_) {   // Ctrl+F (13.3.6)
    ImGui::SetKeyboardFocusHere();
    focus_search_ = false;
  }
  tables::text_box("##search", query_, s.tr("panel.manifest.hint.search"), 18.0f * fs);
  ImGui::SameLine();
  if (!query_.empty()) chosen_.reset();  // A search hit opens its field in the tree.
  const bool group = chosen_ && is_group(tree_.nodes()[*chosen_]);
  const char* select_value = inputs_only_ ? "Select a setting first." : "Select a field first.";
  ImGui::BeginDisabled(!chosen_ || group);
  if (ImGui::Button(with_id(s.tr("panel.manifest.button.copy_value"), "copy_value").c_str()) && chosen_) {
    ctx.actions.copy_text(tree_.copy_value(*chosen_));
    feedback_ = "Recorded value copied.";
  }
  ImGui::EndDisabled();
  tip(chosen_ && !group ? "Copy the exact selected recorded value." : select_value);
  ImGui::SameLine();
  ImGui::BeginDisabled(!chosen_);
  if (ImGui::Button(with_id(inputs_only_ ? s.tr("panel.manifest.button.copy_path") : "Copy field path", "copy_path").c_str()) && chosen_) {
    ctx.actions.copy_text(tree_.copy_path(*chosen_));
    feedback_ = inputs_only_ ? "Setting path copied." : "Field path copied.";
  }
  tip(chosen_ ? "Copy the full path of the selection in the run record." : select_value);
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (!query_.empty()) {
    draw_hits(ctx);
    return;
  }
  ui::status_slot(feedback_);
  constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                     ImGuiTableFlags_Resizable;
  if (!ImGui::BeginTable("##tree", 2, kFlags, ImVec2(0.0f, ui::table_height(tree_rows_, 1, chosen_ ? ui::minimum_form_height() : 0.f)))) {
    return;
  }
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableSetupColumn(inputs_only_ ? "Setting" : s.tr("panel.manifest.col.key"), ImGuiTableColumnFlags_WidthFixed, 22.0f * fs);
  ImGui::TableSetupColumn(s.tr("panel.manifest.col.value"), ImGuiTableColumnFlags_WidthStretch);
  headers({"Names the selected member of the recorded structure.", "Shows its recorded value."});
  scroll_to_chosen_ |= reveal_selection(chosen_ ? static_cast<int>(*chosen_) : -1);
  tree_rows_ = 0;
  const std::span<const JsonNode> nodes = tree_.nodes();
  if (inputs_only_) {
    const auto root = std::find_if(nodes.begin(), nodes.end(), [](const auto& n) { return n.path == "config.resolved"; });
    if (root == nodes.end()) ImGui::TextDisabled("Recorded inputs unavailable.");
    else {
      // Preserve the original node indices for bookmarks, search hits and exact copies.
      const std::pair<const char*, std::vector<std::string_view>> sections[]{
          {"Targets and flights", {"target_group", "target", "aircraft"}}, {"Search workload", {"search"}},
          {"Initial cues", {"cue"}}, {"Scenario details", {"scenario"}}, {"Site and coverage", {"site", "geo"}},
          {"Target models", {"target_model"}}, {"Radar model", {"radar", "radar_control"}},
          {"Tracking model", {"track_mgmt", "tracker"}}, {"Track classes", {"track_class"}},
          {"Evaluation rules", {"evaluation"}}, {"Scheduling policy", {"alg", "policy"}},
          {"Run settings", {"run"}}, {"Recording", {"logging", "log"}},
          {"Build and provenance", {"meta", "models", "plugins", "oracle"}}};
      std::vector<std::size_t> remaining;
      for (auto i = static_cast<std::size_t>(root - nodes.begin()) + 1; i < root->end; i = nodes[i].end)
        remaining.push_back(i);
      for (const auto& [title, keys] : sections) {
        std::vector<std::size_t> members;
        for (const auto key : keys) {
          auto it = std::find_if(remaining.begin(), remaining.end(), [&](auto i) { return nodes[i].label == key; });
          if (it != remaining.end()) { members.push_back(*it); remaining.erase(it); }
        }
        if (members.empty()) continue;
        if (members.size() == 1 && std::string_view(title) != "Build and provenance") {
          draw_node(members.front(), ctx);
          continue;
        }
        ++tree_rows_;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (scroll_to_chosen_ && chosen_ && std::any_of(members.begin(), members.end(),
            [&](auto i) { return *chosen_ >= i && *chosen_ < nodes[i].end; })) ImGui::SetNextItemOpen(true);
        const bool open = ui::disclosure(title);
        ImGui::TableSetColumnIndex(1);
        std::size_t fields = 0;
        for (auto member : members)
          for (auto index = member; index < nodes[member].end; ++index)
            if (nodes[index].kind != serial::Kind::kObject && nodes[index].kind != serial::Kind::kArray) ++fields;
        ImGui::TextUnformatted(fields ? count_text(fields, "setting", "settings").c_str() : "Unavailable");
        if (!fields) tip("No settings were recorded in this group.");
        if (open) {
          ImGui::TableSetColumnIndex(0);
          ImGui::Indent();
          for (auto i : members) draw_node(i, ctx);
          ImGui::Unindent();
        }
      }
      for (auto i : remaining) draw_node(i, ctx);
    }
  } else for (std::size_t c = 1; c < nodes.size(); c = nodes[c].end) draw_node(c, ctx);   // the root's members
  ImGui::EndTable();
  if (chosen_) {
    ImGui::BeginChild("##record_details");
    const auto index = *chosen_;
    const auto parents = tree_.ancestors(index);
    const bool selected_group = is_group(tree_.nodes()[index]);
    const auto context = selected_group ? display_value(index) : parents.size() > 1 ? captions_[parents.back()] : "";
    ui::detail_heading(selected_group ? "Group" : inputs_only_ ? "Setting" : "Field", captions_[index], context);
    if (!selected_group) {
      const auto key = "editor_field_tips." + setting_key(tree_.nodes()[index]);
      const auto* description = ctx.str.tr(key);
      if (inputs_only_ && key != description) ImGui::TextWrapped("%s", description);
      else if (tree_.nodes()[index].label == "master_seed")
        ImGui::TextWrapped("Every random stream of the run is derived from the seed and run number.");
      ImGui::TextWrapped("Value   %s", display_value(index).c_str());
    }
    if (ui::exact_values()) {
      ImGui::TextWrapped("%s", tree_.copy_path(*chosen_).c_str());
      ImGui::TextWrapped("%s", tree_.copy_value(*chosen_).c_str());
    }
    ImGui::EndChild();
  }
  open_to_.clear();
  scroll_to_chosen_ = false;
}

void ManifestPanel::draw_node(std::size_t i, PanelContext& ctx) {
  ++tree_rows_;
  const JsonNode& n = tree_.nodes()[i];
  const bool container = n.kind == serial::Kind::kObject || n.kind == serial::Kind::kArray;
  ImGui::TableNextRow();
  ImGui::TableSetColumnIndex(0);
  ImGui::PushID(static_cast<int>(i));
  ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_OpenOnArrow |
                         ImGuiTreeNodeFlags_OpenOnDoubleClick;
  if (!container || n.size == 0) f |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
  if (chosen_ == i) f |= ImGuiTreeNodeFlags_Selected;
  if (std::find(open_to_.begin(), open_to_.end(), i) != open_to_.end()) ImGui::SetNextItemOpen(true);
  const bool open = ImGui::TreeNodeEx("##node", f, "%s", captions_[i].c_str());
  if (ImGui::IsItemClicked() || (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter))) {
    if (ctx.navigation && chosen_ != i) ctx.navigation->remember_location();
    chosen_ = i;
    feedback_.clear();
  }
  if (scroll_to_chosen_ && chosen_ == i) ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
  ImGui::TableSetColumnIndex(1);
  ImGui::TextWrapped("%s", display_value(i).c_str());
  if (open && container && n.size > 0) {
    for (std::size_t c = i + 1; c < n.end; c = tree_.nodes()[c].end) draw_node(c, ctx);
    ImGui::TreePop();
  }
  ImGui::PopID();
}

std::string ManifestPanel::caption(const JsonNode& n, const Strings& labels) const {
  if (n.label == "master_seed") return "Seed";
  if (n.label == "$schema") return "Schema";
  if (n.label == "plugin_api") return "Plug-in API";
  if (n.label == "logmeta") return "Recording metadata";
  if (n.label == "rng") return "Random number generator";
  if (n.label == "registry") return "Model list";
  if (n.label == "tables") return "Reference tables";
  if (n.path == "tool.code") return "Build revision";
  if (n.path == "build.config") return "Build configuration";
  if (n.path == "env") return "Execution environment";
  if (n.path == "flags") return "Limitations of this run";
  const std::pair<std::string_view, const char*> names[] = {{"alg","Scheduling policy"}, {"scenario","Scenario details"},
      {"target_group","Targets and flights"}, {"site","Site and coverage"}, {"search","Search workload"}, {"radar","Radar model"}, {"build","Build environment"}, {"aircraft","Targets and flights"}, {"target","Targets and flights"}, {"cue","Initial cues"}, {"logging","Recording"}, {"log","Recording"},
      {"tracker","Association and filtering"}, {"target_model","Target models"}, {"policy","Scheduling options"},
      {"geo","Coverage and geometry"}, {"track_class","Track classes"}, {"evaluation","Evaluation rules"},
      {"radar_control","Beam timing and pointing"}, {"track_mgmt","Tracking model"}, {"tool","Software version"}, {"config","Configuration"}, {"resolved","Recorded inputs"},
      {"meta","Source details"}, {"plugins","Plug-ins"}, {"validation","Input checks at start"}, {"models","Models"}, {"results","Results"}, {"run","Run settings"}};
  if (n.label.starts_with('[') && n.label.ends_with(']')) {
    const auto index = cell_int(std::string_view(n.label).substr(1, n.label.size() - 2));
    if (index) {
      const auto* name = n.value->is_object() ? n.value->find("name") : nullptr;
      if (name && name->is_string()) return n.path.starts_with("config.resolved.target_group[") ?
          "Target group " + name->as_string() : name->as_string();
      return "Item " + std::to_string(*index + 1);
    }
  }
  std::string caption = n.label;
  for (const auto& [key, name] : names) if (n.label == key) caption = name;
  if (caption == n.label && !caption.empty() && caption.front() != '[') {
    std::replace(caption.begin(), caption.end(), '_', ' ');
    if (caption.front() >= 'a' && caption.front() <= 'z') caption.front() -= 'a' - 'A';
  }
  if (n.path.starts_with("config.resolved.")) {
    const std::string key = "editor_fields." + setting_key(n);
    const std::string translated = labels.tr(key);
    if (translated != key) caption = translated;
  }
  return caption;
}

namespace {

// The name that tells the unit of a value: the member name at the end of its path, for example radar.dwell_max_us of
// models[3].params["radar.dwell_max_us"], and the array's name for an element.
std::string_view quantity_of(std::string_view path) {
  if (path.ends_with(']') && !path.ends_with("\"]")) path = path.substr(0, path.rfind('['));
  if (path.ends_with("\"]")) {
    path.remove_suffix(2);
    path = path.substr(path.rfind('"') + 1);
  }
  return path;
}

}  // namespace

std::string ManifestPanel::display_value(std::size_t i) const {
  const auto& node = tree_.nodes()[i];
  if (node.path == "run.policy_name" && !policy_.empty()) return policy_;
  if (node.label == "short_name" && node.path.starts_with("plugins[")) {
    const auto parent = tree_.ancestors(i);
    if (!parent.empty()) {
      const auto* plugin = tree_.nodes()[parent.back()].value;
      if (const auto* id = plugin->find("alg_id"); id && id->is_string())
        return app::display_component_name(id->as_string(), node.text);
    }
  }
  const std::pair<std::string_view,std::string_view> units[] = {{"_mps2","m/s²"},{"_mps","m/s"},{"_radps","rad/s"},{"_us","µs"},
      {"_deg","°"},{"_rad","rad"},{"_hz","Hz"},{"_db","dB"},{"_m2","m²"},{"_km","km"},{"_m","m"},{"_s","s"}};
  if (node.kind == serial::Kind::kArray && node.path.starts_with("config.resolved.")) {
    std::vector<double> numbers;
    for (const auto& child : node.value->as_array()) {
      if (!child.is_number()) { numbers.clear(); break; }
      numbers.push_back(child.as_double());
    }
    if (!numbers.empty()) {
      std::string_view unit;
      for (const auto& [suffix, label] : units) if (node.path.ends_with(suffix)) { unit = label; break; }
      return numeric_list(node.path, numbers, unit);
    }
  }
  if (node.kind == serial::Kind::kObject || node.kind == serial::Kind::kArray) {
    const auto descendants = tree_.nodes().subspan(i + 1, node.end - i - 1);
    const auto fields = std::count_if(descendants.begin(), descendants.end(), [](const auto& entry) {
      return entry.kind != serial::Kind::kObject && entry.kind != serial::Kind::kArray;
    });
    return fields ? count_text(fields, inputs_only_ ? "setting" : "field", inputs_only_ ? "settings" : "fields") : "Unavailable";
  }
  if (node.path == "config.resolved.run.end_us")
    if (const auto duration = cell_int(node.text)) return plain_number(*duration / 1e6) + " s";
  if (node.kind == serial::Kind::kNull) return "Unavailable";
  if (node.kind == serial::Kind::kBool) return node.text == "true" ? "Yes" : "No";

  if (node.kind == serial::Kind::kString) {
    const auto value = variant_text(node.text, node.path.starts_with("config.resolved.models") ? node.label : std::string{});
    if (value.recognized) return value.name;
  }
  const auto path = quantity_of(node.path);
  // lambda_per_s is the unitless probability of disappearance in one second.
  if (path.ends_with("_per_s"))
    if (auto number = cell_real(node.text)) return plain_number(*number);
  for (auto [suffix, unit] : units) {
    if (!path.ends_with(suffix) || node.text.empty()) continue;
    if (suffix == "_us") if (auto time = cell_int(node.text)) {
      if (node.path.starts_with("config.resolved.") || node.path.starts_with("models[")) return setting_duration(*time);
      // The record calls a point in time t_us, t_max_us, ... and a duration by what it measures.
      return path.substr(path.rfind('.') + 1).starts_with("t_") ? time_readout(*time) : duration_readout(*time);
    }
    if (auto number = cell_real(node.text)) return plain_number(*number) + " " + std::string(unit);
  }
  return node.kind == serial::Kind::kString ? node.text : tree_.value_text(i);
}

void ManifestPanel::draw_hits(PanelContext& ctx) {
  const Strings& s = ctx.str;
  const std::span<const std::size_t> h = hits();
  const std::size_t shown = std::min(h.size(), kMaxHits);
  const auto matches = h.size() > kMaxHits ? s.fmt(K("panel.manifest.info.hits_more"), {{"n", grouped_integer(shown)}})
      : count_text(static_cast<std::int64_t>(shown), inputs_only_ ? "matching setting" : "matching field",
                   inputs_only_ ? "matching settings" : "matching fields");
  ui::status_slot(matches);
  tip("Counts matches in the recorded names, paths and values.");
  constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                     ImGuiTableFlags_Resizable;
  if (!ImGui::BeginTable("##tree", 2, kFlags, {0, ui::table_height(static_cast<int>(shown))})) {
    return;
  }
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableSetupColumn(inputs_only_ ? "Setting" : s.tr("panel.manifest.col.key"), ImGuiTableColumnFlags_WidthFixed, 22.f * ImGui::GetFontSize());
  ImGui::TableSetupColumn(s.tr("panel.manifest.col.value"), ImGuiTableColumnFlags_WidthStretch);
  headers({"Identifies its full address within the run record.", "Shows its recorded value."});
  std::optional<std::size_t> picked;
  ImGuiListClipper clipper;
  clipper.Begin(static_cast<int>(shown));
  while (clipper.Step()) {
    for (int k = clipper.DisplayStart; k < clipper.DisplayEnd; ++k) {
      const std::size_t i = h[static_cast<std::size_t>(k)];
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      ImGui::PushID(static_cast<int>(i));
      const auto parents = tree_.ancestors(i);
      auto label = captions_[i];
      if (!parents.empty() && tree_.nodes()[parents.back()].path != "config.resolved")
        label = captions_[parents.back()] + " / " + label;
      label += "##hit";
      const bool clicked = ImGui::Selectable(label.c_str(), chosen_ == i, ImGuiSelectableFlags_SpanAllColumns);
    tip("Open this item in its recorded section.");
      ImGui::TableSetColumnIndex(1);
      ImGui::TextWrapped("%s", display_value(i).c_str());
      if (clicked) picked = i;
      ImGui::PopID();
    }
  }
  ImGui::EndTable();
  if (picked) {   // back to the tree, opened down to the node
    if (ctx.navigation) ctx.navigation->remember_location();
    choose(*picked);
    query_.clear();
  }
}

void ManifestPanel::draw_validation(PanelContext& ctx) {
  const Strings& s = ctx.str;
  const float fs = ImGui::GetFontSize();
  if (messages_.empty()) {
    ImGui::TextDisabled("%s", s.tr("panel.manifest.info.no_messages"));
    return;
  }
  const std::array<const char*, 3> classes{s.tr("panel.manifest.filter.all"), s.tr("panel.manifest.filter.errors"),
                                           s.tr("panel.manifest.filter.warnings")};
  int cls = static_cast<int>(filter_.cls);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(s.tr("panel.manifest.filter.class"));
  ImGui::SameLine();
  if (tables::index_combo("##class", cls, classes, 8.0f * fs)) {
    filter_.cls = static_cast<tables::ValidationFilter::Class>(cls);
  }
  tip("Restrict the recorded checks to errors or warnings.");
  ui::same_line_if_fits("Find finding or setting                 ");
  ui::label_control("Find finding or setting");
  if (focus_search_) { ImGui::SetKeyboardFocusHere(); focus_search_ = false; }
  tables::text_box("##text", filter_.text, s.tr("panel.manifest.hint.text"), 14.0f * fs);
  const tables::ValidationCounts n = tables::count_messages(messages_);
  const auto* record = tree_.empty() ? nullptr : tree_.nodes()[0].value;
  auto severity = filter_;
  severity.text.clear();
  auto rows = tables::visible_messages(messages_, severity);
  if (!filter_.text.empty()) std::erase_if(rows, [&](auto i) {
    const auto text = finding_text(messages_[i], s, record);
    return !tables::validation_passes(messages_[i], filter_) &&
           !tables::contains_ascii_nocase(text.sentence, filter_.text) &&
           !tables::contains_ascii_nocase(text.input, filter_.text);
  });
  if (finding_ && std::find(rows.begin(), rows.end(), *finding_) == rows.end()) finding_.reset();
  ImGui::SameLine();
  ImGui::TextDisabled("%s", s.fmt("panel.manifest.info.counts", {{"errors", count_text(n.errors, "error", "errors")},
                                                                {"warnings", count_text(n.warnings, "warning", "warnings")},
                                                                {"shown", std::to_string(rows.size())}}).c_str());
  if (!n.errors && n.warnings) ImGui::TextWrapped("Warnings did not stop this run.");
  std::map<std::string, std::vector<std::size_t>> groups;
  for (auto i : rows) groups[messages_[i].rule].push_back(i);
  const bool separation_only = !rows.empty() && std::ranges::all_of(rows, [&](auto i) { return messages_[i].cls == "W-MINSEP"; });
  if (!ImGui::BeginTable("##messages", 4, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable,
        {0, ui::table_height(finding_ ? std::min(12, check_rows_) : check_rows_, 1, finding_ ? ui::minimum_form_height() : 0.f)})) return;
  ImGui::TableSetupScrollFreeze(0, 1);
  ui::table_column("Severity", false, "Warning");
  ImGui::TableSetupColumn("Finding", ImGuiTableColumnFlags_WidthStretch, 3);
  ui::table_column(separation_only ? "Too close at (s)" : "Time (s)", false, "000.000");
  ImGui::TableSetupColumn("Affected input", ImGuiTableColumnFlags_WidthStretch);
  headers({nullptr, nullptr, separation_only ?
      "When the two flight paths come closer than the minimum separation. The check runs before the run starts." : nullptr, nullptr});
  const bool reveal = reveal_selection(finding_ ? static_cast<int>(*finding_) : -1);
  check_rows_ = 0;
  for (const auto& [rule, members] : groups) {
    if (members.size() > 1) {
      tables::ValidationCounts counts;
      for (const auto i : members) {
        if (messages_[i].cls.starts_with("E-")) ++counts.errors;
        if (messages_[i].cls.starts_with("W-")) ++counts.warnings;
      }
      ++check_rows_;
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      ImGui::TextUnformatted(counts.errors ? "Error" : counts.warnings ? "Warning" : "Finding");
      ImGui::TableSetColumnIndex(1);
      auto title = finding_text(messages_[members.front()], s, record).rule;
      if (std::ranges::any_of(members, [&](auto i) { return finding_text(messages_[i], s, record).rule != title; }))
        title = counts.errors == members.size() ? "Input errors" :
                counts.warnings == members.size() ? "Input warnings" : "Input errors and warnings";
      const auto group = std::format("{} ({})###{}", title, members.size(), rule);
      const bool open = ui::disclosure(group.c_str());
      if (rule == "SCN_MINSEP")
        tip("Two targets are too close when their difference in range and both differences in angle are below the minimum separation.");
      if (!open) continue;
    }
    for (const auto index : members) {
      ++check_rows_;
      const auto& m = messages_[index];
      const auto readable = finding_text(m, s, record);
      ImGui::PushID(static_cast<int>(index));
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      const char* row_severity = m.cls.starts_with("E-") ? "Error" : m.cls.starts_with("W-") ? "Warning" : "Finding";
      if (ui::selected_row(row_severity, finding_ == index)) {
        if (ctx.navigation && finding_ != index) ctx.navigation->remember_location();
        finding_ = index;
      }
      if (reveal && finding_ == index) ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
      ImGui::TableNextColumn(); ImGui::TextWrapped("%s", readable.sentence.c_str());
      const auto when = finding_location(m);
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(when ? decimal_text(when->t_us / 1e6, 3).c_str() : "—");
      ImGui::TableNextColumn(); ImGui::TextWrapped("%s", readable.input.c_str());
      ImGui::PopID();
    }
  }
  ImGui::EndTable();
  if (finding_) {
    ImGui::BeginChild("##finding_details");
    const auto& m = messages_[*finding_];
    const auto shown = finding_text(m, s, record);
    ui::detail_heading("Finding", shown.rule, shown.input);

    ui::detail_actions();
    if (ui::ordinary_action("Copy finding")) {
      ctx.actions.copy_text(m.text);
      feedback_ = "Recorded finding copied.";
    }
    tip("Copy the full recorded finding.");
    if (!m.path.empty() && m.path != "-") {
      ui::same_line_if_fits("Copy setting path");
      if (ui::ordinary_action("Copy setting path")) {
        ctx.actions.copy_text(m.path);
        feedback_ = "Setting path copied.";
      }
      tip("Copy the recorded address of the affected input.");
    }
    if (!feedback_.empty()) { ImGui::SameLine(); ui::status_slot(feedback_); }
    ImGui::TextWrapped("%s", shown.sentence.c_str());
    const bool exact = ui::exact_values();
    if (exact) {
    ImGui::TextWrapped("Rule   %s · %s", m.cls.c_str(), m.rule.c_str());
    if (!m.path.empty() && m.path != "-") ImGui::TextWrapped("Input path   %s", m.path.c_str());
    if (!m.source.empty() && m.source != "-") ImGui::TextWrapped("Source   %s", m.source.c_str());
    if (!m.value.empty() && m.value != "-") ImGui::TextWrapped("Recorded value   %s", m.value.c_str());
    ImGui::TextWrapped("Recorded message   %s", m.text.c_str());
    }
    ImGui::EndChild();
  }
}

Panel::Restore ManifestPanel::bookmark() {
  return remember(page, record_tab_, query_, chosen_, filter_, finding_, selected_file_, columns_,
                  show_columns_, reading_readme_, readme_, open_to_);
}

bool ManifestPanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  if (in_files && page != FilePage::Record) {
    if (k != PanelShortcut::COPY || page != FilePage::Contents || !folder_ || selected_file_.empty()) return false;
    ctx.actions.copy_text(display_path(replay::path_from_utf8(*folder_) / replay::path_from_utf8(selected_file_)));
    return true;
  }
  switch (k) {
    case PanelShortcut::COPY: {
      std::optional<std::string> text;
      if (record_tab_ == 1 && finding_ && *finding_ < messages_.size()) text = messages_[*finding_].text;
      else if (query_.empty() && chosen_ && *chosen_ < tree_.nodes().size() && !is_group(tree_.nodes()[*chosen_])) text = tree_.copy_value(*chosen_);
      if (!text) return false;
      ctx.actions.copy_text(*text);
      return true;
    }
    case PanelShortcut::FILTER:
      focus_search_ = true;
      return true;
    default: return false;
  }
}

std::unique_ptr<Panel> make_manifest_panel(RunFolderSource source) {
  return std::make_unique<ManifestPanel>(std::move(source));
}

}  // namespace sim::gui::results

namespace sim::gui::panels {

std::unique_ptr<Panel> make_manifest_panel() { return results::make_manifest_panel(results::view_model_run_folder()); }

}  // namespace sim::gui::panels
