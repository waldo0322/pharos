// SPDX-License-Identifier: MIT
// The MANIFEST screen's content (CH13 13.2.14), headless: manifest.json as a tree of nodes in document order with
// the path of every node, path search, the copy texts of a value and of a path, and the manifest validation array
// (CH12 12.7.1) in the message-table form of 13.3.4 (class <- code, rule <- rule, path <- key, text <- message,
// source and value "-").
//
// SPEC-GAP: 13.2.14 asks for path search and copy path without a path syntax. Paths here: member names joined by
// '.' (as the field table of CH12 12.7.1 writes them), array elements as [i]; a member name that is not of the form
// [A-Za-z_$][A-Za-z0-9_$]* is written as ["<name>"] with JSON string escapes (for example
// models[0].params["radar.omega0_db"]). The root has the empty path.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/json.hpp"
#include "gui/panels/tables/validation_message.hpp"

namespace sim::gui::results {

struct JsonNode {
  std::string path;              // see above
  std::string label;             // member name, "[i]" for an array element, "" for the root
  serial::Kind kind = serial::Kind::kNull;
  int depth = 0;                 // root 0
  std::size_t end = 0;           // one past the last node of this node's subtree (document order)
  std::size_t size = 0;          // members or elements of an object or array
  std::string text;              // scalar: the value as copied (a string without quotes); container: ""
  const serial::Value* value = nullptr;
};

class JsonTree {
 public:
  JsonTree() = default;
  explicit JsonTree(serial::Value doc);

  std::span<const JsonNode> nodes() const noexcept { return nodes_; }
  bool empty() const noexcept { return nodes_.empty(); }
  // Nodes (document order) whose path or scalar text contains query, ASCII letters without case; at most limit.
  std::vector<std::size_t> search(std::string_view query, std::size_t limit) const;
  // "Copy value": a scalar's text (numbers as in the file: integers in decimal, reals by EQ-12-001; true, false, null;
  // a string's characters); an object or array as its CH12 12.2.3 JSON text without the final LF.
  std::string copy_value(std::size_t node) const;
  // "Copy path".
  const std::string& copy_path(std::size_t node) const { return nodes_[node].path; }
  // Screen text of a node's value column: strings in quotes, containers as {n} / [n].
  std::string value_text(std::size_t node) const;
  // Indices of the ancestors of node, root first (to open the tree down to a search hit).
  std::vector<std::size_t> ancestors(std::size_t node) const;

 private:
  void add(const serial::Value& v, std::string path, std::string label, int depth);

  std::unique_ptr<serial::Value> doc_;   // the nodes point into it; on the heap so a move keeps the pointers valid
  std::vector<JsonNode> nodes_;
};

std::string path_member(std::string_view parent, std::string_view name);
std::string path_element(std::string_view parent, std::size_t index);

// The manifest validation array (CH12 12.7.1: severity, code, rule, key, message) as 13.3.4 message rows.
std::vector<ValidationMessage> validation_rows(const serial::Value& manifest);

}  // namespace sim::gui::results
