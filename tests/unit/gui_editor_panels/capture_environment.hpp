// SPDX-License-Identifier: MIT
#pragma once

#include <cstdlib>
#include <optional>
#include <string>

namespace setup_capture {

inline std::optional<std::wstring> environment(const wchar_t* name) {
  std::size_t size = 0;
  if (_wgetenv_s(&size, nullptr, 0, name) != 0 || size == 0) return std::nullopt;
  std::wstring value(size, L'\0');
  if (_wgetenv_s(&size, value.data(), value.size(), name) != 0 || size == 0) return std::nullopt;
  value.resize(size - 1);  // The size includes the terminating null.
  return value;
}

}  // namespace setup_capture
