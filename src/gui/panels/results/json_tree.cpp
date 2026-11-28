// SPDX-License-Identifier: MIT
#include "gui/panels/results/json_tree.hpp"

#include <utility>

#include "gui/display/number_text.hpp"
#include "gui/panels/tables/table_common.hpp"

namespace sim::gui::results {

namespace {

bool is_identifier(std::string_view s) noexcept {
  if (s.empty()) return false;
  auto head = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '$'; };
  if (!head(s.front())) return false;
  for (const char c : s) {
    if (!(head(c) || (c >= '0' && c <= '9'))) return false;
  }
  return true;
}

std::string scalar_text(const serial::Value& v) {
  switch (v.kind()) {
    case serial::Kind::kNull: return "null";
    case serial::Kind::kBool: return v.as_bool() ? "true" : "false";
    case serial::Kind::kInt: return std::to_string(v.as_int());
    case serial::Kind::kFloat: return display::shortest_text(v.as_float());
    case serial::Kind::kString: return v.as_string();
    default: return {};
  }
}

std::string text_or_dash(const serial::Value* v) {
  if (v == nullptr || !v->is_string() || v->as_string().empty()) return "-";
  return v->as_string();
}

}  // namespace

std::string path_member(std::string_view parent, std::string_view name) {
  std::string p(parent);
  if (is_identifier(name)) {
    if (!p.empty()) p += '.';
    p += name;
  } else {
    p += '[';
    serial::append_json_string(p, name);
    p += ']';
  }
  return p;
}

std::string path_element(std::string_view parent, std::size_t index) {
  std::string p(parent);
  p += '[';
  p += std::to_string(index);
  p += ']';
  return p;
}

JsonTree::JsonTree(serial::Value doc) : doc_(std::make_unique<serial::Value>(std::move(doc))) {
  add(*doc_, std::string(), std::string(), 0);
}

void JsonTree::add(const serial::Value& v, std::string path, std::string label, int depth) {
  const std::size_t i = nodes_.size();
  JsonNode n;
  n.kind = v.kind();
  n.depth = depth;
  n.value = &v;
  if (v.is_object()) {
    n.size = v.as_object().size();
  } else if (v.is_array()) {
    n.size = v.as_array().size();
  } else {
    n.text = scalar_text(v);
  }
  n.path = std::move(path);
  n.label = std::move(label);
  nodes_.push_back(std::move(n));
  if (v.is_object()) {
    for (const serial::Member& m : v.as_object()) {
      add(m.value, path_member(nodes_[i].path, m.name), m.name, depth + 1);
    }
  } else if (v.is_array()) {
    const serial::Array& a = v.as_array();
    for (std::size_t k = 0; k < a.size(); ++k) {
      add(a[k], path_element(nodes_[i].path, k), "[" + std::to_string(k) + "]", depth + 1);
    }
  }
  nodes_[i].end = nodes_.size();
}

std::vector<std::size_t> JsonTree::search(std::string_view query, std::size_t limit) const {
  std::vector<std::size_t> hits;
  if (query.empty()) return hits;
  for (std::size_t i = 1; i < nodes_.size() && hits.size() < limit; ++i) {
    const JsonNode& n = nodes_[i];
    if (tables::contains_ascii_nocase(n.path, query) || tables::contains_ascii_nocase(n.text, query)) hits.push_back(i);
  }
  return hits;
}

std::string JsonTree::copy_value(std::size_t node) const {
  const JsonNode& n = nodes_[node];
  if (n.kind != serial::Kind::kObject && n.kind != serial::Kind::kArray) return n.text;
  std::string out;
  serial::write_json(*n.value, out);
  if (!out.empty() && out.back() == '\n') out.pop_back();
  return out;
}

std::string JsonTree::value_text(std::size_t node) const {
  const JsonNode& n = nodes_[node];
  switch (n.kind) {
    case serial::Kind::kObject: return "{" + std::to_string(n.size) + "}";
    case serial::Kind::kArray: return "[" + std::to_string(n.size) + "]";
    case serial::Kind::kString: {
      std::string s;
      serial::append_json_string(s, n.text);
      return s;
    }
    default: return n.text;
  }
}

std::vector<std::size_t> JsonTree::ancestors(std::size_t node) const {
  std::vector<std::size_t> a;
  if (node >= nodes_.size()) return a;
  // In document order the ancestors of a node are exactly the earlier nodes whose subtree reaches past it.
  for (std::size_t i = 0; i < node; ++i) {
    if (nodes_[i].end > node) a.push_back(i);
  }
  return a;
}

std::vector<ValidationMessage> validation_rows(const serial::Value& manifest) {
  std::vector<ValidationMessage> rows;
  const serial::Value* v = manifest.find("validation");
  if (v == nullptr || !v->is_array()) return rows;
  for (const serial::Value& m : v->as_array()) {
    ValidationMessage r;
    r.cls = text_or_dash(m.find("code"));
    r.rule = text_or_dash(m.find("rule"));
    r.source = text_or_dash(m.find("source"));
    r.path = text_or_dash(m.find("key"));
    r.value = text_or_dash(m.find("value"));
    r.text = text_or_dash(m.find("message"));
    rows.push_back(std::move(r));
  }
  return rows;
}

}  // namespace sim::gui::results
