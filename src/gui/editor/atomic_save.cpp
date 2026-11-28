// SPDX-License-Identifier: MIT
#include "gui/editor/atomic_save.hpp"

#include <chrono>
#include <fstream>
#include <system_error>
#include <thread>

#include "app/platform/platform.hpp"
#include "gui/model/strings.hpp"

namespace sim::gui::editor {
namespace {

namespace fs = std::filesystem;

fs::path with_suffix(const fs::path& file, const char8_t* suffix) {
  fs::path p = file;
  p += suffix;
  return p;
}

template <class Op>
platform::IoResult retry_busy(Op op) {
  platform::IoResult r = op();
  for (int k = 0; k < 10 && r.status == platform::IoStatus::busy; ++k) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    r = op();
  }
  return r;
}

void remove_quietly(const fs::path& p) {
  std::error_code ec;
  fs::remove(p, ec);
}

}  // namespace

std::string_view save_error_key(SaveError e) noexcept {
  switch (e) {
    case SaveError::NONE: return K("editor.save.ok");
    case SaveError::WRITE: return K("editor.save.write_failed");
    case SaveError::FLUSH: return K("editor.save.flush_failed");
    case SaveError::RENAME: return K("editor.save.rename_failed");
    case SaveError::NO_PATH: return K("editor.save.no_path");
    case SaveError::STANDARD_FILE: return K("editor.save.standard_file");
  }
  return K("editor.save.write_failed");
}

SaveOutcome save_file_atomic(const fs::path& file, std::string_view bytes, bool allow_replace) {
  // A create-only save must not reuse another writer's temporary file.
  struct TemporaryDirectory {
    fs::path path;
    ~TemporaryDirectory() { if (!path.empty()) remove_quietly(path); }
  } scratch;
  auto tmp = with_suffix(file, u8".tmp");
  const fs::path old = with_suffix(file, u8".old");
  if (allow_replace) {
    remove_quietly(tmp);
  } else {
    const auto dir = with_suffix(file, u8".new");
    std::error_code ec;
    if (!fs::create_directory(dir, ec)) return {SaveError::WRITE, static_cast<std::uint32_t>(ec.value())};
    scratch.path = dir;
    tmp = dir / "copy.tmp";
  }
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (out) out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) {
      remove_quietly(tmp);
      return {SaveError::WRITE, 0};
    }
  }
  if (const auto r = retry_busy([&] { return platform::flush_file(tmp); }); !r.ok()) {
    remove_quietly(tmp);
    return {SaveError::FLUSH, r.os_error};
  }
  std::error_code ec;
  const bool replace = fs::exists(file, ec);
  if (replace && !allow_replace) {
    remove_quietly(tmp);
    return {SaveError::RENAME, 0};
  }
  if (replace) {
    remove_quietly(old);
    if (const auto r = retry_busy([&] { return platform::rename_write_through(file, old); }); !r.ok()) {
      remove_quietly(tmp);
      return {SaveError::RENAME, r.os_error};
    }
  }
  if (const auto r = retry_busy([&] { return platform::rename_write_through(tmp, file); }); !r.ok()) {
    if (replace) (void)retry_busy([&] { return platform::rename_write_through(old, file); });
    remove_quietly(tmp);
    return {SaveError::RENAME, r.os_error};
  }
  if (replace) remove_quietly(old);
  return {};
}

}  // namespace sim::gui::editor
