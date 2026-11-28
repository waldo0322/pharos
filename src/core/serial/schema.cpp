// SPDX-License-Identifier: MIT
// src/core/serial/schema.cpp (sim_serial). See schema.hpp.
#include "core/serial/schema.hpp"

#include <cmath>
#include <cstdint>
#include <map>
#include <regex>
#include <utility>
#include <vector>

#include "core/serial/utf8.hpp"

namespace sim::serial {

namespace {

enum TypeBit : std::uint8_t {
  kTNull = 1, kTBoolean = 2, kTObject = 4, kTArray = 8, kTNumber = 16, kTString = 32, kTInteger = 64
};

bool is_alnum(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }

std::uint8_t instance_types(const Value& v) {
  switch (v.kind()) {
    case Kind::kNull: return kTNull;
    case Kind::kBool: return kTBoolean;
    case Kind::kInt: return kTNumber | kTInteger;
    case Kind::kFloat: {
      // jsonschema 4.23 (draft 6 and later): a binary64 with an integral value is an "integer"
      const double d = v.as_float();
      return static_cast<std::uint8_t>(kTNumber | (std::isfinite(d) && d == std::trunc(d) ? kTInteger : 0));
    }
    case Kind::kString: return kTString;
    case Kind::kArray: return kTArray;
    case Kind::kObject: return kTObject;
  }
  return 0;
}

std::string escaped(std::string_view token) {
  std::string s;
  append_pointer_token(s, token);
  return s;
}

}  // namespace

std::optional<std::string> check_pattern_subset(std::string_view p) {
  // Whether items can match the empty string, per open group ([0]: the whole pattern). A group that can, repeated
  // by *, +, {m} or {m,n}, is outside the subset: MSVC std::regex and Python re disagree on it (^(|a){2,5}b$ does
  // not match "ab" in std::regex and does in re). ? on such a group is fine.
  struct Group {
    bool any_alternative_nullable = false;  // a finished alternative of the group can match ""
    bool prefix_nullable = true;            // the items of the current alternative before the last one can
    bool last_nullable = true;              // the last item can (true while there is none)
  };
  std::vector<Group> groups(1);
  bool atom = false;           // a quantifiable item precedes
  bool quantified = false;     // and it already carries a quantifier
  bool last_is_group = false;  // and it is a group
  const auto item = [&](bool nullable, bool is_group) {
    Group& g = groups.back();
    g.prefix_nullable = g.prefix_nullable && g.last_nullable;
    g.last_nullable = nullable;
    last_is_group = is_group;
  };
  const auto end_alternative = [&] {
    Group& g = groups.back();
    g.any_alternative_nullable = g.any_alternative_nullable || (g.prefix_nullable && g.last_nullable);
    g.prefix_nullable = true;
    g.last_nullable = true;
  };
  const auto repeats_nullable_group = [&] { return last_is_group && groups.back().last_nullable; };
  constexpr std::string_view kNullableGroup = "quantified group can match the empty string";
  for (std::size_t i = 0; i < p.size(); ++i) {
    const char c = p[i];
    const auto uc = static_cast<unsigned char>(c);
    if (uc < 0x20 || uc > 0x7E) return std::string("character outside printable ASCII");
    switch (c) {
      case '^':
      case '$':
        atom = false;
        item(true, false);
        break;
      case '\\': {
        if (i + 1 >= p.size()) return std::string("trailing backslash");
        const char e = p[++i];
        if (is_alnum(e)) return "escape \\" + std::string(1, e) + " is outside the subset";
        atom = true;
        quantified = false;
        item(false, false);
        break;
      }
      case '[': {
        std::size_t j = i + 1;
        if (j < p.size() && p[j] == '^') return std::string("negated character set");
        bool any = false;
        while (j < p.size() && p[j] != ']') {
          if (p[j] == '\\') {
            if (j + 1 >= p.size()) return std::string("trailing backslash");
            if (is_alnum(p[j + 1])) return "escape \\" + std::string(1, p[j + 1]) + " is outside the subset";
            j += 2;
          } else if (p[j] == '[') {
            return std::string("'[' inside a character set");
          } else {
            const auto u = static_cast<unsigned char>(p[j]);
            if (u < 0x20 || u > 0x7E) return std::string("character outside printable ASCII");
            ++j;
          }
          any = true;
        }
        if (j >= p.size()) return std::string("unterminated character set");
        if (!any) return std::string("empty character set");
        i = j;
        atom = true;
        quantified = false;
        item(false, false);
        break;
      }
      case '(':
        if (i + 1 < p.size() && p[i + 1] == '?') return std::string("group modifier (?");
        groups.emplace_back();
        atom = false;
        break;
      case ')': {
        if (groups.size() == 1) return std::string("unbalanced ')'");
        end_alternative();
        const bool nullable = groups.back().any_alternative_nullable;
        groups.pop_back();
        item(nullable, true);
        atom = true;
        quantified = false;
        break;
      }
      case '|':
        atom = false;
        end_alternative();
        break;
      case '?':
      case '*':
      case '+':
        if (!atom || quantified) return "quantifier '" + std::string(1, c) + "' without a single item before it";
        if (c != '?' && repeats_nullable_group()) return std::string(kNullableGroup);
        quantified = true;
        if (c != '+') groups.back().last_nullable = true;
        break;
      case '{': {
        if (!atom || quantified) return std::string("quantifier '{' without a single item before it");
        if (repeats_nullable_group()) return std::string(kNullableGroup);
        std::size_t j = i + 1;
        long long m = -1;
        long long n = -1;
        for (; j < p.size() && p[j] >= '0' && p[j] <= '9'; ++j) m = (m < 0 ? 0 : m) * 10 + (p[j] - '0');
        if (m < 0) return std::string("'{' without a count");
        if (j < p.size() && p[j] == ',') {
          ++j;
          for (; j < p.size() && p[j] >= '0' && p[j] <= '9'; ++j) n = (n < 0 ? 0 : n) * 10 + (p[j] - '0');
          if (n < 0) return std::string("{m,} is outside the subset");
          if (n < m) return std::string("{m,n} with n < m");
        }
        if (j >= p.size() || p[j] != '}') return std::string("unterminated '{'");
        i = j;
        quantified = true;
        if (m == 0) groups.back().last_nullable = true;
        break;
      }
      case '.':
        return std::string("'.' is outside the subset");
      case ']':
      case '}':
        return "unbalanced '" + std::string(1, c) + "'";
      default:
        atom = true;
        quantified = false;
        item(false, false);
    }
  }
  if (groups.size() != 1) return std::string("unbalanced '('");
  return std::nullopt;
}

struct JsonSchema::Impl {
  struct Node {
    std::string pointer;
    bool is_bool = false;
    bool bool_value = true;
    std::uint8_t types = 0;  // 0: no type keyword
    int ref = -1;
    std::string ref_target;
    bool has_const = false;
    Value const_value;
    bool has_enum = false;
    std::vector<Value> enum_values;
    bool has_pattern = false;
    std::regex pattern;
    long long min_length = -1;
    bool has_minimum = false;
    Value minimum;
    bool has_maximum = false;
    Value maximum;
    std::vector<std::string> required;
    std::vector<std::pair<std::string, int>> properties;
    int additional = -1;
    int property_names = -1;
    int items = -1;
    long long min_items = -1;
    long long max_items = -1;
    bool unique_items = false;
    std::vector<int> one_of;
  };
  std::vector<Node> nodes;
  std::map<std::string, int, std::less<>> by_pointer;
};

namespace {

using Node = JsonSchema::Impl::Node;

class Compiler {
 public:
  Compiler(JsonSchema::Impl& impl, SchemaFailure* err) : impl_(impl), err_(err) {}

  int compile(const Value& s, const std::string& ptr) {
    const int index = static_cast<int>(impl_.nodes.size());
    impl_.nodes.emplace_back();
    impl_.nodes[static_cast<std::size_t>(index)].pointer = ptr;
    impl_.by_pointer.emplace(ptr, index);
    if (s.is_bool()) {
      node(index).is_bool = true;
      node(index).bool_value = s.as_bool();
      return index;
    }
    if (!s.is_object()) return fail(ptr, "a schema must be an object or a boolean");
    for (const Member& m : s.as_object()) {
      const std::string kp = ptr + "/" + escaped(m.name);
      const Value& v = m.value;
      const std::string& k = m.name;
      if (k == "$schema" || k == "$id" || k == "title" || k == "description") {
        if (!v.is_string()) return fail(kp, "must be a string");
      } else if (k == "$defs") {
        if (!v.is_object()) return fail(kp, "must be an object");
        for (const Member& d : v.as_object()) {
          if (compile(d.value, kp + "/" + escaped(d.name)) < 0) return -1;
        }
      } else if (k == "$ref") {
        static constexpr std::string_view kPrefix = "#/$defs/";
        if (!v.is_string() || v.as_string().compare(0, kPrefix.size(), kPrefix) != 0 ||
            v.as_string().size() == kPrefix.size() || v.as_string().find('/', kPrefix.size()) != std::string::npos) {
          return fail(kp, "only \"#/$defs/<name>\" references are supported");
        }
        node(index).ref_target = v.as_string().substr(1);
      } else if (k == "type") {
        std::uint8_t bits = 0;
        if (v.is_string()) {
          if (!type_bit(v.as_string(), bits)) return fail(kp, "unknown type name");
        } else if (v.is_array() && !v.as_array().empty()) {
          for (const Value& t : v.as_array()) {
            if (!t.is_string() || !type_bit(t.as_string(), bits)) return fail(kp, "unknown type name");
          }
        } else {
          return fail(kp, "must be a type name or an array of type names");
        }
        node(index).types = bits;
      } else if (k == "properties") {
        if (!v.is_object()) return fail(kp, "must be an object");
        for (const Member& p : v.as_object()) {
          const int child = compile(p.value, kp + "/" + escaped(p.name));
          if (child < 0) return -1;
          node(index).properties.emplace_back(p.name, child);
        }
      } else if (k == "required") {
        if (!v.is_array()) return fail(kp, "must be an array of strings");
        for (const Value& r : v.as_array()) {
          if (!r.is_string()) return fail(kp, "must be an array of strings");
          node(index).required.push_back(r.as_string());
        }
      } else if (k == "additionalProperties" || k == "propertyNames" || k == "items") {
        const int child = compile(v, kp);
        if (child < 0) return -1;
        if (k == "additionalProperties") node(index).additional = child;
        if (k == "propertyNames") node(index).property_names = child;
        if (k == "items") node(index).items = child;
      } else if (k == "const") {
        node(index).has_const = true;
        node(index).const_value = v;
      } else if (k == "enum") {
        if (!v.is_array()) return fail(kp, "must be an array");
        node(index).has_enum = true;
        node(index).enum_values = v.as_array();
      } else if (k == "pattern") {
        if (!v.is_string()) return fail(kp, "must be a string");
        if (const auto why = check_pattern_subset(v.as_string())) return fail(kp, *why);
        try {
          node(index).pattern = std::regex(v.as_string(), std::regex::ECMAScript);
        } catch (const std::regex_error&) {
          return fail(kp, "not a valid regular expression");
        }
        node(index).has_pattern = true;
      } else if (k == "minItems" || k == "maxItems" || k == "minLength") {
        long long n = -1;
        if (v.is_int() && v.as_int() >= 0) {
          n = v.as_int();
        } else if (v.is_float() && v.as_float() >= 0.0 && v.as_float() == std::trunc(v.as_float()) &&
                   v.as_float() < 0x1p62) {
          n = static_cast<long long>(v.as_float());
        } else {
          return fail(kp, "must be a non-negative integer");
        }
        if (k == "minItems") node(index).min_items = n;
        if (k == "maxItems") node(index).max_items = n;
        if (k == "minLength") node(index).min_length = n;
      } else if (k == "uniqueItems") {
        if (!v.is_bool()) return fail(kp, "must be a boolean");
        node(index).unique_items = v.as_bool();
      } else if (k == "minimum" || k == "maximum") {
        if (!v.is_number()) return fail(kp, "must be a number");
        if (k == "minimum") {
          node(index).has_minimum = true;
          node(index).minimum = v;
        } else {
          node(index).has_maximum = true;
          node(index).maximum = v;
        }
      } else if (k == "oneOf") {
        if (!v.is_array() || v.as_array().empty()) return fail(kp, "must be a non-empty array of schemas");
        for (std::size_t i = 0; i < v.as_array().size(); ++i) {
          const int child = compile(v.as_array()[i], kp + "/" + std::to_string(i));
          if (child < 0) return -1;
          node(index).one_of.push_back(child);
        }
      } else {
        return fail(kp, "keyword outside the CH02 2.8.7 subset");
      }
    }
    return index;
  }

  bool resolve_refs() {
    for (Node& n : impl_.nodes) {
      if (n.ref_target.empty()) continue;
      const auto it = impl_.by_pointer.find(n.ref_target);
      if (it == impl_.by_pointer.end()) {
        fail(n.pointer + "/$ref", "reference to a missing $defs member");
        return false;
      }
      n.ref = it->second;
    }
    return true;
  }

  // $ref and oneOf apply a schema to the same instance; every other applicator goes down into it. A cycle along
  // these edges would never descend and would recurse without end in validate, so it stops the compile. The
  // failure names the edge that closes the cycle (<pointer>/$ref or <pointer>/oneOf/<i>).
  bool refuse_cycles() {
    const std::size_t count = impl_.nodes.size();
    std::vector<std::uint8_t> state(count, 0);  // 0 unvisited, 1 on the search path, 2 done
    struct Frame {
      int node;
      std::size_t edge;
    };
    std::vector<Frame> path;
    const auto edges = [&](int k) {
      const Node& x = node(k);
      return x.one_of.size() + (x.ref >= 0 ? 1u : 0u);
    };
    for (std::size_t root = 0; root < count; ++root) {
      if (state[root] != 0) continue;
      state[root] = 1;
      path.push_back(Frame{static_cast<int>(root), 0});
      while (!path.empty()) {
        const int k = path.back().node;
        if (path.back().edge == edges(k)) {
          state[static_cast<std::size_t>(k)] = 2;
          path.pop_back();
          continue;
        }
        const std::size_t e = path.back().edge++;
        const Node& x = node(k);
        const bool via_ref = x.ref >= 0 && e == 0;
        const std::size_t branch = x.ref >= 0 ? e - 1 : e;
        const int target = via_ref ? x.ref : x.one_of[branch];
        const auto t = static_cast<std::size_t>(target);
        if (state[t] == 1) {
          fail(x.pointer + (via_ref ? std::string("/$ref") : "/oneOf/" + std::to_string(branch)),
               "reference cycle that never descends into the instance");
          return false;
        }
        if (state[t] == 0) {
          state[t] = 1;
          path.push_back(Frame{target, 0});
        }
      }
    }
    return true;
  }

 private:
  Node& node(int i) { return impl_.nodes[static_cast<std::size_t>(i)]; }

  static bool type_bit(const std::string& name, std::uint8_t& bits) {
    static constexpr std::pair<std::string_view, std::uint8_t> kNames[] = {
        {"null", kTNull},     {"boolean", kTBoolean}, {"object", kTObject}, {"array", kTArray},
        {"number", kTNumber}, {"string", kTString},   {"integer", kTInteger}};
    for (const auto& [n, b] : kNames) {
      if (name == n) {
        bits = static_cast<std::uint8_t>(bits | b);
        return true;
      }
    }
    return false;
  }

  int fail(const std::string& ptr, std::string_view why) {
    if (err_ != nullptr) *err_ = SchemaFailure{{}, ptr, std::string(why)};
    return -1;
  }

  JsonSchema::Impl& impl_;
  SchemaFailure* err_;
};

// The first failure is the one of CH02 2.8.7: instances in written order (members in instance order,
// items by index), each instance's own keywords before its children. All schema nodes that apply to one instance
// (a node and its $ref chain, the target first; for a member or an item, the matching child of each of them) are
// collected, their own keywords checked node by node, and then the children are visited. A propertyNames failure
// is reported at the member it names.
class Evaluator {
 public:
  explicit Evaluator(const JsonSchema::Impl& impl) : impl_(impl) {}

  bool eval(int ni, const Value& v, std::string& ip, SchemaFailure* f) const {
    std::vector<int> nodes;
    add_with_refs(ni, nodes);
    return eval_all(nodes, v, ip, f);
  }

 private:
  const Node& node(int i) const { return impl_.nodes[static_cast<std::size_t>(i)]; }

  // Appends ni preceded by its $ref chain, the last target first (the compile refused cycles).
  void add_with_refs(int ni, std::vector<int>& nodes) const {
    const std::size_t at = nodes.size();
    for (int k = ni; k >= 0; k = node(k).ref) {
      nodes.insert(nodes.begin() + static_cast<std::ptrdiff_t>(at), k);
    }
  }

  bool eval_all(const std::vector<int>& nodes, const Value& v, std::string& ip, SchemaFailure* f) const {
    for (const int k : nodes) {
      if (!own(node(k), v, ip, f)) return false;
    }
    if (v.is_object()) {
      std::vector<int> sub;
      for (const Member& m : v.as_object()) {
        sub.clear();
        for (const int k : nodes) {
          const Node& n = node(k);
          int child = -1;
          for (const auto& [name, idx] : n.properties) {
            if (name == m.name) {
              child = idx;
              break;
            }
          }
          if (child < 0) child = n.additional;
          if (child >= 0) add_with_refs(child, sub);
        }
        if (sub.empty()) continue;
        const std::size_t mark = ip.size();
        ip.push_back('/');
        append_pointer_token(ip, m.name);
        if (!eval_all(sub, m.value, ip, f)) return false;
        ip.resize(mark);
      }
    }
    if (v.is_array()) {
      std::vector<int> sub;
      for (const int k : nodes) {
        if (node(k).items >= 0) add_with_refs(node(k).items, sub);
      }
      if (!sub.empty()) {
        const Array& a = v.as_array();
        for (std::size_t i = 0; i < a.size(); ++i) {
          const std::size_t mark = ip.size();
          ip.push_back('/');
          ip.append(std::to_string(i));
          if (!eval_all(sub, a[i], ip, f)) return false;
          ip.resize(mark);
        }
      }
    }
    return true;
  }

  // The keywords of one node that judge the instance itself: everything but properties, additionalProperties and
  // items, which apply to the children.
  bool own(const Node& n, const Value& v, std::string& ip, SchemaFailure* f) const {
    if (n.is_bool) return n.bool_value || fail(f, ip, n.pointer, "false schema");
    if (n.types != 0 && (instance_types(v) & n.types) == 0) return fail(f, ip, n.pointer + "/type", "wrong type");
    if (n.has_const && !json_equal(v, n.const_value)) return fail(f, ip, n.pointer + "/const", "not the constant");
    if (n.has_enum) {
      bool found = false;
      for (const Value& e : n.enum_values) found = found || json_equal(v, e);
      if (!found) return fail(f, ip, n.pointer + "/enum", "not an enumerated value");
    }
    if (v.is_string()) {
      const std::string& s = v.as_string();
      if (n.has_pattern && !pattern_match(n, s)) return fail(f, ip, n.pointer + "/pattern", "pattern not matched");
      if (n.min_length >= 0 && utf8::code_points(s) < static_cast<std::size_t>(n.min_length)) {
        return fail(f, ip, n.pointer + "/minLength", "string too short");
      }
    }
    if (v.is_number()) {
      if (n.has_minimum && compare_numbers(v, n.minimum) < 0) return fail(f, ip, n.pointer + "/minimum", "below minimum");
      if (n.has_maximum && compare_numbers(v, n.maximum) > 0) return fail(f, ip, n.pointer + "/maximum", "above maximum");
    }
    if (v.is_object()) {
      for (const std::string& r : n.required) {
        if (v.find(r) == nullptr) return fail(f, ip, n.pointer + "/required", "missing member " + r);
      }
      if (n.property_names >= 0) {
        for (const Member& m : v.as_object()) {
          const std::size_t mark = ip.size();
          ip.push_back('/');
          append_pointer_token(ip, m.name);
          if (!eval(n.property_names, Value::string(m.name), ip, f)) return false;
          ip.resize(mark);
        }
      }
    }
    if (v.is_array()) {
      const Array& a = v.as_array();
      if (n.min_items >= 0 && a.size() < static_cast<std::size_t>(n.min_items)) {
        return fail(f, ip, n.pointer + "/minItems", "too few items");
      }
      if (n.max_items >= 0 && a.size() > static_cast<std::size_t>(n.max_items)) {
        return fail(f, ip, n.pointer + "/maxItems", "too many items");
      }
      if (n.unique_items) {
        for (std::size_t i = 0; i < a.size(); ++i) {
          for (std::size_t j = i + 1; j < a.size(); ++j) {
            if (json_equal(a[i], a[j])) return fail(f, ip, n.pointer + "/uniqueItems", "repeated item");
          }
        }
      }
    }
    if (!n.one_of.empty()) {
      int matches = 0;
      for (const int o : n.one_of) {
        std::string scratch = ip;
        if (eval(o, v, scratch, nullptr)) ++matches;
      }
      if (matches != 1) {
        return fail(f, ip, n.pointer + "/oneOf", "matches " + std::to_string(matches) + " of the oneOf schemas");
      }
    }
    return true;
  }

  static bool pattern_match(const Node& n, const std::string& s) {
    // ADR-0123: Python re's '$' also matches before a final LF and ECMAScript's does not, so any control
    // character makes the pattern fail on both sides.
    for (const char c : s) {
      if (static_cast<unsigned char>(c) < 0x20) return false;
    }
    try {
      return std::regex_search(s, n.pattern);
    } catch (const std::regex_error&) {
      return false;  // SPEC-GAP: the spec does not say what a regex engine failure means; it counts as no match
    }
  }

  static bool fail(SchemaFailure* f, const std::string& ip, const std::string& sp, std::string detail) {
    if (f != nullptr) *f = SchemaFailure{ip, sp, std::move(detail)};
    return false;
  }

  const JsonSchema::Impl& impl_;
};

}  // namespace

std::optional<JsonSchema> JsonSchema::compile(const Value& document, SchemaFailure* error) {
  auto impl = std::make_shared<Impl>();
  Compiler c(*impl, error);
  if (c.compile(document, std::string()) < 0) return std::nullopt;
  if (!c.resolve_refs() || !c.refuse_cycles()) return std::nullopt;
  return JsonSchema(std::shared_ptr<const Impl>(std::move(impl)));
}

SchemaResult JsonSchema::validate(const Value& instance) const { return validate(instance, std::string_view()); }

SchemaResult JsonSchema::validate(const Value& instance, std::string_view schema_pointer) const {
  SchemaResult r;
  const auto it = impl_->by_pointer.find(schema_pointer);
  if (it == impl_->by_pointer.end()) {
    r.ok = false;
    r.failure = SchemaFailure{{}, std::string(schema_pointer), "no compiled schema at this pointer"};
    return r;
  }
  std::string ip;
  r.ok = Evaluator(*impl_).eval(it->second, instance, ip, &r.failure);
  return r;
}

}  // namespace sim::serial
