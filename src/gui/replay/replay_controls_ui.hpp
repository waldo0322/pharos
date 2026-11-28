// SPDX-License-Identifier: MIT
// Single-recording widgets. Each draws inside the region supplied by the Run workspace.
#pragma once

#include <cstdint>

#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"
#include "gui/replay/replay_service.hpp"

namespace sim::gui::replay {

struct ReplayActions {
  // Supply both event callbacks for the current recording. The predicate uses the Events
  // table's current filters. reveal_event opens its row, scrolls to it and selects its details.
  ReplayIndex::EventFilter includes_event;
  std::function<void(std::size_t)> reveal_event;
  // The host supplies eligible navigation routes only. File actions receive the exact folder.
  std::function<void(const std::string&)> open_files, open_results;
  // For a refusal before the shell entered Replay. Retry uses the opener's guarded OPEN_RUN.
  std::function<void(const std::string&)> retry_open;
  std::function<void()> choose_folder, cancel;
  // A replacement from inside Replay must also change the shell's source and file routes.
  std::function<void()> choose_replacement;
};

// A failed child service need not survive the refusal. The opener keeps the attempted
// path and the error returned by IReplayService, together with its navigation callbacks.
void draw_replay_open_error(const std::string& folder, const std::string& error,
                            const Strings& strings, const ReplayActions& actions);
// Rail: indexing / recovery, transport, event navigation, recorded diagnostics and files.
void draw_replay_controls(ReplayService& svc, const Strings& s, const Selection* selection, std::int64_t wall_us,
                          float scale = 1.0f, const ReplayActions& actions = {});
// Above the full-width Beam timeline. Uses the same clock as the typed seconds field.
void draw_replay_scrubber(ReplayService& svc, const Strings& strings, std::int64_t wall_us);
// In the selected subject's details. The caller supplies the selection represented by that inspector.
bool draw_replay_subject_jump(ReplayService& svc, const Strings& strings, const Selection& subject,
                              std::int64_t wall_us);

}  // namespace sim::gui::replay
