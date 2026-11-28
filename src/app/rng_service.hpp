// SPDX-License-Identifier: MIT
// src/app/rng_service.hpp (sim_app). The per-run random service of CH02 2.4.6 member 1: the draw ledger of the run
// (one cell per purpose code of CH03 3.6.1, manifest rng.draws) and the plug-in stream factory of CH02 2.4.4.
//
// RngService is an internal type of sim_app (CH02 2.4.5). The world units take (master seed, run index, ledger cell)
// and derive their keys themselves (EQ-03-012), so the service is the holder of M, r and the ledger; it lives with the
// run assembler, its only owner.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include <pharos/rng.hpp>

#include "core/rng/key.hpp"
#include "core/rng/plugin_key.hpp"
#include "core/services.hpp"

namespace sim::app {

class RngService final : public core::IPluginRngFactory {
 public:
  static constexpr std::size_t kPurposeCount = 10;   // purposes 1 .. 10 of CH03 3.6.1 (99 TEST is not a run purpose)

  RngService(std::uint64_t master, std::uint64_t run) noexcept : master_(master), run_(run) {}
  RngService(const RngService&) = delete;
  RngService& operator=(const RngService&) = delete;

  [[nodiscard]] std::uint64_t master() const noexcept { return master_; }
  [[nodiscard]] std::uint64_t run() const noexcept { return run_; }

  // The ledger cell of a purpose; the component that draws from the purpose's streams gets it at construction.
  [[nodiscard]] rng::DrawSlot* slot(rng::Purpose p) noexcept { return &ledger_[index(p)]; }
  [[nodiscard]] const rng::DrawSlot& cell(rng::Purpose p) const noexcept { return ledger_[index(p)]; }

  // core::IPluginRngFactory: a purpose-6 stream that starts at K_plg of CH02 EQ-02-011.
  rng::Stream make(std::uint64_t entity, std::uint64_t index_in_plugin) override {
    const std::uint64_t k = rng::derive_key(master_, run_, rng::Purpose::Plugin, entity, index_in_plugin);
    return rng::Stream(rng::plugin_stream_key(k), slot(rng::Purpose::Plugin));
  }

  // CH03 3.6.1 name of a purpose code 1 .. 10 (manifest rng.draws[].name).
  [[nodiscard]] static constexpr std::string_view purpose_name(std::size_t code) noexcept {
    constexpr std::array<std::string_view, kPurposeCount + 1> kNames = {
        "", "SCENARIO", "TRAJECTORY", "RCS", "RX-NOISE", "PHASE", "PLUGIN", "ORACLE", "FALSE-ALARM", "CUE", "EVAL"};
    return code <= kPurposeCount ? kNames[code] : std::string_view();
  }
  // Ledger cell by purpose code 1 .. 10.
  [[nodiscard]] const rng::DrawSlot& cell(std::size_t code) const noexcept { return ledger_[code]; }

 private:
  static constexpr std::size_t index(rng::Purpose p) noexcept {
    const auto c = static_cast<std::uint64_t>(p);
    return c <= kPurposeCount ? static_cast<std::size_t>(c) : 0;   // cell 0 is unused (TEST streams are not counted)
  }

  std::uint64_t master_;
  std::uint64_t run_;
  std::array<rng::DrawSlot, kPurposeCount + 1> ledger_{};
};

}  // namespace sim::app
