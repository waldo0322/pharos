// SPDX-License-Identifier: MIT
// tests/unit/plugins_l2/l2_test_util.cpp: see l2_test_util.hpp.
#include "unit/plugins_l2/l2_test_util.hpp"

namespace l2test {

namespace {

const pl::detail::Registration* const kBuilt[] = {&sim_reg_dm, &sim_reg_edf, &sim_reg_hpedf, &sim_reg_wedd,
                                                  &sim_reg_wmdd};

}  // namespace

std::span<const pl::detail::Registration* const> built_plugins() { return kBuilt; }

const pl::detail::Registration* built(std::string_view alg_id) {
  for (const pl::detail::Registration* r : kBuilt)
    if (r->alg_id == alg_id) return r;
  return nullptr;
}

pl::JobView job_view(JobId id, pl::JobKind kind, TrackId track, Time release_us, Time deadline_us, Time exec_us,
                     double weight, std::optional<Time> release_req_us) {
  pl::JobView j{};
  j.id = id;
  j.kind = kind;
  j.track = kind == pl::JobKind::TRACK ? track : 0;
  j.state = pl::JobState::RELEASED;
  j.mode = pl::ReleaseMode::EXPLICIT;
  j.request_us = release_req_us.value_or(release_us);
  j.release_req_us = release_req_us.value_or(release_us);
  j.release_us = release_us;
  j.deadline_us = deadline_us;
  j.expiry_us = pl::kNoTime;
  j.latest_start_us = pl::kNoTime;
  j.period_us = pl::kNoTime;
  j.fixed_start_us = pl::kNoTime;
  j.start_us = pl::kNoTime;
  j.end_us = pl::kNoTime;
  j.k = static_cast<std::int8_t>(exec_us / 1000);
  j.waveform = 8;
  j.exec_us = exec_us;
  j.clamped = j.release_req_us != release_us;
  j.weight = weight;
  j.search_cell = -1;
  j.version = 1;
  return j;
}

const pl::RadarView& test_radar() {
  static const TestRadar radar;
  return radar;
}

std::string default_variant(std::string_view alg_id) {
  if (alg_id == "ALG-WMDD-v1" || alg_id == "ALG-WEDD-v1") return "PERIODIC";
  if (alg_id == "ALG-DM-v1") return "INVERSE-DEADLINE";
  if (alg_id == "ALG-HPEDF-v1") return "CONTINUOUS";
  if (alg_id == "ALG-EDF-v1") return "STATIC";
  throw std::invalid_argument("no default variant for " + std::string(alg_id));
}

}  // namespace l2test
