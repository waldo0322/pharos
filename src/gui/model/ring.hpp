// SPDX-License-Identifier: MIT
// GUI tap rings and the 8-byte cell encoding of CH13 13.1.4. A ring element is one CSV row with one cell per column
// (the OCC element is the bin number and eight int64 occupancy values). The engine side (GuiTap) writes rows; the
// render side keeps them in record stores (13.3b.6) and turns cells back into CH12 EQ-12-001 text.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace sim::gui {

enum class Ring : std::uint8_t { DWELL, DWELL_TRUTH, DET, LOOK, EVENT, EVAL, TRUTH, OCC };
inline constexpr std::size_t kRingCount = 8;

constexpr std::size_t ring_index(Ring r) noexcept { return static_cast<std::size_t>(r); }

// Columns per element (13.1.4, TV-GUI-007): dwells.csv 1-22, dwells.csv 45, detections.csv 29, looks.csv 125,
// events.csv 17, eval_events.csv 17, truth.csv 17, OCC 9.
inline constexpr std::array<int, kRingCount> kRingColumns{22, 45, 29, 125, 17, 17, 17, 9};

// Column (0-based) that holds the record time, for the "store start time" of 13.3b.6: dwells.csv start_us,
// detections.csv start_us, looks.csv t_term_us, events.csv / eval_events.csv / truth.csv t_us; OCC: the bin number j
// (time j * Delta_u). SPEC-GAP: 13.3b.6 shows the store start time but does not name the time column of each ring.
inline constexpr std::array<int, kRingCount> kRingTimeColumn{1, 1, 2, 13, 1, 1, 1, 0};

// Column formats of each element, one letter per column, taken from the CH12 file schemas (12.3-12.6 "Type" columns):
// I int64, U uint64, F float64, B bool, S enum{...} or string (a string-table index). The renderer decodes cells by
// these formats (13.1.4: the format comes from the schema, not from the cell). OCC: bin number and eight int64.
inline constexpr std::array<std::string_view, kRingCount> kRingColumnTypes{
    "IIIIIISIUISFFFFFFIIIII",                                    // DWELL: dwells.csv 1-22
    "IIIIIISIUISFFFFFFIIIIIIBBSIFFFFIFFFFFFFIFBUIB",             // DWELL_TRUTH: dwells.csv 1-45
    "IUIIIUSIIIFFFFFFFFFFISBSIIBBI",                             // DET: detections.csv
    "IUSIISSIIIIIIIIIIIIBIIIIIIIIIIISIFFFFBIUFFFFFFFFIIFFFFFFFFFFIFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFIIBSIFFFFFFFFFI"
    "FFFFFFFFFFFBBBBBB",                                         // LOOK: looks.csv
    "IISISIIUUSSIIFFFS",                                         // EVENT: events.csv
    "IIISIISSSSFFFFFFI",                                         // EVAL: eval_events.csv
    "IIIFFFFFFFFFFFFBF",                                         // TRUTH: truth.csv
    "IIIIIIIII"};                                                // OCC

std::string_view to_token(Ring r) noexcept;

using Cell = std::uint64_t;

// Empty-cell markers (13.1.4): float64 columns use the NaN pattern 0x7FF8000000000001, every other column -2^63.
inline constexpr Cell kEmptyFloatCell = 0x7FF8000000000001ull;
inline constexpr Cell kEmptyCell = 0x8000000000000000ull;

constexpr Cell cell_int(std::int64_t v) noexcept { return static_cast<Cell>(v); }
constexpr Cell cell_uint(std::uint64_t v) noexcept { return v; }
constexpr Cell cell_bool(bool v) noexcept { return v ? 1u : 0u; }
// A float64 value; NaN (no value) becomes the float empty marker.
inline Cell cell_float(double v) noexcept { return std::isnan(v) ? kEmptyFloatCell : std::bit_cast<Cell>(v); }
// enum{...} and string columns: index into the tap string table, 1, 2, ... (13.1.4).
constexpr Cell cell_string(std::uint64_t index) noexcept { return index; }

// The empty marker of a column of format letter t (kRingColumnTypes).
constexpr Cell empty_cell_for(char t) noexcept { return t == 'F' ? kEmptyFloatCell : kEmptyCell; }

constexpr bool cell_empty(Cell c) noexcept { return c == kEmptyCell || c == kEmptyFloatCell; }
constexpr std::int64_t cell_as_int(Cell c) noexcept { return static_cast<std::int64_t>(c); }
inline double cell_as_float(Cell c) noexcept { return std::bit_cast<double>(c); }

}  // namespace sim::gui
