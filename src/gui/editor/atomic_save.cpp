// SPDX-License-Identifier: MIT
#include "gui/editor/atomic_save.hpp"

#include <chrono>
#include <system_error>
#include <thread>

#include "app/platform/platform.hpp"
#include "gui/model/strings.hpp"

namespace sim::gui::editor {
namespace {

namespace fs = std::filesystem;

template <class Op>
platform::IoResult retry_busy(Op op) {
  platform::IoResult r = op();
  for (int k = 0; k < 10 && r.status == platform::IoStatus::busy; ++k) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    r = op();
  }
  return r;
}

// Removes the temporary file of a failed save. Returns its path if another program still holds it.
fs::path remove_temporary(const fs::path& p) {
  std::error_code ec;
  fs::remove(p, ec);
  for (int k = 0; k < 10 && ec; ++k) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    fs::remove(p, ec);
  }
  return ec ? p : fs::path{};
}

}  // namespace

std::string_view save_error_key(SaveError e) noexcept {
  switch (e) {
    case SaveError::NONE: return K("editor.save.ok");
    case SaveError::WRITE: return K("editor.save.write_failed");
    case SaveError::FLUSH: return K("editor.save.flush_failed");
    case SaveError::RENAME: return K("editor.save.rename_failed");
    case SaveError::CREATE: return K("editor.save.create_failed");
    case SaveError::NO_PATH: return K("editor.save.no_path");
    case SaveError::STANDARD_FILE: return K("editor.save.standard_file");
  }
  return K("editor.save.write_failed");
}

SaveOutcome save_file_atomic(const fs::path& file, std::string_view bytes, bool allow_replace) {
  fs::path tmp;
  if (const auto r = platform::write_temporary_file(file, bytes, tmp); !r.ok()) {
    return {SaveError::WRITE, r.os_error, {}};
  }
  if (const auto r = retry_busy([&] { return platform::flush_file(tmp); }); !r.ok()) {
    return {SaveError::FLUSH, r.os_error, remove_temporary(tmp)};
  }
  const auto move = allow_replace ? platform::replace_write_through : platform::rename_write_through;
  if (const auto r = retry_busy([&] { return move(tmp, file); }); !r.ok()) {
    return {allow_replace ? SaveError::RENAME : SaveError::CREATE, r.os_error, remove_temporary(tmp)};
  }
  return {};
}

}  // namespace sim::gui::editor
