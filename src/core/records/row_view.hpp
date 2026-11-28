// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/records/row_view.hpp (sim_core, internal). RowView and Cell of CH12 12.11.1, used by
// IRecordSink (CH02 2.4.4); here because sim_core cannot depend on sim_log (CH02 2.1.3).
// sim_log uses "using RowView = core::RowView;" (CH12 12.11.1).
#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <variant>

namespace sim::core {

using Cell = std::variant<std::monostate, std::int64_t, std::uint64_t, double, bool, std::string_view>;
                                       // monostate = missing cell; string_view = token, ID or hash text

struct RowView {                       // one CSV row of a schema in CH12 12.3 - 12.6, before text conversion
  std::string_view file;               // e.g. "looks.csv"
  std::span<const Cell> cells;         // in schema column order
};

}  // namespace sim::core
