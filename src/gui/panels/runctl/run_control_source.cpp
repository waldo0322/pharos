// SPDX-License-Identifier: MIT
#include "gui/panels/runctl/run_control_source.hpp"

#include "gui/model/run_info.hpp"

namespace sim::gui::runctl {

RunControlFacts gather_facts(const PanelContext& ctx) {
  RunControlFacts f;
  const ViewModel& vm = ctx.vm;
  f.state = vm.state;
  f.source = vm.source;
  f.theme = ctx.theme;
  if (vm.selection != nullptr) {
    f.n_selected = vm.selection->tracks.size();
    if (f.n_selected == 1) f.selected_track = vm.selection->tracks.front();
  }
  f.head = vm.head;
  f.t_disp_us = vm.t_disp_us;
  f.wall_us = vm.wall_us;
  f.display_failed = vm.display_failed;
  if (vm.stores != nullptr && vm.source == ViewSource::LIVE) f.missed = vm.stores->missed_total();
  if (vm.rs != nullptr) {
    f.t_end_us = vm.rs->t_end_us;
    f.scenario_id = vm.rs->scenario_id;
    f.master_seed = vm.rs->master_seed;
    f.run_index = vm.rs->run_index;
  }
  const RunInfo* run = vm.run;  // the shell's facts (gui/model/run_info.hpp); absent with a bare view model
  if (run == nullptr) return f;
  f.scenario_id = run->identity.scenario_id;  // the run's RunStatic while one is shown, else the editor
  f.master_seed = run->identity.master_seed;
  f.run_index = run->identity.run_index;
  f.config_hash = run->config_hash;
  f.out_root = run->out_root;
  f.speed_pm = run->speed_pm;
  f.consumed = run->consumed;
  if (const RunOutcome* o = run->outcome) {
    f.result = ResultFacts{o->result.status, o->result.reject, result_hash_hex(o->result), o->result.run_id};
  }
  f.rerun = run->rerun;
  f.folder_question = run->folder_question;
  f.question_choice = run->question_choice;
  f.question_root = run->question_root;
  return f;
}

bool set_out_root(const PanelContext& ctx, const std::string& root_utf8) {
  if (!can_edit_out_root(ctx.vm.state) || root_utf8.empty()) return false;
  return ctx.actions.set_out_root(root_utf8);
}

}  // namespace sim::gui::runctl
