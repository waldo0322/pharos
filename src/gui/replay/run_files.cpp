// SPDX-License-Identifier: MIT
#include "gui/replay/run_files.hpp"

#include <fstream>
#include <iterator>
#include <system_error>

#include "core/hash/sha256.hpp"

namespace sim::gui::replay {

namespace fs = std::filesystem;

fs::path path_from_utf8(std::string_view utf8) {
  std::u8string u(utf8.size(), u8'\0');
  for (std::size_t i = 0; i < utf8.size(); ++i) u[i] = static_cast<char8_t>(utf8[i]);
  return fs::path(u);
}

std::string path_to_utf8(const fs::path& p) {
  const std::u8string u = p.u8string();
  std::string s(u.size(), '\0');
  for (std::size_t i = 0; i < u.size(); ++i) s[i] = static_cast<char>(u[i]);
  return s;
}

std::optional<std::string> read_whole_file(const fs::path& p) {
  std::error_code ec;
  if (!fs::is_regular_file(p, ec)) return std::nullopt;
  std::ifstream is(p, std::ios::binary);
  if (!is) return std::nullopt;
  std::string bytes((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
  if (is.bad()) return std::nullopt;
  return bytes;
}

std::string sha256_hex(std::string_view bytes) { return hash::to_hex(hash::sha256(bytes)); }

}  // namespace sim::gui::replay
