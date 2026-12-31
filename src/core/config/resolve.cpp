// SPDX-License-Identifier: MIT
// src/core/config/resolve.cpp (sim_core). See resolve.hpp.
#include "core/config/resolve.hpp"

#include <fstream>
#include <iterator>
#include <set>
#include <system_error>

#include "core/config/fill.hpp"
#include "core/config/hash.hpp"
#include "core/config/rules.hpp"
#include "core/config/s1.hpp"
#include "core/config/values.hpp"
#include "core/hash/sha256.hpp"

namespace sim::core::config {
namespace {

namespace fs = std::filesystem;
using serial::TomlValue;

std::string utf8(const fs::path& p) {
  const std::u8string s = p.generic_u8string();
  return std::string(s.begin(), s.end());
}

fs::path normal_abs(const fs::path& p) {
  if (p.empty()) return p;
  std::error_code ec;
  const fs::path a = fs::absolute(p, ec);
  return (ec ? p : a).lexically_normal();
}

std::optional<std::string> inside(const fs::path& file, const fs::path& base) {
  if (base.empty()) return std::nullopt;
  const fs::path rel = file.lexically_relative(base);
  if (rel.empty() || *rel.begin() == "..") return std::nullopt;
  return utf8(rel);
}

void s0_messages(const std::vector<serial::TomlIssue>& issues, const Source& file, ValidationLog& log) {
  for (const serial::TomlIssue& i : issues) {
    Source s = file;
    if (i.pos.line > 0) {
      s.line = i.pos.line;
      s.column = i.pos.column;
    }
    log.error(Stage::kS0, i.rule, std::move(s), i.path.empty() ? "-" : i.path, "-", i.detail);
  }
}

bool preset_name(std::string_view s) noexcept {
  if (s.empty()) return false;
  for (char c : s) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
  }
  return true;
}

std::string sha256_hex(std::string_view bytes) { return hash::to_hex(hash::sha256(bytes)); }

class Resolver {
 public:
  Resolver(const ScenarioInput& in, const ResolveOptions& opt, const Schema& schema, const registry::Registry& reg,
           const FileSource& files)
      : in_(in), opt_(opt), schema_(schema), reg_(reg), files_(files) {}

  ResolveResult run() {
    ResolveResult res;
    ValidationLog& log = res.log;
    if (stage_s0(log) && stage_s1(log)) stage_s2(res);
    log.sort();
    if (log.has_error()) res.config.reset();
    return res;
  }

 private:
  // ---------------------------------------------------------------------------------------- S0
  bool stage_s0(ValidationLog& log) {
    scenario_path_ = normal_abs(in_.path);
    scenario_dir_ = scenario_path_.parent_path();
    root_ = normal_abs(opt_.deploy_root);
    scenario_.role = LayerRole::kScenario;
    scenario_.file_bit = kFileScenario;
    scenario_.source.rank = SourceRank::kScenario;
    scenario_.source.where = in_.unsaved_bytes ? std::string("<unsaved>") : rel(scenario_path_);
    const std::optional<std::string> bytes = in_.unsaved_bytes ? in_.unsaved_bytes : files_.read(scenario_path_);
    if (!bytes) {
      // An unreadable scenario file gives CFG_TOML_SYNTAX at S0 (CH10 10.5.2).
      log.error(Stage::kS0, "CFG_TOML_SYNTAX", scenario_.source, "-", "-", "the file cannot be read");
      return false;
    }
    inputs_.push_back(InputFile{LayerRole::kScenario, scenario_.source.where, sha256_hex(*bytes)});
    auto parsed = serial::parse_toml(*bytes);
    s0_messages(parsed.issues, scenario_.source, log);
    scenario_.tree = std::move(parsed.root);
    // Algorithm 10.1: a scenario that fails S0 reads no preset; a resolved file calls none (10.1.8).
    if (parsed.ok() && read_resolution(scenario_.tree) == Resolution::kNone) find_presets(log);
    for (std::size_t q = 0; q < opt_.set_list.size(); ++q) {
      ParsedSet ps = parse_set(opt_.set_list[q]);
      Layer l;
      l.role = LayerRole::kCli;
      l.file_bit = kFileCli;
      l.source = Source::cli(static_cast<std::int64_t>(q) + 1);
      for (const serial::TomlIssue& i : ps.issues) {
        log.error(Stage::kS0, i.rule, l.source, ps.assignment.path, "-", "--set value: " + i.detail);
      }
      if (!ps.has_equals) {
        log.error(Stage::kS2, "CFG_PATH", l.source, ps.assignment.path, "-", "--set needs <path>=<value>");
      } else if (ps.issues.empty()) {
        l.assignments.push_back(std::move(ps.assignment));
      }
      sets_.push_back(std::move(l));
    }
    if (!log.has_error(Stage::kS0)) return true;
    log.drop_stage(Stage::kS2);
    return false;
  }

  void find_presets(ValidationLog& log) {
    const TomlValue* list = scenario_.tree.find_path("meta.presets");
    if (list == nullptr || !list->is_array()) return;  // S1 judges the shape
    std::set<std::string, std::less<>> seen;
    for (std::size_t k = 0; k < list->as_array().size(); ++k) {
      const TomlValue& name = list->as_array()[k];
      if (!name.is_string() || !preset_name(name.as_string())) continue;  // S1 CFG_RANGE (pattern)
      if (!seen.insert(name.as_string()).second) continue;                // S1 CFG_RANGE (no duplicates)
      const fs::path file = fs::path(std::u8string(reinterpret_cast<const char8_t*>(name.as_string().data()),
                                                   name.as_string().size()) + u8".toml");
      const fs::path first = (scenario_dir_ / "presets" / file).lexically_normal();
      const fs::path second = root_.empty() ? fs::path() : (root_ / "presets" / file).lexically_normal();
      const auto a = files_.read(first);
      const auto b = second.empty() || second == first ? std::nullopt : files_.read(second);
      const Source at = scenario_.at(name.pos());
      if (!a && !b) {
        pending_s1_.error(Stage::kS1, "CFG_PRESET_NOT_FOUND", at, "meta.presets", value_text(name),
                          "no presets/" + name.as_string() + ".toml next to the scenario or in the deploy root");
        continue;
      }
      if (a && b && *a != *b) {
        pending_s1_.error(Stage::kS1, "CFG_PRESET_AMBIGUOUS", at, "meta.presets", value_text(name),
                          "presets/" + name.as_string() + ".toml differs between the scenario folder and the deploy root");
        continue;
      }
      const fs::path& path = a ? first : second;
      const std::string& bytes = a ? *a : *b;
      Layer p;
      p.role = LayerRole::kPreset;
      p.file_bit = kFilePreset;
      p.source.rank = SourceRank::kPreset;
      p.source.number = static_cast<std::int64_t>(k);
      p.source.where = rel(path);
      inputs_.push_back(InputFile{LayerRole::kPreset, p.source.where, sha256_hex(bytes)});
      auto parsed = serial::parse_toml(bytes);
      s0_messages(parsed.issues, p.source, log);
      p.tree = std::move(parsed.root);
      presets_.push_back(std::move(p));
    }
  }

  // ---------------------------------------------------------------------------------------- S1
  bool stage_s1(ValidationLog& log) {
    const S1Options s1{opt_.allow_unknown_keys};
    s1_check_file(schema_, scenario_, s1, log);
    for (const Message& m : pending_s1_.messages()) log.add(m);
    for (Layer& p : presets_) s1_check_file(schema_, p, s1, log);
    if (opt_.campaign_cell) {
      cell_.role = LayerRole::kCampaignCell;
      cell_.file_bit = kFileCampaignSet;
      cell_.source = Source::campaign_cell(opt_.campaign_cell->cell);
      cell_.assignments = opt_.campaign_cell->values;
      s1_check_assignments(schema_, cell_, s1, log);
    }
    for (Layer& l : sets_) s1_check_assignments(schema_, l, s1, log);
    if (!log.has_error(Stage::kS1)) return true;
    log.drop_stage(Stage::kS2);
    return false;
  }

  // ---------------------------------------------------------------------------------------- S2
  void stage_s2(ResolveResult& res) {
    ValidationLog& log = res.log;
    Merged d;
    for (const Layer& p : presets_) merge_file(d, p);
    merge_file(d, scenario_);
    if (opt_.campaign_cell) {
      for (const Assignment& a : cell_.assignments) merge_assignment(d, cell_, a, log);
    }
    for (const Layer& l : sets_) {
      for (const Assignment& a : l.assignments) merge_assignment(d, l, a, log);
    }
    VariantMap variants = select_variants(d, reg_, log);
    // A resolved file that selects no dwell rule describes a run with one length of all dwells (CH10 10.1.6).
    if (scenario_.resolution != Resolution::kNone && d.tree.find_path("models.MDL-RAD-DWELL-v1") == nullptr) {
      if (const auto rule = variants.find("MDL-RAD-DWELL-v1"); rule != variants.end()) rule->second = "BLAIR";
    }
    expand_class_inheritance(d, schema_, log);
    const bool expanded = has_expanded_targets(scenario_.resolution, scenario_.tree);
    std::vector<std::string> forced;  // Expansion can remove the only use of a model choice or class.
    if (expanded) {
      if (const TomlValue* m = scenario_.tree.find("models"); m != nullptr && m->is_table()) {
        for (const serial::TomlMember& x : m->as_table()) {
          const registry::Entry* e = reg_.find(x.key);
          if (e != nullptr && e->variants.size() > 1) forced.push_back(x.key);
        }
      }
    }
    const std::vector<std::string> used = used_items(d, schema_, reg_, variants, forced);
    check_used_variants(d, reg_, variants, used, log);
    // Classes of the run that exist: predefined or declared. A class that a target names but nobody declares is
    // SCN_TRACK_CLASS at S3 (CH10 10.2.5), so S2 neither fills nor requires keys for it.
    std::vector<std::string> classes;
    const TomlValue* declared_classes = d.tree.find("track_class");
    const TomlValue* retained = expanded ? scenario_.tree.find("track_class") : nullptr;
    for (std::string& cls : used_classes(d, schema_, variants, retained)) {
      if (is_predefined_class(cls) || (declared_classes != nullptr && declared_classes->find(cls) != nullptr)) {
        classes.push_back(std::move(cls));
      }
    }
    TomlValue c = fill(d, schema_, reg_, variants, used, classes, log);

    // M and r (Algorithm 10.1 step 5, CH02 2.8.5): options first, then the scenario file.
    std::int64_t m = 0;
    if (opt_.master_seed) {
      m = *opt_.master_seed;
    } else if (const TomlValue* s = d.tree.find_path("run.master_seed"); s != nullptr && s->is_int()) {
      m = s->as_int();
    } else {
      log.error(Stage::kS2, "CFG_REQUIRED", Source::registry(), "run.master_seed", "-",
                "key must be declared (or the seed given by --seed or the campaign)");
    }
    std::int64_t r = 0;
    if (opt_.run_index) r = *opt_.run_index;
    else if (const TomlValue* s = d.tree.find_path("run.index"); s != nullptr && s->is_int()) r = s->as_int();
    // S1 checks file values. The CLI, campaign reader and GUI check their overrides. Guard other library callers
    // here and report CFG_RANGE against the registry key.
    if (opt_.master_seed && m < 0) {
      log.error(Stage::kS2, "CFG_RANGE", Source::registry(), "run.master_seed", std::to_string(m),
                "the seed given by --seed or the campaign is outside [0, 9223372036854775807]");
    }
    if (opt_.run_index && (r < 0 || r > std::int64_t{0xFFFFFFFF})) {
      log.error(Stage::kS2, "CFG_RANGE", Source::registry(), "run.index", std::to_string(r),
                "the run index given by --run-index or the campaign is outside [0, 4294967295]");
    }
    set_path(c, "run.master_seed", TomlValue::integer(m));
    set_path(c, "run.index", TomlValue::integer(r));

    assign_explicit_target_ids(c, d, log);
    const RuleInput rules{c, d, schema_, used, classes};
    check_global_rules(rules, log);
    check_model_rules(ModelRuleInput{rules, reg_, opt_.plugins}, log);
    apply_test_section(c, d, log);
    check_plugins(c, d, schema_, reg_, classes, opt_.plugins, log);
    if (log.has_error()) return;
    // Before the targets are sorted: the exploratory mark pairs the elements of C with those of D by index.
    ExploratoryMarks marks = exploratory_marks(ExploratoryInput{c, d, schema_, reg_, variants, used, classes});
    sort_targets_by_id(c);

    ResolvedConfig rc;
    rc.config_hash = config_hash(c, hash_exclusions(schema_));
    rc.used_items = used;
    for (const std::string& id : used) {
      if (const auto it = variants.find(id); it != variants.end()) rc.variants.emplace(id, it->second);
    }
    rc.classes = classes;
    if (const TomlValue* list = c.find_path("policy.plugins"); list != nullptr && list->is_array()) {
      for (const TomlValue& v : list->as_array()) rc.plugins.push_back(v.as_string());
    }
    rc.master_seed = m;
    rc.run_index = r;
    rc.resolution = scenario_.resolution;
    rc.files = inputs_;
    rc.exploratory = std::move(marks);
    rc.tree = std::move(c);
    res.config = std::move(rc);
  }

  std::string rel(const fs::path& file) const { return relative_source_path(file, root_, scenario_dir_); }

  const ScenarioInput& in_;
  const ResolveOptions& opt_;
  const Schema& schema_;
  const registry::Registry& reg_;
  const FileSource& files_;
  fs::path scenario_path_, scenario_dir_, root_;
  Layer scenario_;
  std::vector<Layer> presets_;
  Layer cell_;
  std::vector<Layer> sets_;
  ValidationLog pending_s1_;
  std::vector<InputFile> inputs_;
};

}  // namespace

bool has_expanded_targets(Resolution resolution, const serial::TomlValue& tree) {
  if (resolution == Resolution::kFull) return true;
  const auto* from = tree.find_path("meta.resolved_from");
  return resolution == Resolution::kConfig && from != nullptr && from->is_string() && !from->as_string().empty();
}

std::optional<std::string> DiskFileSource::read(const fs::path& p) const {
  std::ifstream in(p, std::ios::binary);
  if (!in) return std::nullopt;
  std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (in.bad()) return std::nullopt;
  return bytes;
}

std::string_view ResolvedConfig::variant_of(std::string_view item_id) const {
  const auto it = variants.find(item_id);
  return it == variants.end() ? std::string_view() : std::string_view(it->second);
}

std::string relative_source_path(const fs::path& file, const fs::path& deploy_root, const fs::path& scenario_dir) {
  const fs::path f = normal_abs(file);
  if (auto r = inside(f, normal_abs(deploy_root))) return *r;
  if (auto r = inside(f, normal_abs(scenario_dir))) return *r;
  return utf8(f.filename());
}

ResolveResult resolve_config(const ScenarioInput& input, const ResolveOptions& opt, const Schema& schema,
                             const registry::Registry& reg, const FileSource& files) {
  return Resolver(input, opt, schema, reg, files).run();
}

}  // namespace sim::core::config
