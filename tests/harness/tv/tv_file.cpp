// SPDX-License-Identifier: MIT
// tests/harness/tv/tv_file.cpp. See tv_file.hpp.
#include "tv/tv_file.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <system_error>

#include "core/hash/sha256.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"

namespace sim::test::tv {

namespace {

using serial::TomlValue;

constexpr std::string_view kFormatVersion = "1.0";
constexpr std::string_view kDataDir = "tests/vectors/data/";
constexpr std::string_view kHexSuffix = "_hex";
constexpr std::array<std::string_view, 9> kMetaKeys = {"id",       "format_version", "title",  "models", "evidence",
                                                       "tag",      "source",         "generator", "adr"};
constexpr std::array<std::string_view, 4> kGeneratorKeys = {"script", "script_sha256", "env", "oracle_tables"};
constexpr std::array<std::string_view, 5> kEnvKeys = {"python", "numpy", "scipy", "mpmath", "matlab"};
constexpr std::array<std::string_view, 7> kCaseKeys = {"name", "input", "expected", "tolerance",
                                                       "stat", "calib", "post_hoc"};
constexpr std::array<std::string_view, 5> kTolKeys = {"mode", "abs", "rel", "ulp", "basis"};
constexpr std::array<std::string_view, 6> kBases = {"EXACT",    "APPROX-FN", "NUMERICAL",
                                                    "ROUNDING", "FIGURE",    "STATISTICAL"};
constexpr std::array<std::string_view, 3> kEvidence = {"CLOSED-FORM", "ORACLE", "PUBLISHED"};
constexpr std::array<std::string_view, 4> kTags = {"P", "S", "D", "A"};
constexpr std::array<std::string_view, 7> kStatKeys = {"class", "test", "n", "theta_ref", "b0", "units", "key_entity"};

template <std::size_t N>
bool one_of(std::string_view s, const std::array<std::string_view, N>& set) {
  return std::find(set.begin(), set.end(), s) != set.end();
}

bool read_bytes(const std::filesystem::path& p, std::string& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return !f.bad();
}

std::string sha256_hex(std::string_view bytes) { return hash::to_hex(hash::sha256(bytes)); }

bool ends_with(std::string_view s, std::string_view suffix) {
  return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

const std::string* string_at(const TomlValue& t, std::string_view key) {
  const TomlValue* v = t.find(key);
  return (v != nullptr && v->is_string()) ? &v->as_string() : nullptr;
}

bool is_number(const TomlValue& v) { return v.is_int() || v.is_float(); }

double number_of(const TomlValue& v) { return v.is_int() ? static_cast<double>(v.as_int()) : v.as_float(); }

bool has_float(const TomlValue& v) {
  if (v.is_float()) return true;
  if (v.is_array())
    return std::any_of(v.as_array().begin(), v.as_array().end(), [](const TomlValue& x) { return has_float(x); });
  return false;
}

// True when twin holds, element for element, hex text with the bits of value.
bool twin_matches(const TomlValue& value, const TomlValue& twin) {
  if (value.is_float()) {
    if (!twin.is_string()) return false;
    const std::optional<double> h = parse_hex_double(twin.as_string());
    return h && std::bit_cast<std::uint64_t>(*h) == std::bit_cast<std::uint64_t>(value.as_float());
  }
  if (value.is_array()) {
    if (!twin.is_array() || twin.as_array().size() != value.as_array().size()) return false;
    for (std::size_t i = 0; i < value.as_array().size(); ++i)
      if (!twin_matches(value.as_array()[i], twin.as_array()[i])) return false;
    return true;
  }
  return false;
}

class Checker {
 public:
  explicit Checker(std::vector<std::string>& errors) : errors_(errors) {}
  void fail(std::string msg) { errors_.push_back(std::move(msg)); }

  std::optional<Tolerance> tolerance(const TomlValue& t, const std::string& where) {
    if (!t.is_table()) {
      fail(where + ": tolerance is not a table");
      return std::nullopt;
    }
    for (const serial::TomlMember& m : t.as_table())
      if (!one_of(m.key, kTolKeys)) fail(where + ": unknown tolerance field " + m.key);
    Tolerance out;
    const std::string* mode = string_at(t, "mode");
    if (mode == nullptr) {
      fail(where + ": tolerance.mode missing");
      return std::nullopt;
    }
    if (*mode == "EXACT") out.mode = Mode::kExact;
    else if (*mode == "ULP") out.mode = Mode::kUlp;
    else if (*mode == "TOL") out.mode = Mode::kTol;
    else if (*mode == "STAT") out.mode = Mode::kStat;
    else fail(where + ": tolerance.mode " + *mode + " unknown");
    const std::string* basis = string_at(t, "basis");
    if (basis == nullptr || !one_of(*basis, kBases)) fail(where + ": tolerance.basis missing or unknown");
    else out.basis = *basis;
    for (const char* k : {"abs", "rel"}) {
      const TomlValue* v = t.find(k);
      if (v == nullptr) continue;
      if (!is_number(*v) || number_of(*v) < 0.0) fail(where + ": " + k + " must be a non-negative number");
      else (std::string_view(k) == "abs" ? out.abs : out.rel) = number_of(*v);
    }
    if (const TomlValue* u = t.find("ulp")) {
      if (!u->is_int() || u->as_int() < 0) fail(where + ": ulp must be a non-negative integer");
      else out.ulp = static_cast<std::uint64_t>(u->as_int());
    }
    if (out.mode == Mode::kUlp && t.find("ulp") == nullptr) fail(where + ": mode ULP needs ulp");
    if (out.mode == Mode::kTol && t.find("abs") == nullptr && t.find("rel") == nullptr)
      fail(where + ": mode TOL needs abs or rel");
    return out;
  }

  std::optional<Case> one_case(const TomlValue& c, std::size_t index) {
    std::string where = "case " + std::to_string(index);
    if (!c.is_table()) {
      fail(where + " is not a table");
      return std::nullopt;
    }
    for (const serial::TomlMember& m : c.as_table())
      if (!one_of(m.key, kCaseKeys)) fail(where + ": unknown key " + m.key);
    Case out;
    if (const std::string* n = string_at(c, "name")) out.name = *n;
    else fail(where + ": name missing");
    where += " (" + out.name + ")";
    const TomlValue* input = c.find("input");
    const TomlValue* expected = c.find("expected");
    const TomlValue* tol = c.find("tolerance");
    if (input == nullptr || !input->is_table()) fail(where + ": input missing or not a table");
    if (expected == nullptr || !expected->is_table()) fail(where + ": expected missing or not a table");
    if (tol == nullptr || !tol->is_table()) fail(where + ": tolerance missing or not a table");
    for (const char* flag : {"calib", "post_hoc"})
      if (const TomlValue* f = c.find(flag); f != nullptr && !f->is_bool()) fail(where + ": " + flag + " not a bool");
    if (input == nullptr || expected == nullptr || tol == nullptr || !input->is_table() || !expected->is_table() ||
        !tol->is_table())
      return std::nullopt;
    out.input = *input;
    out.has_stat = c.find("stat") != nullptr;
    const bool single = string_at(*tol, "mode") != nullptr;
    std::optional<Tolerance> single_tol;
    if (single) single_tol = tolerance(*tol, where);
    serial::TomlTable values;
    for (const serial::TomlMember& m : expected->as_table()) {
      if (ends_with(m.key, kHexSuffix) && expected->find(m.key.substr(0, m.key.size() - kHexSuffix.size())))
        continue;  // a twin; checked with its key below
      if (ends_with(m.key, kHexSuffix)) {
        fail(where + ": " + m.key + " has no base key");
        continue;
      }
      std::optional<Tolerance> t = single_tol;
      if (!single) {
        const TomlValue* per = tol->find(m.key);
        if (per == nullptr) {
          fail(where + ": no tolerance for expected key " + m.key);
          continue;
        }
        t = tolerance(*per, where + "." + m.key);
      }
      if (!t) continue;
      const TomlValue* twin = expected->find(m.key + std::string(kHexSuffix));
      const bool bit_mode = t->mode == Mode::kExact || t->mode == Mode::kUlp;
      if (bit_mode && has_float(m.value)) {
        if (twin == nullptr || !twin_matches(m.value, *twin))
          fail(where + ": " + m.key + "_hex missing or not equal to the bits of " + m.key);
      } else if (twin != nullptr) {
        fail(where + ": " + m.key + "_hex present although " + m.key + " is not a real under EXACT/ULP");
      }
      if (t->mode == Mode::kStat && !out.has_stat) fail(where + ": mode STAT needs case.stat");
      out.tolerance.emplace_back(m.key, *t);
      values.push_back(m);
    }
    if (!single)
      for (const serial::TomlMember& m : tol->as_table())
        if (expected->find(m.key) == nullptr) fail(where + ": tolerance for unknown expected key " + m.key);
    if (const TomlValue* st = c.find("stat")) {
      if (!st->is_table()) fail(where + ": stat is not a table");
      else
        for (std::string_view k : kStatKeys)
          if (st->find(k) == nullptr) fail(where + ": stat." + std::string(k) + " missing");
    }
    out.expected = TomlValue::table(std::move(values));
    return out;
  }

 private:
  std::vector<std::string>& errors_;
};

}  // namespace

const Tolerance& Case::tolerance_of(std::string_view key) const {
  for (const auto& [k, t] : tolerance)
    if (k == key) return t;
  throw TvError("case " + name + ": no tolerance for key " + std::string(key));
}

const DataFile& TvFile::data_file(std::string_view path) const {
  for (const DataFile& d : data)
    if (d.path == path) return d;
  throw TvError(id + ": no [[data]] file " + std::string(path));
}

std::string TvFile::repo_file(std::string_view rel_path) const {
  if (rel_path.empty() || rel_path.front() == '/' || rel_path.find("..") != std::string_view::npos)
    throw TvError(id + ": repository path " + std::string(rel_path) + " is not a plain relative path");
  const std::u8string u8(reinterpret_cast<const char8_t*>(rel_path.data()), rel_path.size());
  std::string bytes;
  if (!read_bytes(repo_root / std::filesystem::path(u8), bytes))
    throw TvError(id + ": cannot read " + std::string(rel_path) + " of the tree");
  return bytes;
}

std::optional<double> parse_hex_double(std::string_view text) {
  bool neg = false;
  if (!text.empty() && text.front() == '-') {
    neg = true;
    text.remove_prefix(1);
  }
  if (text.size() < 3 || text.substr(0, 2) != "0x") return std::nullopt;
  text.remove_prefix(2);  // std::from_chars(hex) rejects the prefix (digest_TOOLS 10)
  double v = 0.0;
  const auto r = std::from_chars(text.data(), text.data() + text.size(), v, std::chars_format::hex);
  if (r.ec != std::errc() || r.ptr != text.data() + text.size()) return std::nullopt;
  return neg ? -v : v;
}

std::optional<std::uint64_t> parse_u64_text(std::string_view text) {
  if (text.size() != 18 || text.substr(0, 2) != "0x") return std::nullopt;
  for (char ch : text.substr(2))
    if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) return std::nullopt;
  std::uint64_t v = 0;
  const auto r = std::from_chars(text.data() + 2, text.data() + text.size(), v, 16);
  if (r.ec != std::errc()) return std::nullopt;
  return v;
}

std::string u64_text(std::uint64_t v) {
  char buf[19];
  std::snprintf(buf, sizeof buf, "0x%016llx", static_cast<unsigned long long>(v));
  return buf;
}

std::string hex_double_text(double x) {
  const std::uint64_t b = std::bit_cast<std::uint64_t>(x);
  const bool neg = (b >> 63) != 0;
  const int e = static_cast<int>((b >> 52) & 0x7FF);
  const unsigned long long m = b & ((std::uint64_t{1} << 52) - 1);
  char buf[40];
  if (e == 0x7FF) return m != 0 ? "nan" : (neg ? "-inf" : "inf");
  if (e == 0 && m == 0) std::snprintf(buf, sizeof buf, "%s0x0.0p+0", neg ? "-" : "");
  else if (e == 0) std::snprintf(buf, sizeof buf, "%s0x0.%013llxp-1022", neg ? "-" : "", m);
  else std::snprintf(buf, sizeof buf, "%s0x1.%013llxp%+d", neg ? "-" : "", m, e - 1023);
  return buf;
}

std::vector<std::string> list_tv_ids(const std::filesystem::path& vectors_dir) {
  std::vector<std::string> ids;
  std::error_code ec;
  for (const auto& entry : std::filesystem::directory_iterator(vectors_dir, ec)) {
    if (!entry.is_regular_file() || entry.path().extension() != ".toml") continue;
    const std::string stem = entry.path().stem().string();
    if (stem.rfind("TV-", 0) == 0) ids.push_back(stem);
  }
  std::sort(ids.begin(), ids.end());
  return ids;
}

std::string freeze_hash(const TomlValue& doc) {
  serial::Array cases;
  if (const TomlValue* cs = doc.find("case"); cs != nullptr && cs->is_array()) {
    for (const TomlValue& c : cs->as_array()) {
      TomlValue kept = TomlValue::table();
      for (std::string_view k : kCaseKeys)
        if (const TomlValue* v = c.find(k)) kept.set(k, *v);
      cases.push_back(serial::to_json(kept));
    }
  }
  std::vector<std::pair<std::string, std::string>> rows;
  if (const TomlValue* ds = doc.find("data"); ds != nullptr && ds->is_array())
    for (const TomlValue& d : ds->as_array()) {
      const std::string* p = string_at(d, "path");
      const std::string* h = string_at(d, "sha256");
      rows.emplace_back(p ? *p : std::string(), h ? *h : std::string());
    }
  std::sort(rows.begin(), rows.end());  // byte order of path (std::string compares as unsigned char)
  serial::Array data;
  for (const auto& [p, h] : rows) {
    serial::Value o = serial::Value::object();
    o.set("path", serial::Value::string(p));
    o.set("sha256", serial::Value::string(h));
    data.push_back(std::move(o));
  }
  serial::Value root = serial::Value::object();
  root.set("cases", serial::Value::array(std::move(cases)));
  root.set("data", serial::Value::array(std::move(data)));
  return serial::jcs_sha256_hex(root);
}

LoadResult load_tv(const std::filesystem::path& vectors_dir, std::string_view id) {
  LoadResult res;
  std::vector<std::string>& err = res.errors;
  const std::filesystem::path file = vectors_dir / (std::string(id) + ".toml");
  std::string bytes;
  if (!read_bytes(file, bytes)) {
    err.push_back("cannot read tests/vectors/" + std::string(id) + ".toml");
    return res;
  }
  if (bytes.rfind("\xEF\xBB\xBF", 0) == 0 || bytes.find('\r') != std::string::npos)
    err.push_back("file must be UTF-8 without BOM and with LF line ends");
  serial::TomlParseResult parsed = serial::parse_toml(bytes);
  if (!parsed.ok()) {
    for (const serial::TomlIssue& i : parsed.issues)
      err.push_back(std::string(i.rule) + " line " + std::to_string(i.pos.line) + ": " + i.detail);
    return res;
  }
  const TomlValue& doc = parsed.root;
  Checker check(err);
  TvFile tv;
  tv.file_sha256 = sha256_hex(bytes);
  tv.repo_root = vectors_dir.parent_path().parent_path();
  for (const serial::TomlMember& m : doc.as_table())
    if (m.key != "meta" && m.key != "case" && m.key != "data") err.push_back("unknown top-level key " + m.key);

  const TomlValue* meta = doc.find("meta");
  if (meta == nullptr || !meta->is_table()) {
    err.push_back("missing [meta]");
    return res;
  }
  for (const serial::TomlMember& m : meta->as_table())
    if (!one_of(m.key, kMetaKeys)) err.push_back("unknown meta key " + m.key);
  const auto meta_string = [&](std::string_view key, std::string& dst) {
    if (const std::string* s = string_at(*meta, key)) dst = *s;
    else err.push_back("meta." + std::string(key) + " missing or not a string");
  };
  std::string version;
  meta_string("id", tv.id);
  meta_string("format_version", version);
  meta_string("title", tv.title);
  meta_string("evidence", tv.evidence);
  meta_string("tag", tv.tag);
  if (tv.id != id) err.push_back("meta.id " + tv.id + " differs from the file name " + std::string(id));
  if (!version.empty() && version != kFormatVersion) err.push_back("meta.format_version must be 1.0");
  if (tv.title.find('\n') != std::string::npos) err.push_back("meta.title must be one line");
  if (!tv.evidence.empty() && !one_of(tv.evidence, kEvidence)) err.push_back("meta.evidence " + tv.evidence + " unknown");
  if (!tv.tag.empty() && !one_of(tv.tag, kTags)) err.push_back("meta.tag " + tv.tag + " unknown");
  if (tv.evidence == "PUBLISHED" && string_at(*meta, "source") == nullptr)
    err.push_back("meta.source is required for PUBLISHED evidence");
  if (const TomlValue* models = meta->find("models"); models != nullptr && models->is_array()) {
    for (const TomlValue& m : models->as_array())
      if (m.is_string()) tv.models.push_back(m.as_string());
      else err.push_back("meta.models holds a non-string");
  } else {
    err.push_back("meta.models missing or not an array");
  }
  if (const TomlValue* adr = meta->find("adr"); adr != nullptr && !adr->is_array())
    err.push_back("meta.adr must be an array");
  const TomlValue* gen = meta->find("generator");
  if (gen == nullptr || !gen->is_table()) {
    err.push_back("meta.generator missing or not a table");
  } else {
    for (const serial::TomlMember& m : gen->as_table())
      if (!one_of(m.key, kGeneratorKeys)) err.push_back("unknown meta.generator key " + m.key);
    if (const std::string* s = string_at(*gen, "script")) tv.generator_script = *s;
    else err.push_back("meta.generator.script missing");
    const std::string* sha = string_at(*gen, "script_sha256");
    if (sha == nullptr || sha->size() != 64 || sha->find_first_not_of("0123456789abcdef") != std::string::npos)
      err.push_back("meta.generator.script_sha256: expected 64 lowercase hex digits, got " +
                    (sha == nullptr ? std::string("no string") : *sha));
    const TomlValue* env = gen->find("env");
    if (env == nullptr || !env->is_table() || env->find("python") == nullptr) {
      err.push_back("meta.generator.env must be a table with python");
    } else {
      for (const serial::TomlMember& m : env->as_table())
        if (!one_of(m.key, kEnvKeys) || !m.value.is_string()) err.push_back("meta.generator.env." + m.key + " unknown");
    }
  }

  const TomlValue* cases = doc.find("case");
  if (cases == nullptr || !cases->is_array() || cases->as_array().empty()) {
    err.push_back("missing [[case]]");
  } else {
    for (std::size_t i = 0; i < cases->as_array().size(); ++i) {
      std::optional<Case> c = check.one_case(cases->as_array()[i], i);
      if (!c) continue;
      for (const Case& prev : tv.cases)
        if (prev.name == c->name) err.push_back("duplicate case name " + c->name);
      tv.cases.push_back(std::move(*c));
    }
  }

  if (const TomlValue* data = doc.find("data")) {
    static const serial::TomlArray kNone;
    if (!data->is_array() || data->as_array().empty()) err.push_back("[[data]] present but empty");
    const std::filesystem::path repo = vectors_dir.parent_path().parent_path();
    std::string prev;
    for (const TomlValue& d : data->is_array() ? data->as_array() : kNone) {
      if (!d.is_table()) {
        err.push_back("[[data]] element is not a table");
        continue;
      }
      DataFile f;
      const std::string* p = string_at(d, "path");
      const std::string* h = string_at(d, "sha256");
      const std::string* fmt = string_at(d, "format");
      for (const serial::TomlMember& m : d.as_table())
        if (m.key != "path" && m.key != "sha256" && m.key != "format") err.push_back("data: unknown key " + m.key);
      if (p == nullptr || p->rfind(kDataDir, 0) != 0 || p->find("..") != std::string::npos) {
        err.push_back("data path missing or not under tests/vectors/data/");
        continue;
      }
      if (!prev.empty() && !(prev < *p)) err.push_back("[[data]] paths not unique and in byte order at " + *p);
      prev = *p;
      f.path = *p;
      if (fmt == nullptr || (*fmt != "JSON" && *fmt != "CSV")) err.push_back("data " + *p + ": format must be JSON or CSV");
      else f.format = *fmt;
      if (!read_bytes(repo / std::filesystem::path(reinterpret_cast<const char8_t*>(p->c_str())), f.bytes)) {
        err.push_back("data file " + *p + " cannot be read");
        continue;
      }
      f.sha256 = sha256_hex(f.bytes);
      if (h == nullptr || *h != f.sha256) err.push_back("data " + *p + ": sha256 differs from the file");
      tv.data.push_back(std::move(f));
    }
  }
  tv.freeze_sha256 = freeze_hash(doc);
  if (err.empty()) res.tv = std::move(tv);
  return res;
}

}  // namespace sim::test::tv
