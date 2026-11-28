// SPDX-License-Identifier: MIT
// tests/harness/bindings/json_edits.hpp. The JSON input forms of the CH12 vectors (tests/vectors/README.md): a JSON
// text read with the serial unit, and the edits {op, path, json} of a JSON document applied in case order.
#pragma once

#include <string>
#include <string_view>

#include "core/serial/json.hpp"
#include "core/serial/toml_tree.hpp"
#include "tv/binding.hpp"

namespace sim::test::tv {

inline sim::serial::Value parse_json_or_throw(std::string_view text) {
  sim::serial::JsonParseResult r = sim::serial::parse_json(text);
  if (!r.ok) throw TvError("JSON input: " + r.error.message + " at line " + std::to_string(r.error.line));
  return std::move(r.value);
}

// JSON Pointer (RFC 6901) of an edit; the edit paths use no "~" escapes, so a token is the text between slashes.
inline sim::serial::Value& edit_parent(sim::serial::Value& root, std::string_view path, std::string& last) {
  if (path.empty() || path.front() != '/') throw TvError("edit path " + std::string(path) + " is no JSON Pointer");
  sim::serial::Value* v = &root;
  std::size_t at = 1;
  for (;;) {
    const std::size_t slash = path.find('/', at);
    const std::string token(path.substr(at, slash == std::string_view::npos ? std::string_view::npos : slash - at));
    if (slash == std::string_view::npos) {
      last = token;
      return *v;
    }
    if (v->is_array()) {
      const std::size_t i = std::stoul(token);
      if (i >= v->as_array().size()) throw TvError("edit path " + std::string(path) + ": index out of range");
      v = &v->as_array()[i];
    } else {
      v = v->find(token);
      if (v == nullptr) throw TvError("edit path " + std::string(path) + ": no member " + token);
    }
    at = slash + 1;
  }
}

// The edits (an array of {op = "set" | "erase" | "append", path, json}) on root, in order.
inline void apply_edits(sim::serial::Value& root, const serial::TomlValue& edits) {
  for (const serial::TomlValue& e : edits.as_array()) {
    const Inputs ed(e);
    const std::string& op = ed.str("op");
    std::string last;
    sim::serial::Value& parent = edit_parent(root, ed.str("path"), last);
    if (op == "set") {
      sim::serial::Value v = parse_json_or_throw(ed.str("json"));
      if (parent.is_array()) parent.as_array().at(std::stoul(last)) = std::move(v);
      else parent.set(last, std::move(v));
    } else if (op == "erase") {
      if (!parent.erase(last)) throw TvError("edit erase: no member " + last);
    } else if (op == "append") {
      sim::serial::Value* arr = parent.find(last);
      if (arr == nullptr || !arr->is_array()) throw TvError("edit append: " + last + " is no array");
      arr->push_back(parse_json_or_throw(ed.str("json")));
    } else {
      throw TvError("unknown edit op " + op);
    }
    if (!ed.unread().empty()) throw TvError("edit key " + ed.unread().front() + " not used");
  }
}

}  // namespace sim::test::tv
