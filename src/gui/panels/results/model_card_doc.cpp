// SPDX-License-Identifier: MIT
#include "gui/panels/results/model_card_doc.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <optional>
#include <system_error>
#include <tuple>
#include <utility>

#include "core/serial/schema.hpp"
#include "gui/replay/open_checks.hpp"
#include "gui/replay/run_files.hpp"
#include "log/model_card.hpp"
#include "log/run_folder.hpp"

namespace sim::gui::results {

namespace {

std::string_view trim(std::string_view s) noexcept {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
  return s;
}

bool is_separator_line(std::string_view line) noexcept {
  bool dash = false;
  for (const char c : line) {
    if (c == '-') {
      dash = true;
    } else if (c != '|' && c != ':' && c != ' ') {
      return false;
    }
  }
  return dash;
}

enum class NewFile : std::uint8_t { WRITTEN, EXISTS, FAILED };

// Creates path with bytes; never replaces a file that is there (CREATE_NEW).
NewFile write_new_file(const std::filesystem::path& path, std::string_view bytes) {
  const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_EXISTS ? NewFile::EXISTS : NewFile::FAILED;
  bool ok = true;
  std::size_t done = 0;
  while (ok && done < bytes.size()) {
    const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - done, 1u << 20));
    DWORD n = 0;
    ok = WriteFile(h, bytes.data() + done, chunk, &n, nullptr) != 0 && n == chunk;
    done += n;
  }
  ok = CloseHandle(h) != 0 && ok;
  if (!ok) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return NewFile::FAILED;
  }
  return NewFile::WRITTEN;
}

}  // namespace

std::vector<std::string> split_table_line(std::string_view line) {
  std::vector<std::string> cells;
  line = trim(line);
  if (!line.empty() && line.front() == '|') line.remove_prefix(1);
  std::string cell;
  bool open = false;   // a cell has started after the last separator
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (c == '\\' && i + 1 < line.size() && (line[i + 1] == '\\' || line[i + 1] == '|')) {
      cell += line[++i];
      open = true;
    } else if (c == '|') {
      cells.emplace_back(trim(cell));
      cell.clear();
      open = false;
    } else {
      cell += c;
      if (c != ' ') open = true;
    }
  }
  if (open) cells.emplace_back(trim(cell));   // a last cell without the closing '|'
  return cells;
}

std::vector<CardBlock> parse_model_card(std::string_view md) {
  std::vector<CardBlock> blocks;
  std::size_t pos = 0;
  CardBlock* table = nullptr;
  bool header_done = false;
  while (pos < md.size()) {
    std::size_t end = md.find('\n', pos);
    if (end == std::string_view::npos) end = md.size();
    const std::string_view line = trim(md.substr(pos, end - pos));
    pos = end + 1;
    if (!line.empty() && line.front() == '|') {
      if (table == nullptr) {
        blocks.push_back(CardBlock{CardBlock::Kind::TABLE, 0, {}, split_table_line(line), {}});
        table = &blocks.back();
        header_done = false;
      } else if (!header_done && is_separator_line(line)) {
        header_done = true;
      } else {
        std::vector<std::string> row = split_table_line(line);
        row.resize(table->header.size());
        table->rows.push_back(std::move(row));
        header_done = true;
      }
      continue;
    }
    table = nullptr;
    if (line.empty()) continue;
    if (line.front() == '#') {
      std::size_t n = 0;
      while (n < line.size() && line[n] == '#') ++n;
      blocks.push_back(CardBlock{CardBlock::Kind::HEADING, static_cast<int>(n), std::string(trim(line.substr(n))), {}, {}});
    } else if (line.size() >= 2 && line[0] == '-' && line[1] == ' ') {
      blocks.push_back(CardBlock{CardBlock::Kind::BULLET, 0, std::string(trim(line.substr(2))), {}, {}});
    } else {
      blocks.push_back(CardBlock{CardBlock::Kind::TEXT, 0, std::string(line), {}, {}});
    }
  }
  return blocks;
}

CardWrite make_missing_model_card(const std::filesystem::path& dir, std::string_view manifest_bytes,
                                  std::string_view registry_hash, std::string_view requested) {
  CardWrite w;
  std::error_code ec;
  const bool need_md = (requested.empty() || requested == "model_card.md") &&
                       !std::filesystem::exists(dir / "model_card.md", ec);
  const bool need_tex = (requested.empty() || requested == "model_card.tex") &&
                        !std::filesystem::exists(dir / "model_card.tex", ec);
  if (!need_md && !need_tex) return w;
  const log::RunLock lock = log::lock_finished_run(dir, manifest_bytes);
  if (lock.file.status() != platform::FileLock::Status::held) {
    w.result = CardWrite::Result::FAILED;
    w.error = !lock.busy.empty() ? lock.busy : std::string("cannot write ") + (need_md ? "model_card.md" : "model_card.tex");
    return w;
  }
  const std::optional<std::string> manifest = replay::read_whole_file(lock.dir / "manifest.json");
  if (!manifest) { w.result = CardWrite::Result::FAILED; w.error = "cannot read manifest.json"; return w; }
  std::string schema_error;
  const std::optional<serial::JsonSchema> schema = replay::embedded_manifest_schema(&schema_error);
  if (!schema) { w.result = CardWrite::Result::FAILED; w.error = schema_error; return w; }
  log::RunCard card;
  try {
    card = log::make_run_card(*manifest, registry_hash, schema ? &*schema : nullptr);
  } catch (const log::ModelCardError& e) {
    w.result = CardWrite::Result::FAILED;
    w.error = e.what();
    return w;
  }
  w.w_registry = card.w_registry;
  for (const auto& [need, bytes, name] :
       {std::tuple{need_md, std::string_view(card.md), "model_card.md"},
        std::tuple{need_tex, std::string_view(card.tex), "model_card.tex"}}) {
    if (!need) continue;
    switch (write_new_file(lock.dir / name, bytes)) {
      case NewFile::WRITTEN: w.written.emplace_back(name); break;
      case NewFile::EXISTS: break;
      case NewFile::FAILED:
        w.result = CardWrite::Result::FAILED;
        w.error = std::string("cannot write ") + name;
        return w;
    }
  }
  w.result = w.written.empty() ? CardWrite::Result::NOTHING_TO_DO : CardWrite::Result::WRITTEN;
  return w;
}

}  // namespace sim::gui::results
