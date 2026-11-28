// SPDX-License-Identifier: MIT
// What a screen may ask the application shell to do (CH13 13.2, 13.3). Nothing here changes the engine except through
// the command channel, and nothing carries simulation data to the engine (G3).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/gui_fsm.hpp"
#include "gui/model/navigation.hpp"
#include "gui/model/screen_id.hpp"
#include "gui/model/shell_services.hpp"

namespace sim::gui {

class ShellActions {
 public:
  virtual ~ShellActions() = default;
  virtual void raise(GuiEvent user_event, const UserEventArgs& args) = 0;  // one of the 19 user events
  virtual void set_speed(std::int64_t s_pm) = 0;                         // SET_SPEED (applies at once while running)
  virtual void set_truth_shown(bool shown) = 0;                          // key T (13.3.2)
  virtual void set_selection(std::vector<TrackId> tracks, std::vector<std::int64_t> targets) = 0;  // 13.2.0
  virtual void open_screen(ScreenId id) = 0;                             // show a floating screen
  std::optional<Navigation> navigation;
  std::optional<TypedEdit> typed_edit;
  bool commit_typed() {
    if (!typed_edit) return true;
    if (!typed_edit->apply) {
      navigation = Navigation{typed_edit->owner};
      open_screen(navigation->to.screen);
      return false;
    }
    auto edit = std::move(*typed_edit);
    typed_edit.reset();
    edit.apply();
    return true;
  }
  void reveal(Destination to) {
    if (!commit_typed()) return;
    navigation = Navigation{std::move(to)};
    open_screen(navigation->to.screen);
  }
  virtual void reveal_validation(std::size_t) {}
  virtual void copy_text(std::string exact) = 0;                         // Ctrl+C exact copy (13.4.4)
  // 13.2.10 row choice (and the script command SEEK): the beam timeline moves its window to t (follow off), and in
  // REPLAY and COMPARE the replay clock moves to t (ViewModel::seek_us, seek_epoch).
  virtual void seek_time(Time /*t_us*/) {}
  // 13.2.4 output root: sets session.out_root (13.6.2) in the states of can_edit_out_root (13.3.1) and saves
  // session.toml; false when refused (state, empty root).
  virtual bool set_out_root(const std::string& /*root_utf8*/) { return false; }
};

}  // namespace sim::gui
