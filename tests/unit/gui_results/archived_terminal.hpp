// SPDX-License-Identifier: MIT
#pragma once

#include "gui/model/shell_services.hpp"
#include "gui/panels/results/run_files.hpp"
#include "gui/panels/results/results_model.hpp"
#include "gui/replay/replay_service.hpp"
#include "gui/replay/run_files.hpp"

namespace grt {

// Deliver a saved L2 recording through the render-side terminal channel. Capturing the
// completed workspace must not execute the reference simulation a second time.
class ArchivedTerminal final : public sim::gui::IRunLauncher {
 public:
  explicit ArchivedTerminal(std::string folder, bool report_only = false) : folder_(std::move(folder)), report_only_(report_only) {}

  sim::gui::EngineSession::RunFn make_run(const sim::gui::StartRequest&) override {
    return [folder = folder_, report_only = report_only_](sim::gui::EngineChannels& channels) {
      using namespace sim::gui;
      if (report_only) {
        results::ResultsModel model;
        model.load(results::load_run_files(replay::path_from_utf8(folder)), -1);
        const auto& files = model.files();
        const auto& h = model.header();
        if (!files.done.well_formed || files.manifest_hash_differs || h.status != "OK") throw std::runtime_error("Unverified candidate.");
        auto rs = std::make_unique<RunStatic>();
        rs->scenario_id = h.scenario_id;
        rs->policy_name = h.policy_name;
        rs->t_end_us = h.t_end_us;
        rs->master_seed = std::stoll(h.master_seed);
        rs->run_index = h.run_index;
        rs->log_level = h.log_level;
        channels.run_static = std::move(rs);
        auto& head = channels.snapshots.back().head;
        head.seq = 1;
        head.boundary = Boundary::END;
        head.run_state = RunState::FINALIZING;
        head.t_us = h.t_end_us;
        head.run_static = channels.run_static.get();
        channels.snapshots.publish();
        return outcome(folder, files.done);
      }
      Strings strings;
      replay::ReplayService recording(strings);
      if (!recording.open_run(folder) || !recording.wait_ready()) throw std::runtime_error(recording.last_error());
      const auto& index = *recording.index();
      channels.run_static = std::make_unique<RunStatic>(index.run_static());
      auto& snapshot = channels.snapshots.back();
      auto& head = snapshot.head;
      head.seq = 1;
      head.boundary = Boundary::END;
      head.run_state = RunState::FINALIZING;
      head.run_static = channels.run_static.get();
      head.wall_us = channels.clock.now_us();
      head.t_us = index.t_end();
      head.stop = index.stop();
      replay::ReplayTables tables;
      index.tables_at(head.t_us, 0, 0, tables);
      snapshot.tracks = std::move(tables.tracks);
      snapshot.truth = std::move(tables.truth);
      snapshot.ended = std::move(tables.ended);
      snapshot.eval_tracks = std::move(tables.eval_tracks);
      snapshot.unstarted = std::move(tables.unstarted);
      snapshot.beam = tables.beam;
      snapshot.counters = tables.counters;
      for (std::size_t i = 0; i < kRingCount; ++i) {
        const auto& rows = index.stores().rings[i];
        auto& ring = snapshot.rings[i];
        ring.n_rows = static_cast<std::uint32_t>(rows.size());
        ring.first_seq = rows.size() ? rows.seq(0) : 0;
        snapshot.ring_head[i] = rows.last_seq();
        for (std::size_t n = 0; n < rows.size(); ++n)
          ring.cells.insert(ring.cells.end(), rows.row(n), rows.row(n) + rows.columns());
      }
      const auto& source = index.stores().strings;
      auto& text = snapshot.strings;
      text.str_head = source.acked();
      for (std::uint64_t i = 1; i <= text.str_head; ++i) {
        auto entry = source.text(i);
        text.entries.push_back({i, static_cast<std::uint32_t>(text.bytes.size()), static_cast<std::uint32_t>(entry.size())});
        text.bytes.append(entry);
      }
      channels.snapshots.publish();
      const auto marker = replay::read_whole_file(replay::path_from_utf8(folder) / "DONE");
      return outcome(folder, results::parse_done(marker.value_or("")));
    };
  }
 private:
  static sim::gui::RunOutcome outcome(const std::string& folder, const sim::gui::results::DoneFile& done) {
    if (!done.well_formed || done.status != "OK") throw std::runtime_error("A completed recording is required.");
    sim::gui::RunOutcome end;
    end.run_folder = folder;
    for (std::size_t i = 0; i < end.result.result_hash.size(); ++i)
      end.result.result_hash[i] = static_cast<std::uint8_t>(std::stoul(done.result_hash.substr(i * 2, 2), nullptr, 16));
    return end;
  }
  std::string folder_;
  bool report_only_;
};
}  // namespace grt
