// SPDX-License-Identifier: MIT
#include "gui/editor/validation.hpp"

#include <map>
#include <system_error>
#include <utility>

#include "core/hash/sha256.hpp"
#include "gui/editor/gui_params_read.hpp"

namespace sim::gui::editor {
namespace {

namespace fs = std::filesystem;

fs::path normal_abs(const fs::path& p) {
  if (p.empty()) return p;
  std::error_code ec;
  const fs::path a = fs::absolute(p, ec);
  return (ec ? p : a).lexically_normal();
}

// Every read of the resolver and of stage S3, with its bytes, in first-read order (the H_in of Algorithm 13.3 and the
// preset trees of the provenance). A file read again gives the bytes of its first read, so stage S3 sees the files
// S0 - S2 resolved.
class RecordingSource final : public cfg::FileSource {
 public:
  explicit RecordingSource(const cfg::FileSource& base) : base_(base) {}
  std::optional<std::string> read(const fs::path& p) const override {
    const fs::path key = p.lexically_normal();
    if (const auto it = seen_.find(key); it != seen_.end()) return it->second;
    std::optional<std::string> bytes = base_.read(p);
    seen_.emplace(key, bytes);
    order_.push_back(key);
    return bytes;
  }
  const std::optional<std::string>* bytes_of(const fs::path& p) const {
    const auto it = seen_.find(p.lexically_normal());
    return it != seen_.end() ? &it->second : nullptr;
  }
  std::vector<InputFileState> states() const {
    std::vector<InputFileState> out;
    for (const fs::path& p : order_) {
      const std::optional<std::string>& b = seen_.at(p);
      out.push_back({p, b ? std::optional<std::string>(hash::to_hex(hash::sha256(*b))) : std::nullopt});
    }
    return out;
  }

 private:
  const cfg::FileSource& base_;
  mutable std::map<fs::path, std::optional<std::string>> seen_;
  mutable std::vector<fs::path> order_;
};

// The preset trees the resolver merged, in meta.presets order (CH10 10.1.2: the scenario folder first, then the
// deploy root; an ambiguous or missing preset stops at S1, so no provenance is needed for it).
std::vector<PresetLayer> preset_layers(const serial::TomlValue& l3, const fs::path& scenario_path,
                                       const fs::path& deploy_root, const RecordingSource& rec) {
  std::vector<PresetLayer> out;
  const serial::TomlValue* list = l3.find_path("meta.presets");
  if (list == nullptr || !list->is_array()) return out;
  const fs::path dir = normal_abs(scenario_path).parent_path();
  const fs::path root = normal_abs(deploy_root);
  for (const serial::TomlValue& name : list->as_array()) {
    if (!name.is_string()) continue;
    const std::string& n = name.as_string();
    const fs::path file = fs::path(std::u8string(reinterpret_cast<const char8_t*>(n.data()), n.size()) + u8".toml");
    const std::optional<std::string>* bytes = rec.bytes_of((dir / "presets" / file).lexically_normal());
    if ((bytes == nullptr || !*bytes) && !root.empty()) bytes = rec.bytes_of((root / "presets" / file).lexically_normal());
    if (bytes == nullptr || !*bytes) continue;
    serial::TomlParseResult parsed = serial::parse_toml(**bytes);
    if (parsed.ok()) out.push_back({n, std::move(parsed.root)});
  }
  return out;
}

}  // namespace

PreviewData to_preview_data(const app::Preview& p) {
  PreviewData d;
  d.load_estimated = p.load_estimated;
  d.u_scn = p.u_scn;
  d.targets.reserve(p.targets.size());
  for (const app::PreviewTarget& t : p.targets) {
    PreviewTarget o;
    o.target_id = t.target_id;
    o.label = t.label;
    o.cls = t.cls;
    o.trail = t.trail;
    o.coverage = t.coverage;
    o.t_cue_us = t.t_cue_us;
    d.targets.push_back(std::move(o));
  }
  return d;
}

ValidationResult run_validation(const ValidationContext& ctx, ValidationInput in, const std::atomic<bool>& cancel) {
  ValidationResult r;
  r.input = std::move(in);
  if (cancel.load(std::memory_order_acquire)) {
    r.cancelled = true;
    return r;
  }
  const cfg::DiskFileSource disk;
  const RecordingSource rec(ctx.files != nullptr ? *ctx.files : static_cast<const cfg::FileSource&>(disk));
  cfg::ResolveOptions opt;
  opt.deploy_root = ctx.deploy_root;
  opt.master_seed = r.input.master_seed;
  opt.run_index = static_cast<std::int64_t>(r.input.run_index);
  opt.plugins = ctx.plugins;
  if (r.input.policy_assignment) opt.set_list.push_back(*r.input.policy_assignment);
  // SPEC-GAP: the resolver has no cancel flag yet; the flag is checked before and after it.
  const cfg::ScenarioInput si{r.input.path, r.input.saved ? std::nullopt : std::optional<std::string>(r.input.bytes)};
  cfg::ResolveResult res = cfg::resolve_config(si, opt, *ctx.schema, *ctx.registry, rec);
  if (cancel.load(std::memory_order_acquire)) {
    r.cancelled = true;
    return r;
  }
  r.saved = r.input.saved;
  if (r.input.saved) {
    const std::optional<std::string>* b = rec.bytes_of(normal_abs(r.input.path));
    r.input.bytes = b != nullptr && *b ? **b : std::string();
    const bool same = b != nullptr && *b && r.input.file_sha256 &&
                      hash::to_hex(hash::sha256(**b)) == *r.input.file_sha256;
    r.saved = same;  // the file changed after the check of Algorithm 13.3: the result is not "saved"
  }
  r.last_stage = cfg::Stage::kS0;
  for (const cfg::Message& m : res.log.messages()) r.last_stage = std::max(r.last_stage, m.stage);
  if (res.config) {
    r.last_stage = cfg::Stage::kS2;
    if (ctx.scenario_stage != nullptr) {
      const app::ScenarioStageResult s3 =
          ctx.scenario_stage->run(*res.config, si, ctx.deploy_root, rec, res.config->master_seed,
                                  static_cast<std::uint32_t>(res.config->run_index), cancel, res.log);
      if (s3.cancelled || cancel.load(std::memory_order_acquire)) {
        r.cancelled = true;
        return r;
      }
      r.last_stage = cfg::Stage::kS3;
      r.source_groups = s3.source_groups;
      for (const std::string& m : s3.experimental_marks) res.config->exploratory.add_experimental_mark(m);
      if (s3.ok) {
        r.scenario_hash = s3.scenario_hash;
        if (s3.preview) {
          const GuiParams g = gui_params_of(res.config->tree);
          r.preview = to_preview_data(app::build_preview(*s3.preview, g.truth_trail_every));
        }
      }
    }
  }
  r.valid = !res.log.has_error();
  r.messages.assign(res.log.messages().begin(), res.log.messages().end());
  r.files = rec.states();
  const auto scenario = serial::parse_toml(r.input.bytes);
  if (scenario.ok()) r.presets = preset_layers(scenario.root, r.input.path, ctx.deploy_root, rec);
  if (res.config) {
    if (scenario.ok()) r.provenance = Provenance::compute(res.config->tree, scenario.root, r.presets);
    if (r.valid) r.gui = gui_params_of(res.config->tree);
    r.config = std::move(res.config);
  }
  return r;
}

}  // namespace sim::gui::editor
