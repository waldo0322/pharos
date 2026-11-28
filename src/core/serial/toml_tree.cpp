// SPDX-License-Identifier: MIT
// src/core/serial/toml_tree.cpp (sim_serial). See toml_tree.hpp and toml_bridge.hpp.
#include "core/serial/toml_bridge.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/serial/number.hpp"

namespace sim::serial {

// ---------------------------------------------------------------------------------------------- tree

TomlValue::TomlValue() : v_(TomlTable{}) {}

TomlValue TomlValue::integer(std::int64_t v, SourcePos p) {
  TomlValue t;
  t.v_ = v;
  t.pos_ = p;
  return t;
}

TomlValue TomlValue::real(double v, SourcePos p) {
  TomlValue t;
  t.v_ = v;
  t.pos_ = p;
  return t;
}

TomlValue TomlValue::string(std::string s, SourcePos p) {
  TomlValue t;
  t.v_ = std::move(s);
  t.pos_ = p;
  return t;
}

TomlValue TomlValue::boolean(bool b, SourcePos p) {
  TomlValue t;
  t.v_ = b;
  t.pos_ = p;
  return t;
}

TomlValue TomlValue::array(TomlArray a, SourcePos p) {
  TomlValue t;
  t.v_ = std::move(a);
  t.pos_ = p;
  return t;
}

TomlValue TomlValue::table(TomlTable tb, SourcePos p) {
  std::stable_sort(tb.begin(), tb.end(), [](const TomlMember& a, const TomlMember& b) { return a.key < b.key; });
  TomlValue t;
  t.v_ = std::move(tb);
  t.pos_ = p;
  return t;
}

namespace {

TomlTable::const_iterator lower(const TomlTable& t, std::string_view key) {
  return std::lower_bound(t.begin(), t.end(), key,
                          [](const TomlMember& m, std::string_view k) { return std::string_view(m.key) < k; });
}

}  // namespace

const TomlValue* TomlValue::find(std::string_view key) const {
  if (!is_table()) return nullptr;
  const TomlTable& t = as_table();
  const auto it = lower(t, key);
  return (it != t.end() && it->key == key) ? &it->value : nullptr;
}

TomlValue* TomlValue::find(std::string_view key) {
  return const_cast<TomlValue*>(static_cast<const TomlValue*>(this)->find(key));
}

TomlValue& TomlValue::set(std::string_view key, TomlValue v) {
  TomlTable& t = as_table();
  const auto pos = lower(t, key) - t.cbegin();
  const auto it = t.begin() + pos;
  if (it != t.end() && it->key == key) {
    it->value = std::move(v);
    return it->value;
  }
  return t.insert(it, TomlMember{std::string(key), std::move(v)})->value;
}

bool TomlValue::erase(std::string_view key) {
  if (!is_table()) return false;
  TomlTable& t = as_table();
  const auto pos = lower(t, key) - t.cbegin();
  const auto it = t.begin() + pos;
  if (it == t.end() || it->key != key) return false;
  t.erase(it);
  return true;
}

const TomlValue* TomlValue::find_path(std::string_view dotted) const {
  const TomlValue* cur = this;
  while (cur != nullptr) {
    const auto dot = dotted.find('.');
    cur = cur->find(dotted.substr(0, dot));
    if (dot == std::string_view::npos) return cur;
    dotted.remove_prefix(dot + 1);
  }
  return nullptr;
}

// ---------------------------------------------------------------------------------------------- from toml++

namespace {

constexpr std::size_t kNoOffset = static_cast<std::size_t>(-1);

// toml++ counts columns in code points (parser.inl, utf8 reader); CH10 10.5.1 wants UTF-8 byte columns.
class PosMap {
 public:
  PosMap(std::string_view src, std::uint32_t line1_offset) : src_(src), off1_(line1_offset) {
    if (!src_.empty()) {
      starts_.push_back(0);
      for (std::size_t i = 0; i < src_.size(); ++i) {
        if (src_[i] == '\n') starts_.push_back(i + 1);
      }
    }
  }

  // Byte offset in the source of a toml++ position; kNoOffset when the line is not in the source.
  std::size_t offset(const toml::source_position& p) const {
    if (p.line == 0 || p.line > starts_.size()) return kNoOffset;
    std::size_t i = starts_[p.line - 1];
    std::uint32_t c = 1;
    while (c < p.column && i < src_.size() && src_[i] != '\n') {
      const auto b = static_cast<unsigned char>(src_[i]);
      i = std::min(src_.size(), i + (b < 0x80 ? 1 : (b >= 0xF0 ? 4 : (b >= 0xE0 ? 3 : 2))));
      ++c;
    }
    return i;
  }

  SourcePos map(const toml::source_position& p) const {
    if (p.line == 0) return {};
    const std::size_t off = offset(p);
    if (off == kNoOffset) return {p.line, p.column + (p.line == 1 ? off1_ : 0)};
    return at(off);
  }

  // Line and byte column of a byte offset of the source.
  SourcePos at(std::size_t off) const {
    if (starts_.empty()) return {};
    const auto line = static_cast<std::size_t>(std::upper_bound(starts_.begin(), starts_.end(), off) - starts_.begin());
    SourcePos r{static_cast<std::uint32_t>(line), static_cast<std::uint32_t>(off - starts_[line - 1] + 1)};
    if (line == 1) r.column += off1_;
    return r;
  }

 private:
  std::string_view src_;
  std::uint32_t off1_;
  std::vector<std::size_t> starts_;
};

constexpr std::string_view kOverflowText = "real value is outside the binary64 range";

// Reals that overflow binary64. toml++ 3.4.0 refuses them as a parse error, so parse_toml patches each one into a
// finite literal and parses again (see there); the conversion then reports the patched literals.
struct Overflow {
  std::vector<std::size_t> starts;  // byte offsets of the literals in the source, ascending
  std::vector<bool> reported;       // per literal: an issue was raised at its node
};

struct Ctx {
  const PosMap& pos;
  std::vector<TomlIssue>& issues;
  Overflow* overflow;  // nullptr: no patched literals
};

// True (and the literal marked) when the floating-point node n is a patched overflowing literal.
bool is_overflow_literal(const toml::node& n, Ctx& ctx) {
  if (ctx.overflow == nullptr) return false;
  const std::size_t off = ctx.pos.offset(n.source().begin);
  const std::vector<std::size_t>& s = ctx.overflow->starts;
  const auto it = std::lower_bound(s.begin(), s.end(), off);
  if (it == s.end() || *it != off) return false;
  ctx.overflow->reported[static_cast<std::size_t>(it - s.begin())] = true;
  return true;
}

bool convert_node(const toml::node& n, TomlValue& out, std::string& path, SourcePos at, Ctx& ctx);

TomlValue convert_table(const toml::table& t, std::string& path, SourcePos at, Ctx& ctx) {
  TomlTable members;
  members.reserve(t.size());
  for (auto&& [key, node] : t) {
    const std::size_t mark = path.size();
    if (!path.empty()) path.push_back('.');
    path.append(key.str());
    TomlValue v;
    if (convert_node(node, v, path, ctx.pos.map(key.source().begin), ctx)) {
      members.push_back(TomlMember{std::string(key.str()), std::move(v)});
    }
    path.resize(mark);
  }
  return TomlValue::table(std::move(members), at);
}

bool convert_node(const toml::node& n, TomlValue& out, std::string& path, SourcePos at, Ctx& ctx) {
  switch (n.type()) {
    case toml::node_type::table:
      out = convert_table(*n.as_table(), path, at, ctx);
      return true;
    case toml::node_type::array: {
      TomlArray a;
      const toml::array& arr = *n.as_array();
      a.reserve(arr.size());
      for (std::size_t i = 0; i < arr.size(); ++i) {
        const std::size_t mark = path.size();
        path.push_back('[');
        append_uint(path, i);
        path.push_back(']');
        const toml::node& el = arr[i];
        TomlValue v;
        if (convert_node(el, v, path, ctx.pos.map(el.source().begin), ctx)) a.push_back(std::move(v));
        path.resize(mark);
      }
      out = TomlValue::array(std::move(a), at);
      return true;
    }
    case toml::node_type::string:
      out = TomlValue::string(std::string(n.as_string()->get()), at);
      return true;
    case toml::node_type::integer:
      out = TomlValue::integer(n.as_integer()->get(), at);
      return true;
    case toml::node_type::floating_point: {
      const double d = n.as_floating_point()->get();
      if (!std::isfinite(d)) {
        ctx.issues.push_back(TomlIssue{kRuleForbiddenType, at, path, "inf and nan are not allowed"});
        return false;
      }
      if (is_overflow_literal(n, ctx)) {
        ctx.issues.push_back(TomlIssue{kRuleForbiddenType, at, path, std::string(kOverflowText)});
        return false;
      }
      out = TomlValue::real(d, at);
      return true;
    }
    case toml::node_type::boolean:
      out = TomlValue::boolean(n.as_boolean()->get(), at);
      return true;
    case toml::node_type::date:
    case toml::node_type::time:
    case toml::node_type::date_time:
      ctx.issues.push_back(TomlIssue{kRuleForbiddenType, at, path, "date and time values are not allowed"});
      return false;
    default:
      ctx.issues.push_back(TomlIssue{kRuleTomlSyntax, at, path, "unknown value type"});
      return false;
  }
}

// Decimal magnitude of a real literal (digits, '.', exponent; underscores already removed by toml++): the n of
// |x| ~ 0.d * 10^n. Only its sign is used, to tell overflow from underflow.
long long decimal_magnitude(std::string_view lit) {
  std::size_t e = lit.find_first_of("eE");
  const std::string_view mant = lit.substr(0, e);
  long long exp10 = 0;
  if (e != std::string_view::npos) {
    std::size_t k = e + 1;
    bool neg = false;
    if (k < lit.size() && (lit[k] == '+' || lit[k] == '-')) neg = lit[k++] == '-';
    for (; k < lit.size() && lit[k] >= '0' && lit[k] <= '9'; ++k) {
      if (exp10 < 100000000) exp10 = exp10 * 10 + (lit[k] - '0');
    }
    if (neg) exp10 = -exp10;
  }
  long long int_digits = 0;  // digits before the point
  long long lead = -1;       // index of the first non-zero digit among all digits
  long long idx = 0;
  bool after_point = false;
  for (const char c : mant) {
    if (c == '.') {
      after_point = true;
      continue;
    }
    if (c < '0' || c > '9') continue;
    if (!after_point) ++int_digits;
    if (lead < 0 && c != '0') lead = idx;
    ++idx;
  }
  if (lead < 0) return -1000000000;  // zero mantissa
  return exp10 + int_digits - lead;
}

// The quoted literal of toml++'s float out-of-range message when it reports an overflow (decimal magnitude above
// zero); empty otherwise. toml++ 3.4.0 (parser.inl, float conversion) words integer overflow differently, and that
// stays CFG_TOML_SYNTAX (TV-SCN-012 #6).
std::string_view overflow_message_literal(std::string_view desc) {
  if (desc.find("is not representable in 64 bits") == std::string_view::npos) return {};
  const auto q1 = desc.find('\'');
  const auto q2 = q1 == std::string_view::npos ? q1 : desc.find('\'', q1 + 1);
  if (q2 == std::string_view::npos) return {};
  const std::string_view lit = desc.substr(q1 + 1, q2 - q1 - 1);
  return decimal_magnitude(lit) > 0 ? lit : std::string_view();
}

bool is_real_literal_char(char c) {
  return (c >= '0' && c <= '9') || c == 'e' || c == 'E' || c == '+' || c == '-' || c == '.' || c == '_';
}

// Start offset of the literal that ends at end (toml++ reports the out-of-range error at the byte after it), when
// the text there is the literal of the message (sign and underscores aside) and carries an exponent; kNoOffset
// otherwise.
std::size_t locate_overflow_literal(std::string_view text, std::size_t end, std::string_view message_literal) {
  if (end == kNoOffset || end > text.size()) return kNoOffset;
  std::size_t start = end;
  while (start > 0 && is_real_literal_char(text[start - 1])) --start;
  std::string_view lit = text.substr(start, end - start);
  if (!lit.empty() && (lit[0] == '+' || lit[0] == '-')) lit.remove_prefix(1);
  std::string digits;
  for (const char c : lit) {
    if (c != '_') digits.push_back(c);
  }
  if (digits != message_literal || lit.find_first_of("eE") == std::string_view::npos) return kNoOffset;
  return start;
}

// Sets every exponent digit of the literal at start to 0 ("1_0e+4_00" -> "1_0e+0_00"): the same length and line
// structure, valid TOML, and a finite value (toml++ reads at most 128 characters of a real, so the mantissa is
// below 1e128).
void zero_exponent(std::string& text, std::size_t start) {
  std::size_t k = start;
  while (k < text.size() && text[k] != 'e' && text[k] != 'E') ++k;
  for (++k; k < text.size() && is_real_literal_char(text[k]); ++k) {
    if (text[k] >= '0' && text[k] <= '9') text[k] = '0';
  }
}

TomlValue convert_root(const toml::table& t, const PosMap& pos, std::vector<TomlIssue>& issues, Overflow* overflow) {
  Ctx ctx{pos, issues, overflow};
  std::string path;
  return convert_table(t, path, SourcePos{}, ctx);
}

// SPEC-GAP: bound on the parse-and-patch rounds of parse_toml (CH10 10.1.5 asks for every message of S0): one parse
// per overflowing real would be quadratic in a file made of them. Past the bound, the literals found are reported
// without a key path and the rest of the file is not read.
constexpr std::size_t kMaxOverflowLiterals = 64;

}  // namespace

TomlValue from_toml(const toml::table& t, std::string_view source, std::vector<TomlIssue>& issues,
                    std::uint32_t line1_offset) {
  return convert_root(t, PosMap(source, line1_offset), issues, nullptr);
}

TomlParseResult parse_toml(std::string_view bytes) {
  TomlParseResult r;
  std::string_view body = bytes;
  std::uint32_t line1_offset = 0;
  if (body.size() >= 3 && static_cast<unsigned char>(body[0]) == 0xEF && static_cast<unsigned char>(body[1]) == 0xBB &&
      static_cast<unsigned char>(body[2]) == 0xBF) {
    r.issues.push_back(TomlIssue{kRuleBom, SourcePos{1, 1}, {}, "file starts with a UTF-8 byte order mark"});
    body.remove_prefix(3);  // the rest of the file is still checked, so S0 reports all its issues (CH10 10.1.5)
    line1_offset = 3;
  }
  // CH10 10.1.1: a real that does not fit binary64 (1e400) is CFG_FORBIDDEN_TYPE, whatever the parser does, and S0
  // reports every issue of the file at its key (CH10 10.1.5, 10.5.1). toml++ 3.4.0 stops at such a literal with a
  // parse error, so the literal is located, its exponent set to zero in a private copy, and the copy parsed again.
  // The conversion then reports each patched literal at its key or array element, with its path.
  const PosMap pos(body, line1_offset);
  std::string patched;
  Overflow overflow;
  std::vector<TomlIssue> found;
  while (true) {
    const std::string_view text = overflow.starts.empty() ? body : std::string_view(patched);
    try {
      const toml::table t = toml::parse(text);
      std::sort(overflow.starts.begin(), overflow.starts.end());
      overflow.reported.assign(overflow.starts.size(), false);
      r.root = convert_root(t, pos, found, &overflow);
      for (std::size_t k = 0; k < overflow.starts.size(); ++k) {
        if (!overflow.reported[k]) {
          found.push_back(TomlIssue{kRuleForbiddenType, pos.at(overflow.starts[k]), {}, std::string(kOverflowText)});
        }
      }
      break;
    } catch (const toml::parse_error& e) {
      const std::string_view desc = e.description();
      const std::string_view lit = overflow_message_literal(desc);
      const std::size_t start = lit.empty() ? kNoOffset : locate_overflow_literal(text, pos.offset(e.source().begin), lit);
      if (start != kNoOffset && overflow.starts.size() < kMaxOverflowLiterals) {
        if (overflow.starts.empty()) patched.assign(body);
        zero_exponent(patched, start);
        overflow.starts.push_back(start);
        continue;
      }
      // A real syntax error (or the bound): the patched literals so far have no tree, so they are reported at
      // their own position without a key path, then the error itself.
      for (const std::size_t s : overflow.starts) {
        found.push_back(TomlIssue{kRuleForbiddenType, pos.at(s), {}, std::string(kOverflowText)});
      }
      if (!lit.empty()) {
        const SourcePos where = start != kNoOffset ? pos.at(start) : pos.map(e.source().begin);
        found.push_back(TomlIssue{kRuleForbiddenType, where, {}, std::string(kOverflowText)});
      } else {
        // CH10 10.1.1: a nonzero real literal that rounds to zero (1e-400) is CFG_TOML_SYNTAX, as toml++ reports it.
        found.push_back(TomlIssue{kRuleTomlSyntax, pos.map(e.source().begin), {}, std::string(desc)});
      }
      r.root = TomlValue();
      break;
    }
  }
  std::stable_sort(found.begin(), found.end(), [](const TomlIssue& a, const TomlIssue& b) {
    return a.pos.line != b.pos.line ? a.pos.line < b.pos.line : a.pos.column < b.pos.column;
  });
  r.issues.insert(r.issues.end(), found.begin(), found.end());
  return r;
}

// ---------------------------------------------------------------------------------------------- J and text

Value to_json(const TomlValue& v) {
  switch (v.kind()) {
    case TomlKind::kInt: {
      std::string s;
      append_int(s, v.as_int());
      return Value::string(std::move(s));
    }
    case TomlKind::kFloat: {
      const double d = v.as_float();
      return Value::number(d == 0.0 ? 0.0 : d);
    }
    case TomlKind::kString:
      return Value::string(v.as_string());
    case TomlKind::kBool:
      return Value::boolean(v.as_bool());
    case TomlKind::kArray: {
      Array a;
      a.reserve(v.as_array().size());
      for (const TomlValue& e : v.as_array()) a.push_back(to_json(e));
      return Value::array(std::move(a));
    }
    case TomlKind::kTable: {
      Object o;
      o.reserve(v.as_table().size());
      for (const TomlMember& m : v.as_table()) o.push_back(Member{m.key, to_json(m.value)});
      return Value::object(std::move(o));
    }
  }
  return Value();
}

void append_toml_string(std::string& out, std::string_view s) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  out.push_back('"');
  for (const char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    switch (c) {
      case '"': out.append("\\\""); break;
      case '\\': out.append("\\\\"); break;
      case 0x08: out.append("\\b"); break;
      case 0x09: out.append("\\t"); break;
      case 0x0A: out.append("\\n"); break;
      case 0x0C: out.append("\\f"); break;
      case 0x0D: out.append("\\r"); break;
      default:
        if (c < 0x20 || c == 0x7F) {
          out.append("\\u00");
          out.push_back(kHex[c >> 4]);
          out.push_back(kHex[c & 0x0F]);
        } else {
          out.push_back(ch);
        }
    }
  }
  out.push_back('"');
}

void append_toml_key(std::string& out, std::string_view key) {
  bool bare = !key.empty();
  for (const char c : key) {
    bare &= (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
  }
  // SPEC-GAP: CH10 10.1.8 writes keys but does not say how a key with other characters is written; such keys are
  // unknown keys (CH10 10.1.1) and should not reach a resolved file, so a basic string is the smallest choice.
  if (bare) {
    out.append(key);
  } else {
    append_toml_string(out, key);
  }
}

namespace {

bool toml_value_text(std::string& out, const TomlValue& v) {
  switch (v.kind()) {
    case TomlKind::kInt:
      append_int(out, v.as_int());
      return true;
    case TomlKind::kFloat:
      return append_toml_float(out, v.as_float());
    case TomlKind::kString:
      append_toml_string(out, v.as_string());
      return true;
    case TomlKind::kBool:
      out.append(v.as_bool() ? "true" : "false");
      return true;
    case TomlKind::kArray: {
      out.push_back('[');
      bool first = true;
      for (const TomlValue& e : v.as_array()) {
        if (!first) out.append(", ");
        first = false;
        if (!toml_value_text(out, e)) return false;
      }
      out.push_back(']');
      return true;
    }
    case TomlKind::kTable: {
      const TomlTable& t = v.as_table();
      if (t.empty()) {
        out.append("{}");
        return true;
      }
      out.append("{ ");
      bool first = true;
      for (const TomlMember& m : t) {
        if (!first) out.append(", ");
        first = false;
        append_toml_key(out, m.key);
        out.append(" = ");
        if (!toml_value_text(out, m.value)) return false;
      }
      out.append(" }");
      return true;
    }
  }
  return true;
}

}  // namespace

bool append_toml_value(std::string& out, const TomlValue& v) {
  std::string text;
  if (!toml_value_text(text, v)) return false;
  out.append(text);
  return true;
}

}  // namespace sim::serial
