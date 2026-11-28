// SPDX-License-Identifier: MIT
// tests/unit/campaign/campaign_test_util.cpp
#include "unit/campaign/campaign_test_util.hpp"

#include <fstream>
#include <iterator>
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "core/hash/sha256.hpp"
#include "support/temporary_directory.hpp"

namespace ctest {

const sim::core::config::Schema& schema() {
  static const sim::core::config::Schema s = [] {
    std::string err;
    auto x = sim::core::config::Schema::load_embedded(&err);
    INFO(err);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return s;
}

const sim::core::registry::Registry& registry() {
  static const sim::core::registry::Registry r = [] {
    sim::core::registry::LoadError err;
    auto x = sim::core::registry::load_embedded_registry(&err);
    INFO(err.path << ": " << err.message);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return r;
}

const sim::app::SharedData& shared() {
  static const sim::app::SharedData s = [] {
    sim::app::SharedData d(schema(), registry(), sim::app::registration_table(), repo_root(), "1.0.0");
    d.exe_sha256 = sha256_hex(read_text(sim::platform::executable_path()));
    return d;
  }();
  return s;
}

fs::path repo_root() { return fs::path(PILOT_REPO_ROOT_U8); }
fs::path out_root() {
  static const test_support::TemporaryDirectory output{fs::path(PILOT_CAMPAIGN_OUT_DIR_U8)};
  return output.path();
}

fs::path fresh(std::string_view tag) {
  const fs::path p = out_root() / fs::path(std::u8string(reinterpret_cast<const char8_t*>(tag.data()), tag.size()));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p;
}

std::string read_text(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in.good()) return std::string();
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void write_text(const fs::path& p, std::string_view bytes) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream os(p, std::ios::binary | std::ios::trunc);
  os.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string sha256_hex(std::string_view bytes) { return sim::hash::to_hex(sim::hash::sha256(bytes)); }

std::vector<std::string> lines_of(std::string_view text) {
  std::vector<std::string> out;
  std::size_t from = 0;
  while (from < text.size()) {
    const std::size_t nl = text.find('\n', from);
    if (nl == std::string_view::npos) {
      out.emplace_back(text.substr(from));
      break;
    }
    out.emplace_back(text.substr(from, nl - from));
    from = nl + 1;
  }
  return out;
}

std::string relative_path(const fs::path& target, const fs::path& dir) {
  const std::u8string s = fs::relative(target, dir).generic_u8string();
  return std::string(s.begin(), s.end());
}

fs::path write_campaign(const fs::path& dir, std::string_view name, std::string text, std::string_view scenario) {
  const fs::path base = repo_root() / "scenarios" / fs::path(std::string(scenario) + ".toml");
  const std::string rel = relative_path(base, dir);
  for (std::size_t at = text.find("@BASE@"); at != std::string::npos; at = text.find("@BASE@", at + rel.size())) {
    text.replace(at, 6, rel);
  }
  const fs::path p = dir / fs::path(std::string(name));
  write_text(p, text);
  return p;
}

}  // namespace ctest
