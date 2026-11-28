// SPDX-License-Identifier: MIT
#include "gui/panels/resources/summary_source.hpp"

#include <utility>

#include "gui/replay/run_files.hpp"

namespace sim::gui::resources {

namespace {

constexpr std::int64_t kRecheckUs = 1'000'000;

}  // namespace

const SummaryTable* RunFolderSummary::get(const ViewModel& vm) {
  if (vm.run_folder.empty()) {
    folder_.clear();
    table_.reset();
    return nullptr;
  }
  const bool same_folder = folder_ == vm.run_folder;
  if (same_folder && vm.wall_us - checked_w_ < kRecheckUs && vm.wall_us >= checked_w_) {
    return table_ ? &*table_ : nullptr;
  }
  checked_w_ = vm.wall_us;
  const std::filesystem::path dir = replay::path_from_utf8(vm.run_folder);
  std::string done = replay::read_whole_file(dir / "DONE").value_or(std::string());
  if (same_folder && done == done_) return table_ ? &*table_ : nullptr;
  folder_ = std::string(vm.run_folder);
  done_ = std::move(done);
  table_.reset();
  if (done_.empty()) return nullptr;  // a run folder is complete only with DONE (CH12 12.1.3)
  if (const std::optional<std::string> bytes = replay::read_whole_file(dir / "summary.csv")) {
    SummaryParse p = parse_summary_csv(*bytes);
    if (p.table) table_ = std::move(*p.table);
  }
  return table_ ? &*table_ : nullptr;
}

}  // namespace sim::gui::resources
