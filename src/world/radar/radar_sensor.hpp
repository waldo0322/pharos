// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/radar_sensor.hpp (sim_world). RadarSensor: the IRadarSensor of CH06 6.13 (execution procedure
// 6.13.3: EXECUTE_DWELL, NOISE, FINISH_LOOK, MEASURE, MEASURE_NCI) over the models of this directory.

#include <array>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include <pharos/geo_types.hpp>
#include <pharos/rng.hpp>
#include <pharos/types.hpp>

#include "core/messages.hpp"
#include "core/services.hpp"
#include "world/ids.hpp"
#include "world/radar/false_alarm.hpp"
#include "world/radar/iq.hpp"
#include "world/radar/monopulse.hpp"
#include "world/radar/multitarget.hpp"
#include "world/radar/pattern.hpp"
#include "world/radar/radar_params.hpp"
#include "world/radar/range_gate.hpp"
#include "world/radar/sensor_api.hpp"
#include "world/radar/truth_sidecar.hpp"
#include "world/target/rcs_fluct.hpp"
#include "world/target/target_api.hpp"

namespace sim::world::radar {

static_assert(kMaxDwellsPerLook <= core::kMaxLookDwells, "LookReturn::dwells holds every dwell of a look");

// The six (seven for SNR-GAUSS) RX-NOISE normals of one bin (NOISE of 6.13.3, CH03 purpose 4).
struct BinNoise {
  Cplx ws;
  Cplx we;
  Cplx wb;
  double wr = 0.0;  // 7th normal, SNR-GAUSS only (0 otherwise)
};
// STREAM(RX-NOISE, entity = dwell start us, index = i 2^16 + b); draws 12 (14) uniforms.
[[nodiscard]] BinNoise draw_bin_noise(std::uint64_t master, std::uint64_t run, Time start_us, int i, std::int32_t b,
                                      bool snr_gauss, rng::DrawSlot* slot);
// phi = 2 pi U(PHASE, entity = TargetId, index = dwell start us) (EQ-06-032).
[[nodiscard]] double draw_phase(std::uint64_t master, std::uint64_t run, TargetId n, Time start_us,
                                rng::DrawSlot* slot);

#if defined(PHAROS_TEST_HOOKS)
// Tests supply SensorTestHooks directly. An optional IAmplitudeCut sets the signal amplitude
// to zero after the phase draw.
class IAmplitudeCut {
 public:
  virtual ~IAmplitudeCut() = default;
  virtual bool zero(TargetId n, Time dwell_start_us) const = 0;  // true: alpha_n = 0 in the dwell starting then
};
struct SensorTestHooks {
  bool zero_noise = false;                   // NOISE: the RX-NOISE samples are 0 and no RX-NOISE stream is drawn
  const IAmplitudeCut* amplitude = nullptr;  // EXECUTE_DWELL after the PHASE draw; null: no cut
  const BinNoise* fixed_noise = nullptr;     // fixed receiver samples for numerical boundary cases
  double cal_tol_rel = kCalTolRel;           // zero requires an exactly representable crossing
};
#endif

struct RadarSensorSetup {
  RadarConfig radar;
  geo::GeoConfig geo;                 // CH04 make_geo_config of the run
  std::uint64_t master = 0;           // run.master_seed as uint64
  std::uint64_t run = 0;              // run index
  rng::DrawSlot* rx_noise_slot = nullptr;  // ledger cells of purposes 4, 5, 8 (CH02 2.7.4)
  rng::DrawSlot* phase_slot = nullptr;
  rng::DrawSlot* fa_slot = nullptr;
  Time t_start_us = 0;                // time stamp of a run-start error (beamwidth tables, setup checks)
  // Optional: an AntennaPattern whose beamwidth tables are copied instead of built again (they are built from kappa,
  // N, c_N and theta_sq0 only, 6.4.5; it may belong to another site, norm, variant or angle argument). Null: build at
  // construction.
  const AntennaPattern* prebuilt_pattern = nullptr;
#if defined(PHAROS_TEST_HOOKS)
  SensorTestHooks hooks;
#endif
};

class RadarSensor final : public IRadarSensor {
 public:
  // targets, rcs and bus outlive the sensor (RunContext order, CH02 2.4.6). The sensor iterates targets.target_ids()
  // (strictly ascending, else E-RES INTERNAL at setup.t_start_us) and writes W-SAMEBIN and W-MONODOMAIN to bus. A
  // radar configuration that check_radar_config refuses is E-RES INTERNAL at setup.t_start_us.
  RadarSensor(const RadarSensorSetup& setup, const ITargetSim& targets, target::RcsSampler& rcs,
              core::IRecordSink& bus);

  void begin_look(Time look_start_us, std::uint8_t k, Time dwell_us, TargetId target) override;
  void execute_dwell(const DwellCommand& cmd) override;
  void finish_look(LookReturn& ret, TruthSidecar& side) override;

  [[nodiscard]] const AntennaPattern& pattern() const noexcept { return pattern_; }
  [[nodiscard]] std::uint32_t illum_count(TargetId n) const;  // c_n before the next look
  [[nodiscard]] DetectionId next_detection_id() const noexcept { return next_id_; }

 private:
  struct DwellRaw {
    bool present = false;
    DwellCommand cmd{};
    GateBins bins{0, -1};
    Time tt = 0;
    AxisPoint xp{};
    std::vector<Contribution> contrib;  // (bin, TargetId) ascending
    std::vector<std::int32_t> warn_bins;  // bins of the targets with p_n >= p_warn (W-SAMEBIN), ascending later
    std::size_t row_begin = 0;
    std::size_t row_end = 0;
  };
  struct Candidate {  // one detection before DetectionId assignment
    core::Detection det{};
    TruthDet truth{};
  };

  void check_command(const DwellCommand& cmd) const;
  [[nodiscard]] std::size_t target_index(TargetId n) const;
  void set_obs_snr(const DwellRaw& raw, std::int32_t j, double r);
  void finish_blair_or(LookReturn& ret);
  void finish_nci(LookReturn& ret);
  [[nodiscard]] Candidate measure_dwell(const DwellRaw& raw, std::int32_t j, const Cplx& s, const Cplx& de,
                                        const Cplx& db, double r, double x, std::span<const Contribution> tg,
                                        const BinSums& sums, const BinNoise& nz) const;
  void range_measure(core::Detection& det, bool has_src, double ref_range_m, double x, double r_stat,
                     double wr, double r_hat_m, std::int32_t j, double dr_m) const;
  void check_finite(const LookReturn& ret, const TruthSidecar& side, Time t_us) const;
  [[nodiscard]] BinNoise noise(Time start_us, int i, std::int32_t b) const;
  void warn_samebin(const DwellCommand& cmd, std::int32_t j, Time t_us);
  void warn_monodomain(JobId job, DetectionId det, Time t_us);

  RadarConfig cfg_;
  MonoParams mono_;     // k_m0, r_max
  geo::GeoConfig geo_;  // td_s, the receive window, belongs to the look that began last (BEGIN_LOOK)
  std::uint64_t master_;
  std::uint64_t run_;
  rng::DrawSlot* rx_slot_;
  rng::DrawSlot* phase_slot_;
  rng::DrawSlot* fa_slot_;
  const ITargetSim& targets_;
  std::span<const TargetId> ids_;     // targets_.target_ids(): fixed for the run
  target::RcsSampler& rcs_;
  core::IRecordSink& bus_;
#if defined(PHAROS_TEST_HOOKS)
  SensorTestHooks hooks_;
#endif
  AntennaPattern pattern_;
  double omega0_;
  double k0_;

  // run state
  DetectionId next_id_ = 1;
  std::vector<std::uint32_t> illum_;  // per target index

  // look state
  bool look_open_ = false;
  Time t_s_ = 0;
  int k_ = 0;
  std::int64_t td_ = 0;               // t_d,J, the length of each dwell
  std::size_t own_ = 0;               // index of the target of the look, set and read with OWN-ECHO only
  std::uint64_t look_no_ = 0;
  std::array<DwellRaw, kMaxDwellsPerLook> raw_{};
  std::vector<TruthRow> rows_;
  std::vector<std::uint64_t> touched_stamp_;   // look_no_ when touched in this look
  std::vector<std::size_t> touched_;           // target indices touched in this look
  std::vector<std::uint64_t> rcs_stamp_;       // look_no_ when rcs_look_ was filled
  std::vector<std::array<double, kMaxDwellsPerLook>> rcs_look_;
  std::vector<double> rcs_mean_look_;          // sigma-bar at t_s

  // scratch reused between looks: no allocation in the steady state (CH02 2.2.2)
  std::array<std::vector<Candidate>, kMaxDwellsPerLook> per_dwell_;  // BLAIR-OR candidates per dwell
  std::vector<Candidate> nci_;                       // NCI candidates
  std::vector<std::pair<TargetId, double>> score_;   // EQ-06-040 NCI score of one bin
  std::vector<FaCandidate> fa_cand_;
  std::vector<std::int32_t> fa_e_;
  std::vector<std::int64_t> fa_idx_;
  std::vector<std::int32_t> bins_scratch_;
};

}  // namespace sim::world::radar
