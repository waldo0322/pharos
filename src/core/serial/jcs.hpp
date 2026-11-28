// SPDX-License-Identifier: MIT
// src/core/serial/jcs.hpp (sim_serial). RFC 8785 JSON Canonicalization Scheme (JCS) as CH02 EQ-02-001, EQ-02-002,
// CH10 EQ-10-003, EQ-10-004 and CH12 EQ-12-004, EQ-12-013 use it: no whitespace (sec. 3.2.1), strings by
// sec. 3.2.2.2, numbers by ECMAScript Number::toString (sec. 3.2.2.3, -0 -> 0, NaN and +-inf refused), object
// members sorted by the UTF-16 code units of their names (sec. 3.2.3), UTF-8 output (sec. 3.2.4).
// The same code serves sim_regtool and the executable (CH02 2.1.3), so H_reg is computed once in one way.
#pragma once

#include <string>
#include <string_view>

#include "core/serial/json.hpp"

namespace sim::serial {

// Appends JCS(v) to out (nothing on failure). An integer value is written as the ECMAScript text of the same
// number; it must satisfy |v| < 2^53 (kIntRange otherwise), which J (CH10 EQ-10-002) guarantees by mapping
// configuration integers to strings.
WriteResult write_jcs(const Value& v, std::string& out);

// SHA-256 of UTF8(JCS(v)) in 64 lower-case hexadecimal digits; empty when write_jcs fails (r gets the reason).
std::string jcs_sha256_hex(const Value& v, WriteResult* r = nullptr);

// Strict weak order of member names by UTF-16 code units (RFC 8785 sec. 3.2.3). It is total on any byte strings:
// valid UTF-8 comes before malformed input, and two malformed strings compare by bytes.
bool utf16_less(std::string_view a, std::string_view b) noexcept;

}  // namespace sim::serial
