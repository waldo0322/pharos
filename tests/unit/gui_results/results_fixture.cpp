// SPDX-License-Identifier: MIT
#include "unit/gui_results/results_fixture.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>

#include "core/records/log_schema.hpp"
#include "core/serial/json.hpp"
#include "gui/replay/run_files.hpp"
#include "log/model_card.hpp"

namespace grt {

namespace fs = std::filesystem;
using sim::Time;

namespace {

fs::path from_u8(const char8_t* s) { return fs::path(std::u8string(s)); }

std::string str(std::int64_t v) { return std::to_string(v); }

std::string sec(Time t) { return std::to_string(t); }

sim::serial::Value obj() { return sim::serial::Value::object(); }
sim::serial::Value text(std::string s) { return sim::serial::Value::string(std::move(s)); }

}  // namespace

fs::path data_dir() { return from_u8(GUI_RESULTS_DATA_DIR_U8); }

fs::path fresh_dir(std::string_view name) {
  const fs::path d = from_u8(GUI_RESULTS_OUT_DIR_U8) / fs::path(std::string(name));
  std::error_code ec;
  for (int i = 0; i < 10; ++i) {   // a sync client may hold a just-written file for a moment
    fs::remove_all(d, ec);
    if (!ec) break;
  }
  fs::create_directories(d, ec);
  return d;
}

std::string read_file(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) throw std::runtime_error("cannot read " + to_utf8(p));
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

void write_file(const fs::path& p, std::string_view bytes) {
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (!f) throw std::runtime_error("cannot write " + to_utf8(p));
}

std::string to_utf8(const fs::path& p) { return sim::gui::replay::path_to_utf8(p); }

std::string schema_csv(std::uint16_t file_id, const std::vector<CsvCells>& rows) {
  const sim::core::records::FileSchema* s = sim::core::records::log_schema(file_id);
  if (s == nullptr) throw std::runtime_error("no schema");
  std::string out(s->header);
  out += '\n';
  for (const CsvCells& row : rows) {
    std::vector<std::string> cells(s->columns.size());
    for (const auto& [name, value] : row) {
      const std::uint16_t c = sim::core::records::find_column(*s, name);
      if (c == 0) throw std::runtime_error("no column " + std::string(name) + " in " + std::string(s->file));
      cells[c - 1u] = value;
    }
    for (std::size_t i = 0; i < cells.size(); ++i) {
      if (i > 0) out += ',';
      out += cells[i];
    }
    out += '\n';
  }
  return out;
}

SampleRun write_sample_run(const fs::path& dir, const SampleOptions& o) {
  namespace ser = sim::serial;
  namespace fid = sim::core::file_id;
  SampleRun run;
  run.dir = dir;
  std::error_code ec;
  fs::create_directories(dir, ec);

  ser::JsonParseResult p = ser::parse_json(read_file(data_dir() / "tv_log_006_manifest.json"));
  if (!p.ok) throw std::runtime_error("TV-LOG-006 manifest is not JSON");
  ser::Value m = std::move(p.value);
  m.find("run")->set("status", text(o.status));
  m.find("config")->find("resolved")->find("run")->set("end_us", text(std::to_string(o.t_end)));
  ser::Value validation = ser::Value::array();
  {
    ser::Value w = obj();
    w.set("severity", text("WARNING"));
    w.set("code", text("W-CFGINACTIVE"));
    w.set("rule", text("CFG_INACTIVE_KEY"));
    w.set("key", text("search.dwells_per_frame"));
    w.set("message", text("W-CFGINACTIVE CFG_INACTIVE_KEY scenarios/scn_blair_t1.toml:12:1 search.dwells_per_frame = 300: "
                          "key is not used by variant NONE of MDL-RRM-SEARCH-v1"));
    validation.push_back(std::move(w));
    ser::Value u = obj();
    u.set("severity", text("WARNING"));
    u.set("code", text("W-HIGHLOAD"));
    u.set("rule", text("SCN_HIGHLOAD"));
    u.set("key", ser::Value::null());
    u.set("message", text("W-HIGHLOAD SCN_HIGHLOAD scenarios/scn_blair_t1.toml:1:1 - = -: the nominal utilization estimate "
                          "reaches 1.25 at 10000000 us (CH10 EQ-10-019)"));
    validation.push_back(std::move(u));
  }
  m.set("validation", std::move(validation));
  ser::write_json(m, run.manifest);
  write_file(dir / "manifest.json", run.manifest);
  run.result_hash = m.find("results")->find("result_hash")->as_string();
  write_file(dir / "DONE", "status=" + o.status + "\nresult_hash=" + run.result_hash +
                               "\nmanifest_sha256=" + sim::gui::replay::sha256_hex(run.manifest) + "\n");

  // summary.csv: metric rows (operator view shows e = 27, 28, 36), count rows, WARN_COUNT rows.
  const std::string h16 = run.result_hash.substr(0, 16);
  auto metric = [&](int e, std::string_view token, std::string_view form, std::string a, std::string b, std::string y,
                    std::string value, std::int64_t n) {
    return CsvCells{{"run", "7"},       {"status", o.status},  {"result_hash16", h16}, {"e", str(e)},
                    {"metric", std::string(token)}, {"group", "ALL"}, {"form", std::string(form)}, {"a", a},
                    {"b", b},           {"y", y},              {"value", value},       {"n", str(n)}};
  };
  auto count = [&](std::string_view token, std::string_view group, std::int64_t n) {
    return CsvCells{{"run", "7"},       {"status", o.status},            {"result_hash16", h16}, {"metric", std::string(token)},
                    {"group", std::string(group)}, {"form", "COUNT"}, {"value", str(n)},      {"n", str(n)}};
  };
  run.summary = schema_csv(fid::kSummary, {
      metric(1, "FAIL_FRAC", "RATIO", "5", "12", "", "0.4166666666666667", 12),
      metric(10, "RMSE_POS_M", "RMS", "1250.5", "40", "", "5.591288", 40),
      metric(27, "DEADLINE_MISS_FRAC", "RATIO", "3", "1200", "", "0.0025", 1200),
      metric(28, "LATENESS_Q0_US", "QUANT", "", "", "", "-995528", 1200),
      metric(32, "INTERVAL_MEAN_US", "RATIO", "12157974880", "12158", "", "999997.9338707024", 12158),
      metric(36, "OCC_TRACK_FRAC", "MEAN", "", "", "0.1361777777777778", "0.1361777777777778", 1),
      metric(42, "U_NOM_MEAN_FRAC", "MEAN", "", "", "0.43678795073031884", "0.43678795073031884", 1),
      metric(50, "SAMPLE_PERIOD_S", "RATIO", "0", "0", "", "", 0),
      count("N_TARGETS", "ALL", o.n_targets),
      count("N_EVALUATED", "ALL", o.n_targets - o.n_targets / 7),
      count("N_TRACKS", "ALL", 20),
      count("N_LOOKS", "KIND_TRACK", 12256),
      count("N_MAN_UNDETECTED", "ALL", 2),
      count("WARN_COUNT", "W-SAMEBIN", 3),
      count("WARN_COUNT", "W-PLG", 0),
  });

  // targets.csv and tracks.csv: one target per 3 s, the seven outcomes in turn.
  std::vector<CsvCells> targets;
  std::vector<CsvCells> tracks;
  constexpr Time kS = 1'000'000;
  const Time t_end = o.t_end;
  for (int i = 0; i < o.n_targets; ++i) {
    const std::int64_t id = 65536 + i;
    const Time spawn = (1 + 3 * i) * kS / 2;
    const Time t_in = spawn + kS / 4;
    const Time t_out = std::min(t_in + 70 * kS, t_end);
    const bool fighter = i % 5 == 3;
    CsvCells t{{"run", "7"},
               {"target_id", str(id)},
               {"class", "AIRCRAFT"},
               {"class_id", fighter ? "fighter" : "aircraft"},
               {"weight", "1"},
               {"decl_waveform", "8"},
               {"rcs_mean_m2", "1.9"},
               {"t_spawn_us", sec(spawn)},
               {"t_end_us", sec(t_end)},
               {"end_reason", "SCENARIO_END"},
               {"waste_time_us", "0"},
               {"waste_energy_j", "0"},
               {"tc", "0.75"},
               {"n_swap", "0"}};
    const int kind = i % 7;
    if (kind == 6) {   // excluded: never in coverage
      t.insert(t.end(), {{"state", "EXCLUDED"}, {"cause", "NONE"}, {"sub", "NO_COVERAGE"}, {"t_evt_us", sec(spawn)}});
      targets.push_back(std::move(t));
      continue;
    }
    t.insert(t.end(), {{"t_cue_us", sec(spawn + 10'000)}, {"t_in_us", sec(t_in)}, {"t_out_g_us", sec(t_out)},
                       {"out_reason", t_out == t_end ? "SCENARIO_END" : "FOV_ANGLE"}});
    if (kind == 0) {   // F0: never confirmed, no primary track
      t.insert(t.end(), {{"state", "FAILED"}, {"cause", "F0"}, {"sub", "NO_TRACK"}, {"t_evt_us", sec(t_in + 5 * kS)}});
      targets.push_back(std::move(t));
      continue;
    }
    const std::int64_t track = 1 + i;
    const Time create = t_in + kS / 10;
    const Time conf = create + kS / 5;
    Time del = t_out;
    std::string del_reason = t_out == t_end ? "SCENARIO_END" : "COVERAGE_EXIT";
    std::string state = "FAILED";
    std::string cause;
    std::string sub;
    Time evt = t_out;
    switch (kind) {
      case 1:
        cause = "F1";
        sub = "LOST";
        t.emplace_back("t_f1_us", sec(conf + 20 * kS));
        del = conf + 26 * kS;
        del_reason = "EXISTENCE";
        evt = conf + 20 * kS;
        t.emplace_back("lambda_del_us", sec(6 * kS));
        break;
      case 2:
        cause = "F2A";
        sub = "EXISTENCE";
        del = conf + 12 * kS;
        del_reason = "EXISTENCE";
        evt = del;
        break;
      case 3:
        cause = "F2B";
        sub = "COUNT_K";
        del = conf + 30 * kS;
        del_reason = "COUNT_K";
        evt = del;
        break;
      case 4:
        cause = "F3";
        sub = "MISASSOC";
        t.emplace_back("t_mis_us", sec(conf + 9 * kS));
        evt = conf + 9 * kS;
        break;
      default:
        state = "CENSORED";
        cause = "NONE";
        sub = t_out == t_end ? "SCENARIO_END" : "COVEXIT_PRED";
        evt = t_out;
        break;
    }
    t.insert(t.end(), {{"state", state}, {"cause", cause}, {"sub", sub}, {"t_evt_us", sec(evt)},
                       {"primary_track_id", str(track)}, {"t_conf_us", sec(conf)}, {"t_del_us", sec(del)},
                       {"del_reason", del_reason}});
    targets.push_back(std::move(t));
    tracks.push_back(CsvCells{{"run", "7"},
                              {"track_id", str(track)},
                              {"init_cause", "CUE"},
                              {"t_create_us", sec(create)},
                              {"t_confirm_us", sec(conf)},
                              {"t_end_us", sec(del)},
                              {"end_reason", del_reason},
                              {"end_status", "CONFIRMED"},
                              {"n_looks", str(40 + i)},
                              {"n_hits", str(38 + i)},
                              {"n_misses", "2"},
                              {"n_opp", "3"},
                              {"n_cancelled", "0"},
                              {"n_discarded", "0"},
                              {"max_cons_miss", "1"},
                              {"max_interval_us", "1002000"},
                              {"mean_interval_us", "988500.5128205129"},
                              {"beam_us", str(156000 + 1000 * i)},
                              {"energy_j", "14601.600000000039"},
                              {"p_exist_end", i % 2 == 0 ? "0.015194581271140284" : "0.99996"},
                              {"bind_target_id", str(id)},
                              {"track_role", "PRIMARY"},
                              {"n_swap", "0"},
                              {"target_state", state},
                              {"target_cause", cause},
                              {"target_sub", sub},
                              {"target_t_evt_us", sec(evt)},
                              {"rmse_pos_m", "101.03178302800107"},
                              {"rmse_vel_mps", "81.45828017872562"},
                              {"n_err", "76"},
                              {"class_id", fighter ? "fighter" : "aircraft"}});
    if (kind == 2) {   // a redundant track bound to the same target
      tracks.push_back(CsvCells{{"run", "7"}, {"track_id", str(500 + i)}, {"init_cause", "SEARCH"},
                                {"t_create_us", sec(conf + 2 * kS)}, {"t_confirm_us", sec(conf + 3 * kS)},
                                {"t_end_us", sec(conf + 8 * kS)}, {"end_reason", "SCORE"}, {"end_status", "CONFIRMED"},
                                {"n_looks", "9"}, {"n_hits", "7"}, {"n_misses", "2"}, {"n_opp", "0"},
                                {"n_cancelled", "0"}, {"n_discarded", "1"}, {"max_cons_miss", "2"},
                                {"beam_us", "18000"}, {"energy_j", "936"}, {"bind_target_id", str(id)},
                                {"track_role", "REDUNDANT"}, {"n_swap", "0"}, {"n_err", "0"}, {"class_id", "aircraft"}});
    }
  }
  for (int k = 0; k < 3; ++k) {   // false tracks: no binding
    tracks.push_back(CsvCells{{"run", "7"}, {"track_id", str(900 + k)}, {"init_cause", "SEARCH"},
                              {"t_create_us", sec((10 + 25 * k) * kS)}, {"t_end_us", sec((14 + 25 * k) * kS)},
                              {"end_reason", "INIT_FAIL"}, {"end_status", "INIT"}, {"n_looks", "3"}, {"n_hits", "1"},
                              {"n_misses", "2"}, {"n_opp", "0"}, {"n_cancelled", "0"}, {"n_discarded", "0"},
                              {"max_cons_miss", "2"}, {"beam_us", "4000"}, {"energy_j", "280.8"},
                              {"track_role", "UNCONFIRMED"}, {"n_swap", "0"}, {"n_err", "0"}, {"class_id", "aircraft"}});
  }
  std::sort(tracks.begin(), tracks.end(), [](const CsvCells& a, const CsvCells& b) {
    return std::stoll(a[1].second) < std::stoll(b[1].second);   // TrackId order (CH12 12.6.1)
  });
  run.targets = schema_csv(fid::kTargets, targets);
  run.tracks = schema_csv(fid::kTracks, tracks);
  write_file(dir / "summary.csv", run.summary);
  write_file(dir / "targets.csv", run.targets);
  if (o.tracks) write_file(dir / "tracks.csv", run.tracks);
  if (o.card_md || o.card_tex) {
    const sim::log::RunCard card = sim::log::make_run_card(run.manifest, m.find("registry")->find("hash")->as_string());
    if (o.card_md) write_file(dir / "model_card.md", card.md);
    if (o.card_tex) write_file(dir / "model_card.tex", card.tex);
  }
  return run;
}

}  // namespace grt
