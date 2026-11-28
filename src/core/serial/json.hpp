// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/serial/json.hpp (sim_serial). Own JSON value, reader and writer (CH02 2.1.3, 2.10.7: no third-party
// JSON code). Writer: CH12 12.2.3 (RFC 8259, two-space indent, one member or element per line, ": ", EQ-12-001
// numbers, RFC 8785 sec. 3.2.2.2 strings, one final LF). The RFC 8785 canonical form is in jcs.hpp.
//
// Integers and binary64 numbers are kept apart: an integer is written as a JSON number only when |v| < 2^53
// (CH12 12.2.3), so seeds, hashes and large Time values must be stored as decimal strings by the caller.
// Objects keep their member order: the manifest writer inserts schema-named members in the order of CH12 12.7.1
// and sorts data-named maps with sort_members (UTF-16 order, CH12 12.2.3).
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace sim::serial {

class Value;
struct Member;
using Array = std::vector<Value>;
using Object = std::vector<Member>;  // member order is kept

enum class Kind : std::uint8_t { kNull, kBool, kInt, kFloat, kString, kArray, kObject };

class Value {
 public:
  Value() noexcept = default;  // null
  static Value null() noexcept { return Value(); }
  static Value boolean(bool b);
  static Value integer(std::int64_t v);
  static Value number(double v);
  static Value string(std::string s);
  static Value array(Array a = {});
  static Value object(Object o = {});

  Kind kind() const noexcept { return static_cast<Kind>(v_.index()); }
  bool is_null() const noexcept { return kind() == Kind::kNull; }
  bool is_bool() const noexcept { return kind() == Kind::kBool; }
  bool is_int() const noexcept { return kind() == Kind::kInt; }
  bool is_float() const noexcept { return kind() == Kind::kFloat; }
  bool is_number() const noexcept { return is_int() || is_float(); }
  bool is_string() const noexcept { return kind() == Kind::kString; }
  bool is_array() const noexcept { return kind() == Kind::kArray; }
  bool is_object() const noexcept { return kind() == Kind::kObject; }

  // Typed access; the wrong kind throws std::bad_variant_access (a programming error).
  bool as_bool() const { return std::get<bool>(v_); }
  std::int64_t as_int() const { return std::get<std::int64_t>(v_); }
  double as_float() const { return std::get<double>(v_); }
  double as_double() const;  // an integer or a binary64 as binary64
  const std::string& as_string() const { return std::get<std::string>(v_); }
  std::string& as_string() { return std::get<std::string>(v_); }
  const Array& as_array() const { return std::get<Array>(v_); }
  Array& as_array() { return std::get<Array>(v_); }
  const Object& as_object() const { return std::get<Object>(v_); }
  Object& as_object() { return std::get<Object>(v_); }

  // Object members by name; nullptr when this is not an object or the name is absent.
  const Value* find(std::string_view name) const;
  Value* find(std::string_view name);
  // Object only: replaces the member of that name, or appends it.
  Value& set(std::string_view name, Value v);
  // Object only: removes the member; false when absent.
  bool erase(std::string_view name);
  // Array only.
  Value& push_back(Value v);

 private:
  std::variant<std::monostate, bool, std::int64_t, double, std::string, Array, Object> v_;
};

struct Member {
  std::string name;
  Value value;
};

// JSON value equality of JSON Schema (const, enum, uniqueItems): numbers by mathematical value (1 == 1.0),
// booleans distinct from numbers, objects as unordered member sets, arrays element by element.
bool json_equal(const Value& a, const Value& b);

// Three-way comparison of two numbers (integer or binary64) by exact mathematical value. NaN is no JSON number
// (the reader never makes one, the writers refuse it); a pair with a NaN gives 1, so it is never equal.
int compare_numbers(const Value& a, const Value& b);

// ---------------------------------------------------------------------------------------------- reader

struct JsonParseError {
  std::size_t offset = 0;   // byte offset of the error
  std::uint32_t line = 0;   // 1-based
  std::uint32_t column = 0; // 1-based UTF-8 byte column
  std::string message;      // English, fixed template
};

struct JsonParseResult {
  Value value;
  bool ok = false;
  JsonParseError error;  // valid when !ok
};

// RFC 8259 text in UTF-8 (CH02 2.8.2: embedded registry JSON, manifests for --replay and --model-card).
// Accepted input is I-JSON (RFC 7493, the input domain of RFC 8785 sec. 3): valid UTF-8, no unpaired surrogate
// escapes, unique member names. A number without fraction and exponent with |v| < 2^53 is read as an integer;
// every other number is read as the nearest binary64 (std::from_chars), without notice when that rounds
// (9007199254740993 is read as 9007199254740992). Numbers outside the binary64 range are errors, and so is a
// non-zero literal that rounds to zero (1e-400, 2e-324; 3e-324 is read as 5e-324). A leading byte order mark and
// more than kJsonMaxDepth nested arrays or objects are errors; scalars inside the innermost container do not count.
// SPEC-GAP: the spec sets no nesting limit; 512 keeps the recursive reader far from the stack limit and far
// above the nesting of the CH12 documents.
inline constexpr int kJsonMaxDepth = 512;
JsonParseResult parse_json(std::string_view text);

// ---------------------------------------------------------------------------------------------- writer

enum class WriteError : std::uint8_t {
  kNone,
  kNonFinite,      // NaN or +-inf (E-NUM, CH02 2.4b.4)
  kIntRange,       // integer with |v| >= 2^53 (CH12 12.2.3: write it as a decimal string)
  kInvalidUtf8,    // a string or member name that is not valid UTF-8
  kDuplicateName,  // two members of one object with the same name (RFC 8785 input rule)
};

struct WriteResult {
  WriteError error = WriteError::kNone;
  std::string path;  // JSON Pointer (RFC 6901) of the offending value or member
  bool ok() const noexcept { return error == WriteError::kNone; }
};

// CH12 12.2.3 text of v, appended to out (nothing is appended when the result is not ok).
WriteResult write_json(const Value& v, std::string& out);

// The RFC 8785 sec. 3.2.2.2 string form shared by write_json and write_jcs: '"' and '\' escaped, U+0008, U+0009,
// U+000A, U+000C, U+000D as \b \t \n \f \r, other U+0000 - U+001F as lower-case \u00hh, the rest verbatim.
// The input must be valid UTF-8 (not checked here).
void append_json_string(std::string& out, std::string_view s);

// RFC 6901 escaping of one reference token ("~" -> "~0", "/" -> "~1").
void append_pointer_token(std::string& out, std::string_view token);

// Sorts the members of every object of v, recursively, by the UTF-16 code units of their names (CH12 12.2.3
// rule for data-named members, the order of EQ-12-004). Names are not checked here (write_json and write_jcs refuse
// malformed UTF-8); a malformed name sorts after every valid one (utf16_less), so the sort is always well defined.
void sort_members_deep(Value& v);
void sort_members(Object& o);

// prune of EQ-12-013 and the key exclusion of CH10 10.1.9: deletes every object member whose dotted path from
// the root matches a pattern, then deletes the objects that became empty through that deletion, innermost first.
// A pattern is a dotted member path ("run.master_seed"); a last segment "*" matches every member below the prefix
// ("logging.*"). Arrays are transparent: "target.label" matches the member label of every element of the array
// target. Array elements themselves are never removed.
void prune_paths(Value& v, std::span<const std::string_view> patterns);

}  // namespace sim::serial
