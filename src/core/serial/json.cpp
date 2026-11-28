// SPDX-License-Identifier: MIT
// src/core/serial/json.cpp (sim_serial). See json.hpp.
#include "core/serial/json.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <system_error>
#include <utility>

#include "core/serial/number.hpp"
#include "core/serial/utf8.hpp"

namespace sim::serial {

// ---------------------------------------------------------------------------------------------- value

Value Value::boolean(bool b) {
  Value v;
  v.v_ = b;
  return v;
}

Value Value::integer(std::int64_t i) {
  Value v;
  v.v_ = i;
  return v;
}

Value Value::number(double d) {
  Value v;
  v.v_ = d;
  return v;
}

Value Value::string(std::string s) {
  Value v;
  v.v_ = std::move(s);
  return v;
}

Value Value::array(Array a) {
  Value v;
  v.v_ = std::move(a);
  return v;
}

Value Value::object(Object o) {
  Value v;
  v.v_ = std::move(o);
  return v;
}

double Value::as_double() const {
  return is_int() ? static_cast<double>(as_int()) : as_float();
}

const Value* Value::find(std::string_view name) const {
  if (!is_object()) return nullptr;
  for (const Member& m : as_object()) {
    if (m.name == name) return &m.value;
  }
  return nullptr;
}

Value* Value::find(std::string_view name) {
  if (!is_object()) return nullptr;
  for (Member& m : as_object()) {
    if (m.name == name) return &m.value;
  }
  return nullptr;
}

Value& Value::set(std::string_view name, Value v) {
  Object& o = as_object();
  for (Member& m : o) {
    if (m.name == name) {
      m.value = std::move(v);
      return m.value;
    }
  }
  o.push_back(Member{std::string(name), std::move(v)});
  return o.back().value;
}

bool Value::erase(std::string_view name) {
  Object& o = as_object();
  for (auto it = o.begin(); it != o.end(); ++it) {
    if (it->name == name) {
      o.erase(it);
      return true;
    }
  }
  return false;
}

Value& Value::push_back(Value v) {
  Array& a = as_array();
  a.push_back(std::move(v));
  return a.back();
}

int compare_numbers(const Value& a, const Value& b) {
  if (a.is_int() && b.is_int()) {
    const auto x = a.as_int();
    const auto y = b.as_int();
    return x < y ? -1 : (x > y ? 1 : 0);
  }
  if (a.is_float() && b.is_float()) {
    const double x = a.as_float();
    const double y = b.as_float();
    return x < y ? -1 : (x > y ? 1 : (x == y ? 0 : 1));
  }
  // integer i against binary64 d, exactly
  const bool swapped = a.is_float();
  const std::int64_t i = swapped ? b.as_int() : a.as_int();
  const double d = swapped ? a.as_float() : b.as_float();
  if (std::isnan(d)) return 1;
  int c = 0;
  if (d >= 0x1p63) {
    c = -1;
  } else if (d < -0x1p63) {
    c = 1;
  } else {
    const double t = std::trunc(d);
    const auto ti = static_cast<std::int64_t>(t);  // exact: |t| < 2^63
    if (i != ti) {
      c = i < ti ? -1 : 1;
    } else {
      const double frac = d - t;
      c = frac > 0.0 ? -1 : (frac < 0.0 ? 1 : 0);
    }
  }
  return swapped ? -c : c;
}

bool json_equal(const Value& a, const Value& b) {
  if (a.is_number() && b.is_number()) return compare_numbers(a, b) == 0;
  if (a.kind() != b.kind()) return false;
  switch (a.kind()) {
    case Kind::kNull:
      return true;
    case Kind::kBool:
      return a.as_bool() == b.as_bool();
    case Kind::kString:
      return a.as_string() == b.as_string();
    case Kind::kArray: {
      const Array& x = a.as_array();
      const Array& y = b.as_array();
      if (x.size() != y.size()) return false;
      for (std::size_t i = 0; i < x.size(); ++i) {
        if (!json_equal(x[i], y[i])) return false;
      }
      return true;
    }
    case Kind::kObject: {
      const Object& x = a.as_object();
      const Object& y = b.as_object();
      if (x.size() != y.size()) return false;
      for (const Member& m : x) {
        const Value* other = b.find(m.name);
        if (other == nullptr || !json_equal(m.value, *other)) return false;
      }
      return true;
    }
    default:
      return false;
  }
}

// ---------------------------------------------------------------------------------------------- reader

namespace {

class Parser {
 public:
  explicit Parser(std::string_view s) : s_(s) {}

  JsonParseResult run() {
    JsonParseResult r;
    if (s_.size() >= 3 && static_cast<unsigned char>(s_[0]) == 0xEF && static_cast<unsigned char>(s_[1]) == 0xBB &&
        static_cast<unsigned char>(s_[2]) == 0xBF) {
      // SPEC-GAP: RFC 8259 sec. 8.1 lets a parser ignore a BOM; CH12 12.2.3 writes none, so one is refused here.
      fail("byte order mark");
    } else {
      skip_ws();
      if (value(r.value, 0)) {
        skip_ws();
        if (i_ != s_.size()) fail("text after the value");
      }
    }
    r.ok = !failed_;
    if (failed_) {
      r.error = err_;
      r.value = Value();
    }
    return r;
  }

 private:
  bool fail(std::string_view msg) {
    if (failed_) return false;
    failed_ = true;
    err_.offset = i_;
    std::uint32_t line = 1;
    std::size_t line_start = 0;
    for (std::size_t k = 0; k < i_ && k < s_.size(); ++k) {
      if (s_[k] == '\n') {
        ++line;
        line_start = k + 1;
      }
    }
    err_.line = line;
    err_.column = static_cast<std::uint32_t>(i_ - line_start + 1);
    err_.message = std::string(msg);
    return false;
  }

  void skip_ws() {
    while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) ++i_;
  }

  bool literal(std::string_view word) {
    if (s_.substr(i_, word.size()) != word) return fail("invalid literal");
    i_ += word.size();
    return true;
  }

  // depth: number of containers around this value.
  bool value(Value& out, int depth) {
    if (i_ >= s_.size()) return fail("unexpected end of text");
    if (depth >= kJsonMaxDepth && (s_[i_] == '{' || s_[i_] == '[')) return fail("nesting too deep");
    switch (s_[i_]) {
      case '{':
        return object(out, depth);
      case '[':
        return array(out, depth);
      case '"': {
        std::string s;
        if (!string(s)) return false;
        out = Value::string(std::move(s));
        return true;
      }
      case 't':
        if (!literal("true")) return false;
        out = Value::boolean(true);
        return true;
      case 'f':
        if (!literal("false")) return false;
        out = Value::boolean(false);
        return true;
      case 'n':
        if (!literal("null")) return false;
        out = Value::null();
        return true;
      default:
        return number(out);
    }
  }

  bool object(Value& out, int depth) {
    ++i_;  // '{'
    Object o;
    skip_ws();
    if (i_ < s_.size() && s_[i_] == '}') {
      ++i_;
      out = Value::object(std::move(o));
      return true;
    }
    while (true) {
      skip_ws();
      if (i_ >= s_.size() || s_[i_] != '"') return fail("expected a member name");
      const std::size_t name_at = i_;
      std::string name;
      if (!string(name)) return false;
      for (const Member& m : o) {
        if (m.name == name) {
          i_ = name_at;
          return fail("duplicate member name");
        }
      }
      skip_ws();
      if (i_ >= s_.size() || s_[i_] != ':') return fail("expected ':'");
      ++i_;
      skip_ws();
      Value v;
      if (!value(v, depth + 1)) return false;
      o.push_back(Member{std::move(name), std::move(v)});
      skip_ws();
      if (i_ >= s_.size()) return fail("unexpected end of text");
      if (s_[i_] == ',') {
        ++i_;
        continue;
      }
      if (s_[i_] == '}') {
        ++i_;
        break;
      }
      return fail("expected ',' or '}'");
    }
    out = Value::object(std::move(o));
    return true;
  }

  bool array(Value& out, int depth) {
    ++i_;  // '['
    Array a;
    skip_ws();
    if (i_ < s_.size() && s_[i_] == ']') {
      ++i_;
      out = Value::array(std::move(a));
      return true;
    }
    while (true) {
      skip_ws();
      Value v;
      if (!value(v, depth + 1)) return false;
      a.push_back(std::move(v));
      skip_ws();
      if (i_ >= s_.size()) return fail("unexpected end of text");
      if (s_[i_] == ',') {
        ++i_;
        continue;
      }
      if (s_[i_] == ']') {
        ++i_;
        break;
      }
      return fail("expected ',' or ']'");
    }
    out = Value::array(std::move(a));
    return true;
  }

  bool hex4(std::uint32_t& u) {
    if (s_.size() - i_ < 4) return fail("truncated \\u escape");
    u = 0;
    for (int k = 0; k < 4; ++k) {
      const char c = s_[i_ + static_cast<std::size_t>(k)];
      std::uint32_t d = 0;
      if (c >= '0' && c <= '9') {
        d = static_cast<std::uint32_t>(c - '0');
      } else if (c >= 'a' && c <= 'f') {
        d = static_cast<std::uint32_t>(c - 'a' + 10);
      } else if (c >= 'A' && c <= 'F') {
        d = static_cast<std::uint32_t>(c - 'A' + 10);
      } else {
        return fail("invalid \\u escape");
      }
      u = (u << 4) | d;
    }
    i_ += 4;
    return true;
  }

  bool string(std::string& out) {
    ++i_;  // '"'
    while (true) {
      if (i_ >= s_.size()) return fail("unterminated string");
      const auto c = static_cast<unsigned char>(s_[i_]);
      if (c == '"') {
        ++i_;
        return true;
      }
      if (c < 0x20) return fail("control character in string");
      if (c == '\\') {
        ++i_;
        if (i_ >= s_.size()) return fail("unterminated string");
        const char e = s_[i_++];
        switch (e) {
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '/': out.push_back('/'); break;
          case 'b': out.push_back('\b'); break;
          case 'f': out.push_back('\f'); break;
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          case 'u': {
            std::uint32_t u = 0;
            if (!hex4(u)) return false;
            if (u >= 0xDC00 && u <= 0xDFFF) return fail("unpaired surrogate escape");
            if (u >= 0xD800 && u <= 0xDBFF) {
              if (s_.size() - i_ < 2 || s_[i_] != '\\' || s_[i_ + 1] != 'u') return fail("unpaired surrogate escape");
              i_ += 2;
              std::uint32_t lo = 0;
              if (!hex4(lo)) return false;
              if (lo < 0xDC00 || lo > 0xDFFF) return fail("unpaired surrogate escape");
              u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
            }
            utf8::append(out, static_cast<char32_t>(u));
            break;
          }
          default:
            --i_;
            return fail("invalid escape");
        }
        continue;
      }
      if (c < 0x80) {
        out.push_back(static_cast<char>(c));
        ++i_;
        continue;
      }
      const std::size_t start = i_;
      char32_t cp = 0;
      if (!utf8::decode(s_, i_, cp)) return fail("invalid UTF-8");
      out.append(s_.data() + start, i_ - start);
    }
  }

  bool number(Value& out) {
    const std::size_t start = i_;
    if (i_ < s_.size() && s_[i_] == '-') ++i_;
    if (i_ >= s_.size()) return fail("invalid number");
    if (s_[i_] == '0') {
      ++i_;
    } else if (s_[i_] >= '1' && s_[i_] <= '9') {
      while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
    } else {
      i_ = start;
      return fail("invalid value");
    }
    bool integral = true;
    if (i_ < s_.size() && s_[i_] == '.') {
      integral = false;
      ++i_;
      if (i_ >= s_.size() || s_[i_] < '0' || s_[i_] > '9') return fail("invalid number");
      while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
    }
    if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
      integral = false;
      ++i_;
      if (i_ < s_.size() && (s_[i_] == '+' || s_[i_] == '-')) ++i_;
      if (i_ >= s_.size() || s_[i_] < '0' || s_[i_] > '9') return fail("invalid number");
      while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
    }
    const char* first = s_.data() + start;
    const char* last = s_.data() + i_;
    if (integral) {
      std::int64_t v = 0;
      const auto r = std::from_chars(first, last, v);
      // SPEC-GAP: CH12 12.2.3 writes integers as numbers only below 2^53, so a longer integer literal is taken
      // as a binary64 (for example the exact-integer text of EQ-12-001 for large binary64 values).
      if (r.ec == std::errc{} && r.ptr == last && v > -kJsonIntLimit && v < kJsonIntLimit) {
        out = Value::integer(v);
        return true;
      }
    }
    double d = 0.0;
    const auto r = std::from_chars(first, last, d);
    if (r.ec == std::errc::result_out_of_range) {
      i_ = start;
      // SPEC-GAP: the spec does not say how to read a number outside the binary64 range; it is refused.
      return fail("number outside the binary64 range");
    }
    if (r.ec != std::errc{} || r.ptr != last) {
      i_ = start;
      return fail("invalid number");
    }
    out = Value::number(d);
    return true;
  }

  std::string_view s_;
  std::size_t i_ = 0;
  bool failed_ = false;
  JsonParseError err_;
};

}  // namespace

JsonParseResult parse_json(std::string_view text) { return Parser(text).run(); }

// ---------------------------------------------------------------------------------------------- writer

void append_json_string(std::string& out, std::string_view s) {
  static constexpr char kHex[] = "0123456789abcdef";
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
        if (c < 0x20) {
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

void append_pointer_token(std::string& out, std::string_view token) {
  for (const char c : token) {
    if (c == '~') {
      out.append("~0");
    } else if (c == '/') {
      out.append("~1");
    } else {
      out.push_back(c);
    }
  }
}

namespace {

class PrettyWriter {
 public:
  explicit PrettyWriter(std::string& out) : out_(out) {}

  bool write(const Value& v, int indent) {
    switch (v.kind()) {
      case Kind::kNull:
        out_.append("null");
        return true;
      case Kind::kBool:
        out_.append(v.as_bool() ? "true" : "false");
        return true;
      case Kind::kInt: {
        const auto i = v.as_int();
        if (i <= -kJsonIntLimit || i >= kJsonIntLimit) return fail(WriteError::kIntRange);
        append_int(out_, i);
        return true;
      }
      case Kind::kFloat:
        if (!append_txt(out_, v.as_float())) return fail(WriteError::kNonFinite);
        return true;
      case Kind::kString:
        if (!utf8::valid(v.as_string())) return fail(WriteError::kInvalidUtf8);
        append_json_string(out_, v.as_string());
        return true;
      case Kind::kArray: {
        const Array& a = v.as_array();
        if (a.empty()) {
          out_.append("[]");
          return true;
        }
        out_.append("[\n");
        for (std::size_t k = 0; k < a.size(); ++k) {
          spaces(indent + 1);
          const std::size_t mark = path_.size();
          path_.push_back('/');
          append_int(path_, static_cast<std::int64_t>(k));
          if (!write(a[k], indent + 1)) return false;
          path_.resize(mark);
          if (k + 1 < a.size()) out_.push_back(',');
          out_.push_back('\n');
        }
        spaces(indent);
        out_.push_back(']');
        return true;
      }
      case Kind::kObject: {
        const Object& o = v.as_object();
        if (o.empty()) {
          out_.append("{}");
          return true;
        }
        out_.append("{\n");
        for (std::size_t k = 0; k < o.size(); ++k) {
          spaces(indent + 1);
          const std::size_t mark = path_.size();
          path_.push_back('/');
          append_pointer_token(path_, o[k].name);
          if (!utf8::valid(o[k].name)) return fail(WriteError::kInvalidUtf8);
          for (std::size_t j = 0; j < k; ++j) {
            if (o[j].name == o[k].name) return fail(WriteError::kDuplicateName);
          }
          append_json_string(out_, o[k].name);
          out_.append(": ");
          if (!write(o[k].value, indent + 1)) return false;
          path_.resize(mark);
          if (k + 1 < o.size()) out_.push_back(',');
          out_.push_back('\n');
        }
        spaces(indent);
        out_.push_back('}');
        return true;
      }
    }
    return true;
  }

  WriteResult result() const { return {error_, error_ == WriteError::kNone ? std::string() : path_}; }

 private:
  bool fail(WriteError e) {
    error_ = e;
    return false;
  }
  void spaces(int indent) { out_.append(static_cast<std::size_t>(indent) * 2, ' '); }

  std::string& out_;
  std::string path_;
  WriteError error_ = WriteError::kNone;
};

}  // namespace

WriteResult write_json(const Value& v, std::string& out) {
  std::string text;
  PrettyWriter w(text);
  if (!w.write(v, 0)) return w.result();
  text.push_back('\n');
  out.append(text);
  return {};
}

void sort_members(Object& o) {
  std::stable_sort(o.begin(), o.end(),
                   [](const Member& a, const Member& b) { return utf8::compare_utf16(a.name, b.name) < 0; });
}

void sort_members_deep(Value& v) {
  if (v.is_object()) {
    Object& o = v.as_object();
    sort_members(o);
    for (Member& m : o) sort_members_deep(m.value);
  } else if (v.is_array()) {
    for (Value& e : v.as_array()) sort_members_deep(e);
  }
}

namespace {

bool path_matches(std::string_view path, std::span<const std::string_view> patterns) {
  for (const std::string_view p : patterns) {
    if (p == path) return true;
    if (p.size() >= 2 && p.substr(p.size() - 2) == ".*") {
      const std::string_view prefix = p.substr(0, p.size() - 1);  // keeps the '.'
      if (path.size() > prefix.size() && path.substr(0, prefix.size()) == prefix) return true;
    }
  }
  return false;
}

// CH12 12.7.3 prune: objects made empty by the removal are deleted from the inside out; an object that was empty
// before pruning (an empty inline-table value) is kept, so that "x = {}" and an absent x hash differently; array
// elements whose members were all removed are kept (as {}) so that element positions do not move.
void prune_rec(Value& v, std::string& path, std::span<const std::string_view> patterns) {
  if (v.is_array()) {
    for (Value& e : v.as_array()) prune_rec(e, path, patterns);
    return;
  }
  if (!v.is_object()) return;
  Object& o = v.as_object();
  for (std::size_t k = 0; k < o.size();) {
    const std::size_t mark = path.size();
    if (!path.empty()) path.push_back('.');
    path.append(o[k].name);
    bool drop = path_matches(path, patterns);
    if (!drop) {
      Value& child = o[k].value;
      const bool was_nonempty_object = child.is_object() && !child.as_object().empty();
      prune_rec(child, path, patterns);
      drop = was_nonempty_object && child.as_object().empty();
    }
    path.resize(mark);
    if (drop) {
      o.erase(o.begin() + static_cast<std::ptrdiff_t>(k));
    } else {
      ++k;
    }
  }
}

}  // namespace

void prune_paths(Value& v, std::span<const std::string_view> patterns) {
  std::string path;
  prune_rec(v, path, patterns);
}

}  // namespace sim::serial
