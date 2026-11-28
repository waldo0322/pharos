// SPDX-License-Identifier: MIT
// Atomic save of the editor (CH13 13.3.3): the bytes go to <file>.tmp, which is flushed and then renamed over the
// file through sim_platform (rename_write_through, flush_file). On any failure the original file is left as it was
// and the reason is returned; the caller keeps the edit state and does not mark the document saved.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace sim::gui::editor {

// NO_PATH and STANDARD_FILE are refusals of the editor before any write (editor_service.hpp).
enum class SaveError : std::uint8_t { NONE, WRITE, FLUSH, RENAME, NO_PATH, STANDARD_FILE };
std::string_view save_error_key(SaveError e) noexcept;  // string-table key (src/gui/strings/en_editor.toml)

struct SaveOutcome {
  SaveError error = SaveError::NONE;
  std::uint32_t os_error = 0;  // operating-system code of the failing step (0 for WRITE)
  bool ok() const noexcept { return error == SaveError::NONE; }
};

// 13.3.3: sim_platform's rename never replaces an existing target (platform.hpp), so replacing a file is three
// renames: the old file to <file>.old, <file>.tmp to <file>, then <file>.old is removed; a failure of the second
// rename moves the old file back.
// SPEC-GAP: 13.3.3 gives no retry for a busy file (another process holds it, IoStatus::busy); it is retried 10 times,
// 20 ms apart (an indexer or a sync client may hold a file for a moment).
SaveOutcome save_file_atomic(const std::filesystem::path& file, std::string_view bytes, bool allow_replace = true);

}  // namespace sim::gui::editor
