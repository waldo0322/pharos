// SPDX-License-Identifier: MIT
// src/log/manifest_campaign.cpp (sim_log). campaign_manifest.json and H_camp (CH12 12.10.2, EQ-12-012).
#include "log/manifest_campaign.hpp"

#include <algorithm>
#include <utility>

#include "core/hash/sha256.hpp"
#include "core/records/codes.hpp"
#include "core/serial/jcs.hpp"
#include "log/level.hpp"
#include "log/manifest.hpp"

namespace sim::log {

namespace {

using serial::Array;
using serial::Member;
using serial::Object;
using serial::Value;

Value str(std::string_view s) { return Value::string(std::string(s)); }
Value opt_str(const std::optional<std::string>& s) { return s ? str(*s) : Value::null(); }
void add(Object& o, std::string_view name, Value v) { o.push_back(Member{std::string(name), std::move(v)}); }

constexpr std::string_view kStatusOrder[] = {"OK",           "REJECTED", "ABORT_PLUGIN", "ABORT_NUMERIC",
                                             "ABORT_RESOURCE", "ABORT_IO", "ABORT_USER"};
// Algorithm 12.3 reason order.
constexpr std::string_view kReasonOrder[] = {"UNDOCUMENTED_BASIS", "DEFERRED_ITEM",
                                             "UNKNOWN_KEYS_ALLOWED",
                                             "ORACLE",               "PLUGIN_LENIENT",     "EXPERIMENTAL_VARIANT",
                                             "REFERENCE_CHANGED",    "VALIDATION_VARIANT"};

std::string_view status_text(RunStatus s) noexcept {
  return core::records::token(static_cast<core::records::RunStatus>(static_cast<std::uint16_t>(s)));
}

bool plan_less(const CampaignRun* a, const CampaignRun* b) noexcept {
  return a->cell != b->cell ? a->cell < b->cell : a->run < b->run;
}

std::vector<const CampaignRun*> plan_order(std::span<const CampaignRun> runs) {
  std::vector<const CampaignRun*> order;
  for (const CampaignRun& r : runs) order.push_back(&r);
  std::stable_sort(order.begin(), order.end(), plan_less);
  return order;
}

void put_u32(std::uint8_t* p, std::uint32_t v) noexcept {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}

Value file_digests(std::vector<FileDigest> files) {
  std::stable_sort(files.begin(), files.end(), [](const FileDigest& a, const FileDigest& b) {
    return std::string_view(a.path) < std::string_view(b.path);
  });
  Array a;
  for (const FileDigest& f : files) {
    Object o;
    add(o, "path", str(f.path));
    add(o, "sha256", str(f.sha256));
    a.push_back(Value::object(std::move(o)));
  }
  return Value::array(std::move(a));
}

Value campaign_object(const CampaignDefinition& c) {
  Object o;
  add(o, "id", str(c.id));
  add(o, "file_sha256", str(c.file_sha256));
  add(o, "def_hash", str(c.def_hash));
  add(o, "base_files", file_digests(c.base_files));
  add(o, "master_seed", Value::string(std::to_string(c.master_seed)));
  add(o, "cell_kind", str(c.cell_kind));
  add(o, "run_index_base", Value::integer(c.run_index_base));
  add(o, "runs_per_cell", Value::integer(c.runs_per_cell));
  add(o, "runs_total", Value::integer(c.runs_total));
  add(o, "log_level", str(level_token(c.log_level)));
  add(o, "detail_runs_per_cell", Value::integer(c.detail_runs_per_cell));
  Array axes;
  for (const CampaignAxis& ax : c.axes) {
    Object ao;
    Array keys;
    for (const std::string& k : ax.keys) keys.push_back(str(k));
    add(ao, "keys", Value::array(std::move(keys)));
    add(ao, "values", Value::array(ax.values));
    axes.push_back(Value::object(std::move(ao)));
  }
  add(o, "axes", Value::array(std::move(axes)));
  Array arms;
  for (const CampaignArm& arm : c.arms) {
    Array set;
    for (const CampaignSetItem& s : arm.set) {
      Object so;
      add(so, "key", str(s.key));
      add(so, "value", s.value);
      set.push_back(Value::object(std::move(so)));
    }
    Object ao;
    add(ao, "name", str(arm.name));
    add(ao, "set", Value::array(std::move(set)));
    arms.push_back(Value::object(std::move(ao)));
  }
  add(o, "arms", Value::array(std::move(arms)));
  add(o, "t1_double", str(c.t1_double ? "ON" : "OFF"));
  return Value::object(std::move(o));
}

Value cells_array(const std::vector<CampaignCellRecord>& cells) {
  std::vector<const CampaignCellRecord*> order;
  for (const CampaignCellRecord& c : cells) order.push_back(&c);
  std::stable_sort(order.begin(), order.end(),
                   [](const CampaignCellRecord* a, const CampaignCellRecord* b) { return a->cell < b->cell; });
  Array a;
  for (const CampaignCellRecord* c : order) {
    Value values = c->values;
    serial::sort_members_deep(values);
    Object o;
    add(o, "cell", Value::integer(c->cell));
    add(o, "arm", opt_str(c->arm));
    add(o, "values", std::move(values));
    add(o, "config_hash", str(c->config_hash));
    add(o, "excluded", Value::boolean(c->excluded));
    add(o, "n_stage1", Value::integer(c->n_stage1));
    add(o, "n_stage2", Value::integer(c->n_stage2));
    add(o, "decision", opt_str(c->decision));
    add(o, "n_rejected", Value::integer(c->n_rejected));
    a.push_back(Value::object(std::move(o)));
  }
  return Value::array(std::move(a));
}

Value stage2_value(const std::optional<std::vector<Stage2Cell>>& s2) {
  if (!s2) return Value::null();
  Array cells;
  for (const Stage2Cell& c : *s2) {
    Object o;
    add(o, "cell", Value::integer(c.cell));
    add(o, "criterion", str(c.criterion));
    add(o, "decision1", str(c.decision1));
    add(o, "lower", c.lower ? Value::number(*c.lower) : Value::null());
    add(o, "upper", c.upper ? Value::number(*c.upper) : Value::null());
    add(o, "n_stopped", Value::integer(c.n_stopped));
    add(o, "add_runs", Value::integer(c.add_runs));
    cells.push_back(Value::object(std::move(o)));
  }
  Object o;
  add(o, "rule", str("EXTEND-UNDECIDED"));
  add(o, "cells", Value::array(std::move(cells)));
  return Value::object(std::move(o));
}

std::vector<std::string> campaign_reasons(const CampaignManifestInputs& in) {
  std::vector<std::string> seen;
  bool plugin_abort = false;
  for (const CampaignRun& r : in.runs) {
    if (r.status == RunStatus::ABORT_PLUGIN) plugin_abort = true;
    for (const std::string& t : r.exploratory_reasons) {
      if (std::find(seen.begin(), seen.end(), t) == seen.end()) seen.push_back(t);
    }
  }
  std::vector<std::string> out;
  for (std::string_view t : kReasonOrder) {
    if (std::find(seen.begin(), seen.end(), t) != seen.end()) out.emplace_back(t);
  }
  // A run reason outside the Algorithm 12.3 list keeps its first-seen place after the eight (CH12 12.10.2).
  for (const std::string& t : seen) {
    if (std::find(std::begin(kReasonOrder), std::end(kReasonOrder), t) == std::end(kReasonOrder)) out.push_back(t);
  }
  if (in.mixed_build) out.emplace_back("MIXED_BUILD");
  if (plugin_abort) out.emplace_back("PLUGIN_ABORT");
  return out;
}

std::string hex(std::span<const std::uint8_t> b) {
  hash::Sha256Digest d{};
  std::copy_n(b.begin(), std::min(b.size(), d.size()), d.begin());
  return hash::to_hex(d);
}

}  // namespace

std::array<std::uint8_t, 43> campaign_record(const CampaignRun& r) {
  std::array<std::uint8_t, 43> rho{};
  put_u32(rho.data(), static_cast<std::uint32_t>(r.cell));
  put_u32(rho.data() + 4, r.run);
  rho[8] = r.stage;
  const auto status = static_cast<std::uint16_t>(r.status);
  rho[9] = static_cast<std::uint8_t>(status & 0xFFu);
  rho[10] = static_cast<std::uint8_t>(status >> 8);
  if (r.status != RunStatus::REJECTED) std::copy(r.result_hash.begin(), r.result_hash.end(), rho.begin() + 11);
  return rho;
}

std::array<std::uint8_t, 32> campaign_hash(std::span<const CampaignRun> runs) {
  hash::Sha256 sha;
  const auto frame = [&sha](std::span<const std::uint8_t> b) {
    std::uint8_t len[4];
    put_u32(len, static_cast<std::uint32_t>(b.size()));
    sha.update(len, sizeof len);
    sha.update(b);
  };
  constexpr std::string_view head = "campaign/1";
  frame(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(head.data()), head.size()));
  for (const CampaignRun* r : plan_order(runs)) {
    const std::array<std::uint8_t, 43> rho = campaign_record(*r);
    frame(rho);
  }
  return sha.finish();
}

CampaignWarning campaign_warning(std::string_view code, std::optional<std::int64_t> cell, std::string_view name,
                                 std::string_view value, std::string_view text) {
  std::string m(code);
  m += cell ? " campaign:c" + std::to_string(*cell) : std::string(" campaign");
  m += " ";
  m += name;
  m += " = ";
  m += value;
  m += ": ";
  m += text;
  return CampaignWarning{std::string(code), cell, std::move(m)};
}

CampaignWarning warn_campdup(std::int64_t cell, std::string_view cell_config_hash, std::int64_t prev_cell) {
  return campaign_warning("W-CAMPDUP", cell, "config_hash", cell_config_hash.substr(0, 16),
                          "same configuration hash as cell " + std::to_string(prev_cell));
}

CampaignWarning warn_emptycell(std::int64_t cell) {
  return campaign_warning("W-EMPTYCELL", cell, "n_targets", "0", "no evaluated target in the cell");
}

namespace {

std::string undefined_text(std::int64_t count, std::int64_t replicates) {
  return "undefined bootstrap replicates " + std::to_string(count) + " of " + std::to_string(replicates);
}

}  // namespace

CampaignWarning warn_bootundef(std::int64_t cell, std::int64_t metric_index, std::string_view row_kind,
                               std::string_view group, std::optional<std::int64_t> count, std::int64_t replicates) {
  std::string text = count ? undefined_text(*count, replicates) : std::string("no runs for the bootstrap");
  text += " in the ";
  text += row_kind;
  text += " row of group ";
  text += group;
  return campaign_warning("W-BOOTUNDEF", cell, "e", std::to_string(metric_index), text);
}

CampaignWarning warn_bootundef_pair(std::int64_t cell_a, std::int64_t cell_b, std::int64_t metric_index,
                                    std::int64_t count, std::int64_t replicates) {
  return campaign_warning("W-BOOTUNDEF", std::nullopt, "e", std::to_string(metric_index),
                          undefined_text(count, replicates) + " for the pair cell_a = " + std::to_string(cell_a) +
                              ", cell_b = " + std::to_string(cell_b) + "; its paired interval is dropped");
}

CampaignWarning warn_aborted(std::int64_t cell, std::int64_t n_stopped) {
  return campaign_warning("W-ABORTED", cell, "n_abort", std::to_string(n_stopped),
                          "stopped runs are left out of the cell estimates; decision limits count them with assumed "
                          "outcomes; in pairs of stage-one runs the failure fraction counts all their targets as failed "
                          "and the other metrics get no estimate");
}

Value build_campaign_manifest(const CampaignManifestInputs& in) {
  const std::vector<const CampaignRun*> order = plan_order(in.runs);
  Object counts;
  for (std::string_view s : kStatusOrder) {
    std::int64_t n = 0;
    for (const CampaignRun* r : order) n += status_text(r->status) == s ? 1 : 0;
    add(counts, s, Value::integer(n));
  }
  Array excluded;
  for (const CampaignRun* r : order) {
    if (r->status == RunStatus::OK) continue;
    Object o;
    add(o, "cell", Value::integer(r->cell));
    add(o, "run", Value::integer(r->run));
    add(o, "status", str(status_text(r->status)));
    excluded.push_back(Value::object(std::move(o)));
  }
  const std::vector<std::string> reasons = campaign_reasons(in);
  Array reason_values;
  for (const std::string& t : reasons) reason_values.push_back(str(t));
  Array warnings;
  for (const CampaignWarning& w : in.warnings) {
    Object o;
    add(o, "code", str(w.code));
    add(o, "cell", w.cell ? Value::integer(*w.cell) : Value::null());
    add(o, "message", str(w.message));
    warnings.push_back(Value::object(std::move(o)));
  }
  std::vector<const BatchFile*> batch;
  for (const BatchFile& b : in.batch_files) batch.push_back(&b);
  std::stable_sort(batch.begin(), batch.end(), [](const BatchFile* a, const BatchFile* b) {
    return std::string_view(a->path) < std::string_view(b->path);
  });
  Array batch_files;
  for (const BatchFile* b : batch) {
    Object o;
    add(o, "path", str(b->path));
    add(o, "rows", Value::integer(b->rows));
    add(o, "sha256", str(b->sha256));
    batch_files.push_back(Value::object(std::move(o)));
  }
  Array failures;
  for (const CampaignRunRef& f : in.env.finalize_failures) {
    Object o;
    add(o, "cell", Value::integer(f.cell));
    add(o, "run", Value::integer(f.run));
    failures.push_back(Value::object(std::move(o)));
  }
  Object env;
  add(env, "threads", Value::integer(in.env.threads));
  add(env, "cpu_model", str(in.env.cpu_model));
  add(env, "os", str(in.env.os));
  add(env, "wall_start_utc", str(in.env.wall_start_utc));
  add(env, "wall_end_utc", str(in.env.wall_end_utc));
  add(env, "wall_s", Value::number(in.env.wall_s));
  add(env, "finalize_failures", Value::array(std::move(failures)));

  Object o;
  add(o, "$schema", str(kCampaignManifestSchemaUrn));
  add(o, "tool", tool_json(in.tool));
  add(o, "build", build_json(in.build));
  add(o, "campaign", campaign_object(in.campaign));
  add(o, "cells", cells_array(in.cells));
  add(o, "stage2", stage2_value(in.stage2));
  add(o, "counts", Value::object(std::move(counts)));
  add(o, "excluded", Value::array(std::move(excluded)));
  add(o, "exploratory", Value::boolean(!reasons.empty()));
  add(o, "exploratory_reasons", Value::array(std::move(reason_values)));
  add(o, "warnings", Value::array(std::move(warnings)));
  add(o, "campaign_hash", str(hex(campaign_hash(in.runs))));
  add(o, "batch_files", Value::array(std::move(batch_files)));
  add(o, "env", Value::object(std::move(env)));
  Value m = Value::object(std::move(o));
  m.set("manifest_digest", Value::string(manifest_digest(m)));   // the EQ-12-004 rule (12.10.2)
  return m;
}

CampaignManifestResult write_campaign_manifest(const CampaignManifestInputs& in, const serial::JsonSchema& schema) {
  CampaignManifestResult out;
  Value m = build_campaign_manifest(in);
  // The writer pass of the run manifest (finish_manifest): a refused value fails at its own pointer before the schema
  // check, and the digest is that of the object with the value null.
  if (const std::optional<std::string> refused = clear_unwritable(m)) {
    out.schema_ok = false;
    out.failure_path = *refused;
    m.set("manifest_digest", Value::string(manifest_digest(m)));
  } else {
    const serial::SchemaResult check = schema.validate(m);
    if (!check.ok) {
      out.schema_ok = false;
      out.failure_path = check.failure.instance_path;
    }
  }
  serial::write_json(m, out.bytes);   // cannot be refused after clear_unwritable
  return out;
}

}  // namespace sim::log
