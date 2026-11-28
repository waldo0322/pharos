// SPDX-License-Identifier: MIT
// src/core/serial/jcs.cpp (sim_serial). See jcs.hpp.
#include "core/serial/jcs.hpp"

#include <algorithm>
#include <vector>

#include "core/hash/sha256.hpp"
#include "core/serial/number.hpp"
#include "core/serial/utf8.hpp"

namespace sim::serial {

bool utf16_less(std::string_view a, std::string_view b) noexcept { return utf8::compare_utf16(a, b) < 0; }

namespace {

class JcsWriter {
 public:
  explicit JcsWriter(std::string& out) : out_(out) {}

  bool write(const Value& v) {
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
        append_int(out_, i);  // the ECMAScript text of an integer below 2^53 is its decimal digits
        return true;
      }
      case Kind::kFloat:
        if (!append_jcs_number(out_, v.as_float())) return fail(WriteError::kNonFinite);
        return true;
      case Kind::kString:
        if (!utf8::valid(v.as_string())) return fail(WriteError::kInvalidUtf8);
        append_json_string(out_, v.as_string());
        return true;
      case Kind::kArray: {
        const Array& a = v.as_array();
        out_.push_back('[');
        for (std::size_t k = 0; k < a.size(); ++k) {
          if (k > 0) out_.push_back(',');
          const std::size_t mark = path_.size();
          path_.push_back('/');
          append_int(path_, static_cast<std::int64_t>(k));
          if (!write(a[k])) return false;
          path_.resize(mark);
        }
        out_.push_back(']');
        return true;
      }
      case Kind::kObject: {
        const Object& o = v.as_object();
        std::vector<const Member*> order;
        order.reserve(o.size());
        for (const Member& m : o) {
          if (!utf8::valid(m.name)) {
            path_.push_back('/');
            append_pointer_token(path_, m.name);
            return fail(WriteError::kInvalidUtf8);
          }
          order.push_back(&m);
        }
        std::sort(order.begin(), order.end(),
                  [](const Member* a, const Member* b) { return utf8::compare_utf16(a->name, b->name) < 0; });
        out_.push_back('{');
        for (std::size_t k = 0; k < order.size(); ++k) {
          const std::size_t mark = path_.size();
          path_.push_back('/');
          append_pointer_token(path_, order[k]->name);
          if (k > 0 && order[k - 1]->name == order[k]->name) return fail(WriteError::kDuplicateName);
          if (k > 0) out_.push_back(',');
          append_json_string(out_, order[k]->name);
          out_.push_back(':');
          if (!write(order[k]->value)) return false;
          path_.resize(mark);
        }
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

  std::string& out_;
  std::string path_;
  WriteError error_ = WriteError::kNone;
};

}  // namespace

WriteResult write_jcs(const Value& v, std::string& out) {
  std::string text;
  JcsWriter w(text);
  if (!w.write(v)) return w.result();
  out.append(text);
  return {};
}

std::string jcs_sha256_hex(const Value& v, WriteResult* r) {
  std::string text;
  WriteResult w = write_jcs(v, text);
  if (r != nullptr) *r = w;
  if (!w.ok()) return {};
  return hash::to_hex(hash::sha256(std::string_view(text)));
}

}  // namespace sim::serial
