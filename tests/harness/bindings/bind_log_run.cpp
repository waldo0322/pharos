// SPDX-License-Identifier: MIT
// tests/harness/bindings/bind_log_run.cpp. Bindings of the CH12 test vectors that the log and manifest units answer:
// TV-LOG-007 (run folder names of CH12 12.1.1 and the DONE file of 12.1.3 for the TV-LOG-006 manifest file) and
// TV-LOG-008 (model_card.md and model_card.tex of Algorithm 12.4 for the TV-LOG-006 manifest). Keys: the docstring of
// tools/python/ch12/tv_emit.py.
#include <array>
#include <cstdint>
#include <span>
#include <string>

#include "bindings/bindings.hpp"
#include "bindings/json_edits.hpp"
#include "core/hash/sha256.hpp"
#include "core/serial/json.hpp"
#include "log/model_card.hpp"
#include "log/run_folder.hpp"

namespace sim::test::tv {

namespace {

std::string sha_hex(std::string_view bytes) { return sim::hash::to_hex(sim::hash::sha256(bytes)); }

std::uint32_t run_of(const Inputs& in) {
  const std::int64_t r = in.i64("run");
  if (r < 0 || r > 0xFFFFFFFFll) throw TvError("run outside uint32");
  return static_cast<std::uint32_t>(r);
}

void log_007(const CaseContext& cx, Actuals& out) {
  const std::string& op = cx.in.str("op");
  if (op == "campaign") {
    const std::int64_t cell = cx.in.i64("cell");
    if (cell < 0) throw TvError("negative cell");
    out.str("folder", sim::log::campaign_run_folder(cx.in.str("campaign_id"), static_cast<std::uint64_t>(cell),
                                                    run_of(cx.in)));
  } else if (op == "single") {
    out.str("folder", sim::log::single_run_folder(cx.in.str("scenario_id"), cx.in.i64("master_seed"), run_of(cx.in)));
  } else if (op == "done") {
    // DONE holds the SHA-256 of the manifest file of the run folder (CH12 12.1.3), here the case's manifest file.
    const std::string done = sim::log::done_text(cx.in.str("status"), cx.in.str("result_hash"),
                                                 sha_hex(cx.tv.data_file(cx.in.str("manifest")).bytes));
    out.str("content", done);
    out.i64("bytes", static_cast<std::int64_t>(done.size()));
    out.str("sha256", sha_hex(done));
  } else {
    throw TvError("unknown op " + op);
  }
}

void log_008(const CaseContext& cx, Actuals& out) {
  // The manifest file as it is, or, when the case edits it, the edited document written again as JSON.
  std::string bytes = cx.tv.data_file(cx.in.str("manifest")).bytes;
  const serial::TomlValue& edits = cx.in.raw("edits");
  if (!edits.as_array().empty()) {
    sim::serial::Value m = parse_json_or_throw(bytes);
    apply_edits(m, edits);
    bytes.clear();
    if (!sim::serial::write_json(m, bytes).ok()) throw TvError("the edited manifest cannot be written");
  }
  const sim::log::RunCard card = sim::log::make_run_card(bytes, cx.in.str("registry_hash"));
  out.str("md", card.md);
  out.str("md_sha256", sha_hex(card.md));
  out.boolean("w_registry", card.w_registry);
  if (cx.in.boolean("tex")) {
    out.str("tex", card.tex);
    out.str("tex_sha256", sha_hex(card.tex));
  }
}

constexpr std::array<Binding, 2> kLogRun = {{
    {"TV-LOG-007", Runner::kEngine, log_007},
    {"TV-LOG-008", Runner::kEngine, log_008},
}};

}  // namespace

std::span<const Binding> log_run_bindings() { return kLogRun; }

}  // namespace sim::test::tv
