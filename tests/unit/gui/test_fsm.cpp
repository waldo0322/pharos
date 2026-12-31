// SPDX-License-Identifier: MIT
// TV-GUI-005 covers the state after each event of Q1-Q8, the 66 defined pairs, the remembered
// state of REPLAY / COMPARE, the edit lock and the exit rules.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>
#include <vector>

#include "gui/model/gui_fsm.hpp"

using namespace sim::gui;

namespace {

using E = GuiEvent;
using S = GuiState;

struct Ev {
  E event;
  EventAttrs a;
  S expect;
};

EventAttrs attrs(std::initializer_list<std::pair<const char*, bool>> kv, RunStatus st = RunStatus::OK) {
  EventAttrs a;
  a.status = st;
  for (const auto& [k, v] : kv) {
    const std::string n = k;
    if (n == "s0_ok") a.s0_ok = v;
    if (n == "checks_ok") a.checks_ok = v;
    if (n == "valid") a.valid = v;
    if (n == "saved") a.saved = v;
    if (n == "same_bytes") a.same_bytes = v;
    if (n == "same_folder") a.same_folder = v;
    if (n == "same_path") a.same_path = v;
    if (n == "hashes_match") a.hashes_match = v;
    if (n == "start_paused") a.start_paused = v;
    if (n == "confirmed") a.confirmed = v;
  }
  return a;
}

void run(const std::vector<Ev>& seq) {
  GuiFsm f;
  int i = 0;
  for (const Ev& e : seq) {
    const FsmStep st = f.apply(e.event, e.a);
    INFO("step " << i << ": " << to_token(e.event) << " -> " << to_token(st.to) << ", expected " << to_token(e.expect));
    CHECK(st.to == e.expect);
    CHECK(f.state() == e.expect);
    ++i;
  }
}

const EventAttrs ok = attrs({{"valid", true}, {"saved", true}});

}  // namespace

TEST_CASE("TV-GUI-005 Q1", "[gui_shell][TV-GUI-005]") {
  run({{E::NEW, {}, S::EDIT},
       {E::EDIT_VALUE, {}, S::EDIT},
       {E::VALIDATION_DONE, attrs({{"valid", true}, {"saved", false}}), S::EDIT},
       {E::SAVE, attrs({{"valid", true}, {"same_bytes", true}}), S::READY},
       {E::START, attrs({{"hashes_match", true}}), S::STARTING},
       {E::START_OK, {}, S::RUNNING},
       {E::PAUSE, {}, S::PAUSED},
       {E::STEP_LOOK, {}, S::STEPPING},
       {E::STEP_REACHED, {}, S::PAUSED},
       {E::RESUME, {}, S::RUNNING},
       {E::SCENARIO_END, {}, S::FINALIZING},
       {E::FINALIZED, attrs({}, RunStatus::OK), S::FINISHED},
       {E::RERUN_SAME, attrs({{"hashes_match", true}}), S::STARTING},
       {E::START_OK, {}, S::RUNNING},
       {E::SCENARIO_END, {}, S::FINALIZING},
       {E::FINALIZED, attrs({}, RunStatus::OK), S::FINISHED}});
}

TEST_CASE("TV-GUI-005 Q2", "[gui_shell][TV-GUI-005]") {
  run({{E::OPEN_SCENARIO, attrs({{"s0_ok", true}}), S::EDIT},
       {E::VALIDATION_DONE, ok, S::READY},
       {E::START, attrs({{"hashes_match", true}}), S::STARTING},
       {E::START_OK, {}, S::RUNNING},
       {E::STOP, attrs({{"confirmed", false}}), S::RUNNING},
       {E::STOP, attrs({{"confirmed", true}}), S::FINALIZING},
       {E::FINALIZED, attrs({}, RunStatus::ABORT_USER), S::ABORTED},
       {E::BACK_TO_EDIT, {}, S::EDIT},
       {E::VALIDATION_DONE, ok, S::READY},
       {E::START, attrs({{"hashes_match", false}}), S::EDIT},
       {E::VALIDATION_DONE, ok, S::READY},
       {E::START, attrs({{"hashes_match", true}}), S::STARTING},
       {E::START_REJECTED, {}, S::EDIT},
       {E::VALIDATION_DONE, attrs({{"valid", false}, {"saved", true}}), S::EDIT}});
}

TEST_CASE("TV-GUI-005 Q3", "[gui_shell][TV-GUI-005]") {
  run({{E::OPEN_SCENARIO, attrs({{"s0_ok", true}}), S::EDIT},
       {E::VALIDATION_DONE, ok, S::READY},
       {E::START, attrs({{"hashes_match", true}}), S::STARTING},
       {E::START_OK, attrs({{"start_paused", true}}), S::PAUSED},
       {E::EDIT_VALUE, {}, S::PAUSED},
       {E::OPEN_RUN, attrs({{"checks_ok", true}}), S::PAUSED},
       {E::RESUME, {}, S::RUNNING},
       {E::ENGINE_ERROR, {}, S::FINALIZING},
       {E::FINALIZED, attrs({}, RunStatus::ABORT_PLUGIN), S::ABORTED},
       {E::REPLAY_THIS, attrs({{"checks_ok", true}}), S::REPLAY},
       {E::CLOSE, {}, S::ABORTED},
       {E::NEXT_SEED, {}, S::EDIT}});
}

TEST_CASE("TV-GUI-005 Q4", "[gui_shell][TV-GUI-005]") {
  run({{E::OPEN_RUN, attrs({{"checks_ok", false}}), S::EMPTY},
       {E::OPEN_SCENARIO, attrs({{"s0_ok", false}}), S::EMPTY},
       {E::OPEN_RUN, attrs({{"checks_ok", true}}), S::REPLAY},
       {E::EDIT_VALUE, {}, S::REPLAY},
       {E::CLOSE, {}, S::EMPTY},
       {E::OPEN_PAIR, attrs({{"checks_ok", true}}), S::COMPARE},
       {E::CLOSE, {}, S::EMPTY},
       {E::START, attrs({{"hashes_match", true}}), S::EMPTY}});
}

TEST_CASE("TV-GUI-005 Q5", "[gui_shell][TV-GUI-005]") {
  run({{E::OPEN_SCENARIO, attrs({{"s0_ok", true}}), S::EDIT},
       {E::VALIDATION_DONE, ok, S::READY},
       {E::START, attrs({{"hashes_match", true}}), S::STARTING},
       {E::START_FOLDER_EXISTS, {}, S::READY},
       {E::START, attrs({{"hashes_match", true}}), S::STARTING},  // with overwrite
       {E::START_OK, {}, S::RUNNING},
       {E::PAUSE, {}, S::PAUSED},
       {E::STEP_EVENT, {}, S::STEPPING},
       {E::PAUSE, {}, S::PAUSED},
       {E::SCENARIO_END, {}, S::FINALIZING},
       {E::FINALIZED, attrs({}, RunStatus::OK), S::FINISHED},
       {E::CLOSE, {}, S::EMPTY}});
}

TEST_CASE("TV-GUI-005 Q6", "[gui_shell][TV-GUI-005]") {
  run({{E::OPEN_SCENARIO, attrs({{"s0_ok", true}}), S::EDIT},
       {E::START, attrs({{"hashes_match", true}}), S::EDIT},
       {E::VALIDATION_DONE, ok, S::READY},
       {E::START, attrs({{"hashes_match", true}}), S::STARTING},
       {E::START_OK, {}, S::RUNNING},
       {E::START, attrs({{"hashes_match", true}}), S::RUNNING},
       {E::SCENARIO_END, {}, S::FINALIZING},
       {E::FINALIZED, attrs({}, RunStatus::OK), S::FINISHED},
       {E::START, attrs({{"hashes_match", true}}), S::FINISHED}});
}

TEST_CASE("TV-GUI-005 Q7", "[gui_shell][TV-GUI-005]") {
  run({{E::OPEN_SCENARIO, attrs({{"s0_ok", true}}), S::EDIT},
       {E::FILES_CHANGED, {}, S::EDIT},
       {E::VALIDATION_DONE, ok, S::READY},
       {E::START, attrs({{"hashes_match", true}}), S::STARTING},
       {E::ENGINE_ERROR, {}, S::FINALIZING},
       {E::FINALIZED, attrs({}, RunStatus::ABORT_RESOURCE), S::ABORTED},
       {E::BACK_TO_EDIT, {}, S::EDIT},
       {E::VALIDATION_DONE, ok, S::READY},
       {E::START, attrs({{"hashes_match", true}}), S::STARTING},
       {E::START_OK, {}, S::RUNNING},
       {E::PAUSE, {}, S::PAUSED},
       {E::ENGINE_ERROR, {}, S::FINALIZING},
       {E::FINALIZED, attrs({}, RunStatus::ABORT_NUMERIC), S::ABORTED}});
}

TEST_CASE("TV-GUI-005 Q8", "[gui_shell][TV-GUI-005]") {
  run({{E::NEW, {}, S::EDIT},
       {E::VALIDATION_DONE, attrs({{"valid", true}, {"saved", false}}), S::EDIT},
       {E::SAVE, attrs({{"valid", true}, {"same_bytes", true}, {"same_folder", false}}), S::EDIT},
       {E::VALIDATION_DONE, ok, S::READY},
       {E::SAVE, attrs({{"same_path", true}}), S::READY},
       {E::SAVE, attrs({{"same_path", false}}), S::EDIT},
       {E::VALIDATION_DONE, ok, S::READY},
       {E::EDIT_VALUE, {}, S::EDIT},  // the seed box (no dirty)
       {E::VALIDATION_DONE, ok, S::READY}});
}

TEST_CASE("TV-GUI-005: 28 events, 66 of the 336 pairs defined, no dead end", "[gui_shell][TV-GUI-005]") {
  int defined = 0;
  for (int s = 0; s < kGuiStateCount; ++s) {
    for (int e = 0; e < kGuiEventCount; ++e) defined += GuiFsm::defined(static_cast<S>(s), static_cast<E>(e)) ? 1 : 0;
  }
  CHECK(kGuiEventCount == 28);
  CHECK(kUserEventCount == 19);
  CHECK(defined == 66);
  for (S s : {S::STARTING, S::RUNNING, S::PAUSED, S::STEPPING, S::FINALIZING, S::REPLAY, S::COMPARE}) {
    CHECK_FALSE(GuiFsm::defined(s, E::EDIT_VALUE));
    CHECK_FALSE(GuiFsm::defined(s, E::SAVE));
    CHECK_FALSE(GuiFsm::defined(s, E::OPEN_SCENARIO));
  }
  for (S s : {S::STARTING, S::RUNNING, S::PAUSED, S::STEPPING}) CHECK(GuiFsm::defined(s, E::ENGINE_ERROR));
  CHECK(GuiFsm::defined(S::FINALIZING, E::FINALIZED));
  for (S s : {S::STARTING, S::RUNNING, S::PAUSED, S::STEPPING, S::FINALIZING}) {  // 13.3a.2: events 1-4, 34 ignored
    for (E e : {E::NEW, E::OPEN_SCENARIO, E::OPEN_RUN, E::OPEN_PAIR, E::CLOSE}) CHECK_FALSE(GuiFsm::defined(s, e));
  }
}

TEST_CASE("tokens round-trip; rows and outcomes are reported", "[gui_shell][fsm]") {
  for (int s = 0; s < kGuiStateCount; ++s) CHECK(state_from_token(to_token(static_cast<S>(s))) == static_cast<S>(s));
  for (int e = 0; e < kGuiEventCount; ++e) CHECK(event_from_token(to_token(static_cast<E>(e))) == static_cast<E>(e));
  CHECK_FALSE(state_from_token("RUN").has_value());
  GuiFsm f;
  FsmStep st = f.apply(E::START, {});
  CHECK(st.outcome == StepOutcome::IGNORED);
  CHECK(st.row == 0);
  st = f.apply(E::OPEN_SCENARIO, attrs({{"s0_ok", false}}));
  CHECK(st.outcome == StepOutcome::STAY);
  CHECK(st.row == 2);
  st = f.apply(E::NEW, {});
  CHECK(st.outcome == StepOutcome::TRANSITION);
  CHECK(st.row == 1);
  CHECK(f.apply(E::CLOSE, [] {
           EventAttrs a;
           a.cancelled = true;
           return a;
         }())
            .outcome == StepOutcome::STAY);
  CHECK(f.state() == S::EDIT);
}

TEST_CASE("REPLAY and COMPARE return to the remembered state", "[gui_shell][fsm]") {
  GuiFsm f;
  f.apply(E::OPEN_SCENARIO, attrs({{"s0_ok", true}}));
  f.apply(E::VALIDATION_DONE, ok);
  REQUIRE(f.state() == S::READY);
  f.apply(E::OPEN_PAIR, attrs({{"checks_ok", true}}));
  CHECK(f.state() == S::COMPARE);
  CHECK(f.remembered() == S::READY);
  const FsmStep st = f.apply(E::CLOSE, {});
  CHECK(st.row == 35);
  CHECK(f.state() == S::READY);
  CHECK_FALSE(f.remembered().has_value());
}

TEST_CASE("edit lock of 13.3.1", "[gui_shell][fsm]") {
  for (int i = 0; i < kGuiStateCount; ++i) {
    const auto s = static_cast<S>(i);
    CHECK(can_edit_scenario(s) == (s == S::EDIT || s == S::READY));
    CHECK(can_edit_seed(s) == (s == S::EDIT || s == S::READY));
    CHECK(can_edit_out_root(s) ==
          (s == S::EMPTY || s == S::EDIT || s == S::READY || s == S::FINISHED || s == S::ABORTED));
    CHECK(can_change_speed(s));
  }
}

TEST_CASE("exit rules of 13.3a.2", "[gui_shell][fsm]") {
  SECTION("RUNNING: a confirmed STOP, quit after FINALIZED and the join") {
    ExitRule r;
    CHECK(r.request(S::RUNNING) == ExitRule::Action::RAISE_CONFIRMED_STOP);
    CHECK_FALSE(r.quit_now(S::FINALIZING, false));
    CHECK_FALSE(r.quit_now(S::ABORTED, false));
    CHECK(r.quit_now(S::ABORTED, true));
  }
  SECTION("STARTING: STOP right after START_OK") {
    ExitRule r;
    CHECK(r.request(S::STARTING) == ExitRule::Action::NONE);
    GuiFsm f;
    f.apply(E::OPEN_SCENARIO, attrs({{"s0_ok", true}}));
    f.apply(E::VALIDATION_DONE, ok);
    f.apply(E::START, attrs({{"hashes_match", true}}));
    CHECK(r.on_step(f.apply(E::START_OK, {})) == ExitRule::Action::RAISE_CONFIRMED_STOP);
  }
  SECTION("STARTING: START_REJECTED and START_FOLDER_EXISTS quit after the join") {
    ExitRule r;
    r.request(S::STARTING);
    CHECK_FALSE(r.quit_now(S::STARTING, true));
    CHECK(r.quit_now(S::EDIT, true));
    CHECK(r.quit_now(S::READY, true));
    CHECK_FALSE(r.quit_now(S::READY, false));
  }
  SECTION("no engine: quit at once") {
    ExitRule r;
    CHECK(r.request(S::EDIT) == ExitRule::Action::NONE);
    CHECK(r.quit_now(S::EDIT, true));
  }
}
