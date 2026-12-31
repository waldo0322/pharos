// SPDX-License-Identifier: MIT
// CH08 8.16.2 plugin API vectors: TV-RRM-014 (hook order), TV-RRM-025 (pending updates in one hook), TV-RRM-027
// (drop and reject), pending views, k update, RadarView getters, TV-RRM-030 (validate_of at S2),
// TV-RRM-031 (ParamDecl strings), and the action rules of REQ-RRM-002/003/019/020/021/036 and the policy name.
// TV-RRM-030 runs through the S2 plug-in checks of the configuration resolver (core::config::check_plugins, CH02
// Algorithm 2.6), the one S2_CALL implementation of the tree.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "core/config/layers.hpp"
#include "core/config/messages.hpp"
#include "core/config/plugin_views.hpp"
#include "core/config/schema.hpp"
#include "core/errors.hpp"
#include "core/hash/sha256.hpp"
#include "core/registry/embedded.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"
#include "core/serial/toml_tree.hpp"
#include "harness.hpp"
#include "plugins/edf/edf.hpp"

using namespace rrmtest;
using sim::EndReason;
using sim::control::rrm::JobRecord;
using sim::control::rrm::kNoTime;
using JS = sim::plugin::JobState;

namespace {

std::vector<std::string> calls_at(const Harness& h, Time t) {
  std::vector<std::string> out;
  for (const Row& r : h.trace)
    if (r.t == t && r.token == "CALL") out.push_back(r.tag + " " + std::to_string(r.track));
  return out;
}

pl::LookRequest explicit_req(TrackId id, Time r, Time d) {
  return pl::LookRequest{.track = id, .mode = pl::ReleaseMode::EXPLICIT, .release_us = r, .deadline_us = d};
}

constexpr pl::MayChangeMask mask(std::initializer_list<pl::MayChange> items) {
  pl::MayChangeMask m = 0;
  for (pl::MayChange i : items) m |= static_cast<pl::MayChangeMask>(i);
  return m;
}

namespace cfg = sim::core::config;
namespace reg = sim::core::registry;
using sim::serial::Value;

// The embedded registry plus an entry for ALG-EXT-VCHECK-v1 taking L1 (made from ALG-WB-v1, as the test registry
// entries of the config tests), so that S2 sees the layer of the test plug-in.
const reg::Registry& vcheck_registry() {
  static const reg::Registry r = [] {
    const auto bytes = reg::embedded::registry_jcs();
    auto parsed = sim::serial::parse_json(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    REQUIRE(parsed.ok);
    Value* wb = nullptr;
    Value* alg = nullptr;
    for (auto& f : parsed.value.as_object()) {
      if (f.name != "registry/alg.toml") continue;
      alg = f.value.find("entry");
      for (Value& e : alg->as_array()) {
        const Value* id = e.find("id");
        if (id != nullptr && id->is_string() && id->as_string() == "ALG-WB-v1") wb = &e;
      }
    }
    REQUIRE(wb != nullptr);
    Value e = *wb;
    e.set("id", Value::string("ALG-EXT-VCHECK-v1"));
    e.set("title", Value::string("Test plug-in with validate_of (TV-RRM-030)"));
    e.set("used_if", Value::string("plugin ALG-EXT-VCHECK-v1"));
    e.set("layers", Value::array({Value::string("L1")}));
    e.set("default_variant", Value::string("TEST"));
    Value v = e.find("variant")->as_array().front();
    v.set("name", Value::string("TEST"));
    v.set("implemented", Value::boolean(true));
    e.set("variant", Value::array({v}));
    e.erase("param");
    alg->push_back(std::move(e));
    std::string out;
    REQUIRE(sim::serial::write_jcs(parsed.value, out).ok());
    reg::LoadError err;
    auto loaded = reg::Registry::from_jcs(out, sim::hash::to_hex(sim::hash::sha256(out)), &err);
    INFO(err.path << ": " << err.message);
    REQUIRE(loaded.has_value());
    return std::move(*loaded);
  }();
  return r;
}

// The parameter schema of the test plug-in: alg.ext_vcheck.a_us and b_us (configuration prefix ext_vcheck, CH10 10.2.4).
const cfg::Schema& vcheck_schema() {
  static const cfg::Schema s = [] {
    std::string text = "[meta]\nformat_version = \"1.0\"\n";
    for (const char* key : {"a_us", "b_us"}) {
      text += std::string("\n[[element]]\npath = \"alg.ext_vcheck.") + key +
              "\"\nscope = \"PLUGIN\"\ntype = \"int64\"\nunit = \"us\"\nrange = \"[0, 10000000]\"\n"
              "item = [\"ALG-EXT-VCHECK-v1\"]\nvariants = [\"*\"]\nfiles = [\"SCENARIO\", \"PRESET\", "
              "\"CAMPAIGN-SET\", \"CLI\"]\nlayer = \"EXPERIMENT\"\nhash = true\nsince = \"1.0\"\ndoc = \"CH08\"\n";
    }
    std::string error;
    std::optional<cfg::Schema> parsed = cfg::Schema::parse(text, &error);
    INFO(error);
    REQUIRE(parsed.has_value());
    return std::move(*parsed);
  }();
  return s;
}

// (class or rule, text) of every S2 message for policy.plugins = list and the given TOML body.
std::vector<std::pair<std::string, std::string>> s2_messages(const std::string& list, const std::string& body) {
  sim::serial::TomlParseResult c = sim::serial::parse_toml("[policy]\nplugins = " + list + "\n" + body);
  REQUIRE(c.ok());
  const cfg::Merged d{};
  cfg::ValidationLog log;
  cfg::check_plugins(c.root, d, vcheck_schema(), vcheck_registry(), {}, registrations(), log);
  std::vector<std::pair<std::string, std::string>> out;
  for (const cfg::Message& m : log.messages()) out.emplace_back(m.error() ? m.rule : m.severity, m.text);
  return out;
}

}  // namespace

TEST_CASE("TV-RRM-014 case 1: hook order at one microsecond", "[rrm][tv]") {
  for (const bool reject : {false, true}) {
    INFO("L3 rejects track 7: " << reject);
    RunSpec s = default_spec(2100000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1", "ALG-EXT-TL3-v1"};
    if (reject) s.host.may_change = mask({pl::MayChange::K, pl::MayChange::REJECT});
    // track 7: INIT track whose INIT look runs [1 999 000, 2 000 000) and confirms IMMEDIATE at its LOOK_END;
    // track 3: confirmed earlier, deleted by TM_TICK (COVARIANCE) at 2 000 000;
    // track 9: its first job is released while the beam is busy, so it is eligible at 2 000 000.
    s.tracks = {{.id = 3, .t_conf = 0, .period_us = 1000000},
                {.id = 7, .t_conf = 1999000, .period_us = 250000, .init_track = true},
                {.id = 9, .t_conf = 1999500, .period_us = 1000000}};
    s.tm_ticks[2000000] = {{3, EndReason::COVARIANCE}};
    if (reject) s.script.l3_confirmed = [](pl::L3Context& ctx, const sim::TrackView& v) {
      if (v.id == 7) REQUIRE(ctx.reject(7) == pl::ApiStatus::OK);
    };
    Harness h(s);
    // The L2 timer: a PLUGIN_TIMER of plugin index 1 (the L2 plugin), layer L2, at 2 000 000, as the L2 plugin's own
    // InitContext::set_timer(L2, 2 000 000, tag) would enqueue it.
    h.enqueue(sim::core::make_item(sim::core::EventKind::PLUGIN_TIMER, 2000000, 1, 0, 42,
                                   static_cast<std::uint64_t>(pl::Layer::L2)));
    h.run();
    std::vector<std::string> want;
    want.push_back("L3 on_track_confirmed 7");
    if (reject) want.insert(want.end(), {"EVAL policy_action REJECT 7", "EVAL check_at_termination 7"});
    else want.push_back("L1 on_track_confirmed 7");
    want.insert(want.end(), {"EVAL check_at_termination 3", "L1 on_track_deleted 3", "L2 on_track_deleted 3",
                             "L3 on_track_deleted 3", "L2 on_timer 0", "L2 key 9"});
    CHECK(calls_at(h, 2000000) == want);
    if (reject) {   // no L1 on_track_confirmed(7) and no on_track_deleted(7) in the whole run
      for (const Row& r : h.trace) {
        if (r.token != "CALL" || r.track != 7) continue;
        CHECK(r.tag.rfind("L1 ", 0) != 0);
        CHECK(r.tag.find("on_track_deleted") == std::string::npos);
      }
      CHECK(h.count("TRACK_REJECT") == 1);
    }
  }
}

TEST_CASE("TV-RRM-014 case 2: look complete before track deleted", "[rrm][tv]") {
  RunSpec s = default_spec(3100000);
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1", "ALG-EXT-TL3-v1"};
  s.tracks = {{.id = 5, .t_conf = 2999000, .period_us = 250000}};
  s.miss_jobs = {1};
  s.delete_at_look_end = {{1, EndReason::EXISTENCE}};
  bool deleted_flag = false;
  s.script.l1_complete = [&deleted_flag](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
    deleted_flag = o.deleted;
    CHECK(ctx.track(o.track_id) == nullptr);   // actions on it would be ERR_NO_TRACK
  };
  Harness h(s);
  h.run();
  CHECK(deleted_flag);
  // the beam is idle afterwards: the L2 idle hook closes the microsecond (CH03 step (c))
  CHECK(calls_at(h, 3000000) == std::vector<std::string>{"EVAL check_at_termination 5", "L1 on_look_complete 5",
                                                         "L3 on_look_complete 5", "L1 on_track_deleted 5",
                                                         "L2 on_track_deleted 5", "L3 on_track_deleted 5",
                                                         "L2 on_beam_idle 0"});
  CHECK(h.rrm().host_jobs().empty());
}

TEST_CASE("TV-RRM-025 pending updates of two tracks in one hook", "[rrm][tv][TST-RRM-025]") {
  RunSpec s = default_spec(200000);
  s.tracks = {{.id = 1, .t_conf = 0}, {.id = 2, .t_conf = 0}, {.id = 3, .t_conf = 0}};
  s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
    const Time d = v.id == 1 ? 300000 : (v.id == 2 ? 200000 : 400000);
    REQUIRE(ctx.request_look(explicit_req(v.id, 0, d)).status == pl::ApiStatus::OK);
  };
  s.script.l1_complete = [](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
    if (o.job_id != 2) return;
    pl::PendingUpdate u1;
    u1.deadline_us = 500000;
    REQUIRE(ctx.update_pending(1, u1) == pl::ApiStatus::OK);
    pl::PendingUpdate u3;
    u3.deadline_us = 150000;
    REQUIRE(ctx.update_pending(3, u3) == pl::ApiStatus::OK);
    REQUIRE(ctx.request_look(explicit_req(2, 100000, 300000)).status == pl::ApiStatus::OK);
  };
  Harness h(s);
  h.run();
  struct Exp { JobId id; TrackId trk; Time r, d, d_req, st; };
  for (const Exp& e : {Exp{1, 1, 0, 500000, 300000, 2000}, Exp{2, 2, 0, 200000, 200000, 0},
                       Exp{3, 3, 0, 150000, 400000, 1000}, Exp{4, 2, 100000, 300000, 300000, 100000}}) {
    INFO("JobId " << e.id);
    const JobRecord& j = h.job(e.id);
    CHECK(j.track == e.trk);
    CHECK(j.release_us == e.r);
    CHECK(j.deadline_us == e.d);
    CHECK(j.deadline_req_us == e.d_req);
    CHECK(j.start_us == e.st);
  }
  const auto upd = h.rows("JOB_UPDATE");
  REQUIRE(upd.size() == 2);
  CHECK((upd[0].t == 1000 && upd[0].job == 1 && upd[0].i1 == 0 && upd[0].i2 == 500000));
  CHECK((upd[1].t == 1000 && upd[1].job == 3 && upd[1].i1 == 0 && upd[1].i2 == 150000));
  CHECK_FALSE(h.job(4).clamped);
  int later = 0, track_jobs = 0;   // CH11 EQ-11-057 q_post = 1/4
  for (JobId id = 1; id <= h.rrm().jobs().size(); ++id) {
    if (h.job(id).kind != pl::JobKind::TRACK) continue;
    ++track_jobs;
    if (h.job(id).deadline_us > h.job(id).deadline_req_us) ++later;
  }
  CHECK(later == 1);
  CHECK(track_jobs == 4);
}

TEST_CASE("TV-RRM-027 drop and reject: allowed paths and effect times", "[rrm][tv][TST-RRM-025]") {
  const std::vector<std::string> plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1", "ALG-EXT-TL3-v1"};
  SECTION("(a) drop(4), drop(7) in on_track_confirmed(7)") {
    RunSpec s = default_spec(2100000);
    s.plugins = plugins;
    s.host.may_change = mask({pl::MayChange::K, pl::MayChange::SHED});
    s.host.error_mode = ph::ErrorMode::LENIENT;
    s.tracks = {{.id = 4, .t_conf = 1950000, .period_us = 250000}, {.id = 7, .t_conf = 2000000, .period_us = 250000}};
    std::vector<pl::ApiStatus> res;
    s.script.l3_confirmed = [&res](pl::L3Context& ctx, const sim::TrackView& v) {
      if (v.id != 7) return;
      res.push_back(ctx.drop(4));
      res.push_back(ctx.drop(7));
    };
    Harness h(s);
    h.run();
    CHECK(res == std::vector<pl::ApiStatus>{pl::ApiStatus::OK, pl::ApiStatus::ERR_FORBIDDEN_FOR_LAYER});
    CHECK(h.job(2).release_us == 2200000);
    // The hook items' events.csv rows come first in their processing (CH03 3.2.1, CH12 12.3.2).
    CHECK(h.trace_at(2000000) ==
          std::vector<std::string>{"HOOK_TRACK_CONFIRMED track=7", "CALL L3 on_track_confirmed 7",
                                   "CALL EVAL policy_action SHED 4",
                                   "CALL EVAL check_at_termination 4", "TRACK_DELETE track=4 SHED [ALG-EXT-TL3-v1]",
                                   "TRACK_SHED track=4", "JOB_CANCEL job=2 track=4 TRACK_END",
                                   "JOB job=2 track=4 CANCELLED [TRACK_END]", "W-PLG ERR_FORBIDDEN_FOR_LAYER [on_track_confirmed:drop]",
                                   "CALL L1 on_track_confirmed 7", "JOB_REQUEST job=3 track=7 PERIODIC [TRACK]",
                                   "HOOK_TRACK_DELETED track=4 SHED",
                                   "CALL L1 on_track_deleted 4", "CALL L2 on_track_deleted 4", "CALL L3 on_track_deleted 4",
                                   "JOB_RELEASE job=3 track=7 [TRACK]", "CALL L2 key 7", "LOOK_START job=3 track=7 [TRACK]"});
    CHECK(h.rows("TRACK_SHED").at(0).i1 == 2);   // plugin index of the L3 plugin
    CHECK(h.job(3).release_us == 2000000);
  }
  SECTION("(b) drop(5) in on_look_complete after a miss") {
    RunSpec s = default_spec(3100000);
    s.plugins = plugins;
    s.host.may_change = mask({pl::MayChange::K, pl::MayChange::SHED});
    s.tracks = {{.id = 5, .t_conf = 3000000, .period_us = 250000}};
    s.miss_jobs = {1};
    pl::ApiStatus st = pl::ApiStatus::ERR_NO_TRACK;
    s.script.l3_complete = [&st](pl::L3Context& ctx, const sim::LookOutcome& o, const pl::JobView&) { st = ctx.drop(o.track_id); };
    Harness h(s);
    h.run();
    CHECK(st == pl::ApiStatus::OK);
    CHECK(h.job(2).state == JS::CANCELLED);
    CHECK(h.job(2).end_reason == rrm::EndCause::TRACK_END);
    CHECK(h.rrm().host_jobs().empty());
    CHECK(calls_at(h, 3001000) == std::vector<std::string>{"L1 on_look_complete 5", "L3 on_look_complete 5",
                                                           "EVAL policy_action SHED 5", "EVAL check_at_termination 5",
                                                           "L1 on_track_deleted 5", "L2 on_track_deleted 5",
                                                           "L3 on_track_deleted 5", "L2 on_beam_idle 0"});
  }
  SECTION("(c) reject(7), track(7), drop(4), reject(7)") {
    RunSpec s = default_spec(2100000);
    s.plugins = plugins;
    s.host.may_change = mask({pl::MayChange::K, pl::MayChange::SHED, pl::MayChange::REJECT});
    s.tracks = {{.id = 4, .t_conf = 1950000, .period_us = 250000}, {.id = 7, .t_conf = 2000000, .period_us = 250000}};
    std::vector<std::string> res;
    s.script.l3_confirmed = [&res](pl::L3Context& ctx, const sim::TrackView& v) {
      if (v.id != 7) return;
      res.push_back(ctx.reject(7) == pl::ApiStatus::OK ? "reject OK" : "reject FAIL");
      res.push_back(ctx.track(7) != nullptr ? "track 7 visible" : "track 7 not visible");
      res.push_back(ctx.drop(4) == pl::ApiStatus::OK ? "drop OK" : "drop FAIL");
      res.push_back(ctx.reject(7) == pl::ApiStatus::OK ? "reject OK" : "reject FAIL");
    };
    Harness h(s);
    h.run();
    CHECK(res == std::vector<std::string>{"reject OK", "track 7 visible", "drop OK", "reject OK"});
    CHECK(h.trace_at(2000000) ==
          std::vector<std::string>{"HOOK_TRACK_CONFIRMED track=7", "CALL L3 on_track_confirmed 7",
                                   "CALL EVAL policy_action SHED 4",
                                   "CALL EVAL check_at_termination 4", "TRACK_DELETE track=4 SHED [ALG-EXT-TL3-v1]",
                                   "TRACK_SHED track=4", "JOB_CANCEL job=2 track=4 TRACK_END",
                                   "JOB job=2 track=4 CANCELLED [TRACK_END]", "CALL EVAL policy_action REJECT 7",
                                   "CALL EVAL check_at_termination 7", "TRACK_DELETE track=7 REJECT [ALG-EXT-TL3-v1]",
                                   "TRACK_REJECT track=7", "HOOK_TRACK_DELETED track=4 SHED",
                                   "CALL L1 on_track_deleted 4", "CALL L2 on_track_deleted 4",
                                   "CALL L3 on_track_deleted 4"});
    CHECK(h.rrm().jobs().size() == 2);   // JobId 1 (track 4, DONE), 2 (track 4, CANCELLED)
    CHECK(h.job(1).state == JS::DONE);
    CHECK(h.job(2).state == JS::CANCELLED);
    CHECK(h.count("TRACK_REJECT") == 1);
    CHECK(h.rows("TRACK_REJECT").at(0).i1 == 2);
  }
}

TEST_CASE("deleted_tracks: a span stays unchanged when the same hook drops tracks", "[rrm]") {
  RunSpec s = default_spec(300000);
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL3-v1"};
  s.host.may_change = mask({pl::MayChange::K, pl::MayChange::SHED});
  for (TrackId id = 1; id <= 40; ++id) s.tracks.push_back({.id = id, .t_conf = 0});
  s.tracks.push_back({.id = 41, .t_conf = 200000});
  s.tm_ticks[100000] = {{2, EndReason::COVARIANCE}, {1, EndReason::COVARIANCE}};
  s.script.l1_confirmed = [](pl::L1Context&, const sim::TrackView&) {};
  using Ended = std::tuple<TrackId, Time, EndReason>;
  const auto entries = [](std::span<const pl::DeletedTrack> list) {
    std::vector<Ended> out;
    for (const pl::DeletedTrack& d : list) out.emplace_back(d.id, d.t_us, d.reason);
    return out;
  };
  const std::vector<Ended> before = {{2, 100000, EndReason::COVARIANCE}, {1, 100000, EndReason::COVARIANCE}};
  std::vector<Ended> after = before;
  s.script.l3_confirmed = [&](pl::L3Context& ctx, const sim::TrackView& v) {
    if (v.id != 41) return;
    const std::span<const pl::DeletedTrack> first = ctx.timeline().deleted_tracks();
    CHECK(entries(first) == before);
    CHECK(ctx.timeline().deleted_tracks().data() != first.data());   // each read has its own buffer
    for (TrackId id = 40; id >= 3; --id) {   // the host's list grows from 2 to 40 entries
      REQUIRE(ctx.drop(id) == pl::ApiStatus::OK);
      after.emplace_back(id, 200000, EndReason::SHED);
    }
    CHECK(entries(first) == before);
    CHECK(entries(ctx.timeline().deleted_tracks()) == after);
  };
  Harness h(s);
  h.run();
  CHECK(after.size() == 40);
}

TEST_CASE("REQ-RRM-030: pending views after a miss and dwell count update", "[rrm][tv][TST-RRM-025]") {
  RunSpec s = default_spec(200000);
  s.tracks = {{.id = 1, .t_conf = 0}};
  s.miss_jobs = {1};
  struct View { Time t; Time r, d; int k; bool equal; };
  std::vector<View> seen;
  auto look = [&seen](pl::L1Context& ctx) {
    const sim::TrackView* v = ctx.track(1);
    const std::optional<pl::JobView> j = ctx.pending_job(1);
    REQUIRE(v != nullptr);
    REQUIRE(v->pending.has_value());
    REQUIRE(j.has_value());
    const bool eq = v->pending->release_us == j->release_us && v->pending->deadline_us == j->deadline_us &&
                    v->pending->k == j->k;
    seen.push_back({ctx.now(), j->release_us, j->deadline_us, j->k, eq});
  };
  s.script.l1_confirmed = [look](pl::L1Context& ctx, const sim::TrackView&) {
    REQUIRE(ctx.request_look(explicit_req(1, 0, 100000)).status == pl::ApiStatus::OK);
    look(ctx);
  };
  s.script.l1_complete = [look](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
    if (o.job_id != 1) return;
    REQUIRE(ctx.request_look(explicit_req(1, 500000, 800000)).status == pl::ApiStatus::OK);
    pl::PendingUpdate u;
    u.deadline_us = 900000;
    u.k = 3;
    REQUIRE(ctx.update_pending(1, u) == pl::ApiStatus::OK);
    look(ctx);
    REQUIRE(ctx.set_timer(1, 0) == pl::ApiStatus::OK);
  };
  s.script.l1_timer = [look](pl::L1Context& ctx, std::uint64_t) { look(ctx); };
  Harness h(s);
  h.run();
  REQUIRE(seen.size() == 3);
  CHECK((seen[0].t == 0 && seen[0].r == 0 && seen[0].d == 100000 && seen[0].k == 1 && seen[0].equal));
  CHECK((seen[1].t == 1000 && seen[1].r == 500000 && seen[1].d == 900000 && seen[1].k == 3 && seen[1].equal));
  CHECK((seen[2].t == 1001 && seen[2].r == 500000 && seen[2].d == 900000 && seen[2].k == 3 && seen[2].equal));
  CHECK(h.rrm().jobs().size() == 2);
  CHECK(h.job(2).state == pl::JobState::PENDING);
}

TEST_CASE("update_pending of k with and without K", "[rrm][tv][TST-RRM-025]") {
  for (const bool allowed : {true, false}) {
    RunSpec s = default_spec(400000);
    s.host.may_change = allowed ? mask({pl::MayChange::K}) : pl::MayChangeMask{0};
    if (!allowed) s.host.error_mode = ph::ErrorMode::LENIENT;
    s.tracks = {{.id = 1, .t_conf = 0}};
    pl::ApiStatus st = pl::ApiStatus::OK;
    std::vector<Time> before, after;
    s.script.l1_confirmed = [&](pl::L1Context& ctx, const sim::TrackView&) {
      REQUIRE(ctx.request_look(explicit_req(1, 500000, 800000)).status == pl::ApiStatus::OK);
      const pl::JobView a = *ctx.pending_job(1);
      before = {a.release_us, a.deadline_us, a.k, a.exec_us};
      pl::PendingUpdate u;
      u.k = 3;
      st = ctx.update_pending(1, u);
      const pl::JobView b = *ctx.pending_job(1);
      after = {b.release_us, b.deadline_us, b.k, b.exec_us};
    };
    s.script.l1_complete = [](pl::L1Context&, const sim::LookOutcome&, const pl::JobView&) {};
    Harness h(s);
    h.run();
    CHECK(before == std::vector<Time>{500000, 800000, 1, 1000});
    if (allowed) {
      CHECK(st == pl::ApiStatus::OK);
      CHECK(after == std::vector<Time>{500000, 800000, 3, 3000});
    } else {
      CHECK(st == pl::ApiStatus::ERR_NOT_PERMITTED);
      CHECK(after == before);
      CHECK(h.count("W-PLG") == 1);
    }
  }
}

TEST_CASE("RadarView getters", "[rrm][tv][TST-RRM-025]") {
  using DVar = rrm::DecisionOverheadVariant;
  struct Case { DVar dv; rrm::TimelineVariant tl; pl::MayChangeMask mc;
                Time tsw; int kinit; int e_dv, e_tl, e_mc; Time e_host; };
  const std::vector<Case> cases = {
      {DVar::ZERO, rrm::TimelineVariant::WORK_CONSERVING, mask({pl::MayChange::K}), 0, 1, 0, 0, 4, 1000},
      {DVar::HOLD_DECLARED, rrm::TimelineVariant::WORK_CONSERVING,
       mask({pl::MayChange::K, pl::MayChange::SHED}), 500, 2, 1, 0, 20, 2500},
      {DVar::RESERVE_ONLY, rrm::TimelineVariant::WORK_CONSERVING,
       mask({pl::MayChange::K, pl::MayChange::SHED, pl::MayChange::REJECT}), 10000, 3, 2, 0, 52, 13000},
  };
  for (const Case& c : cases) {
    RunSpec s = default_spec(1000000);
    s.rrm.decision_overhead = c.dv;
    s.rrm.timeline = c.tl;
    s.rrm.beam_switch_us = c.tsw;
    s.rrm.init_dwells = c.kinit;
    s.host.may_change = c.mc;
    REQUIRE_FALSE(rrm::check_config(s.rrm).has_value());
    Harness h(s);
    const pl::RadarView& r = h.host().radar();
    CHECK(r.decision_overhead_variant() == c.e_dv);
    CHECK(r.relook_variant() == 0);
    CHECK(r.timeline_variant() == c.e_tl);
    CHECK(r.overload_variant() == 0);
    CHECK(r.may_change() == c.e_mc);
    CHECK(r.host_look_us() == c.e_host);
    CHECK(r.waveform_id() == 8);
  }
}

TEST_CASE("TV-RRM-030 validate_of at stage S2 (ALG-EXT-VCHECK-v1)", "[rrm][tv][TST-RRM-026]") {
  struct Case { std::int64_t a, b; std::vector<std::pair<std::string, std::string>> msgs; };
  const std::string id = "ALG-EXT-VCHECK-v1";
  const std::vector<Case> cases = {
      {1000, 2000, {}},
      {2000, 2000, {{"W-PLGRULE", id + ": a_us = b_us"}}},
      {3000, 2000, {{"CFG_PLUGIN_RULE", id + ": a_us > b_us"}}},
      {0, 2000, {{"CFG_PLUGIN", id + ": validate_of threw: a_us = 0"}}},
      // 201-byte warning; no W-PLGRULE
      {1000, 0, {{"CFG_PLUGIN", id + ": validate_of message is longer than 200 bytes"}}},
  };
  for (const Case& c : cases) {
    INFO("a = " << c.a << ", b = " << c.b);
    const std::string body =
        "[alg.ext_vcheck]\na_us = " + std::to_string(c.a) + "\nb_us = " + std::to_string(c.b) + "\n";
    CHECK(s2_messages("[\"" + id + "\"]", body) == c.msgs);
  }
  // A read of an undeclared key is the access contract of S2_CALL (CH02 2.7.2): b_us missing from C.
  CHECK(s2_messages("[\"" + id + "\"]", "[alg.ext_vcheck]\na_us = 1000\n") ==
        std::vector<std::pair<std::string, std::string>>{
            {"CFG_PLUGIN", id + ": validate_of access: b_us is absent, not readable or has another type"}});
  // List-level text of CH10 10.5.3 for an ALG ID without a registration.
  const auto nope = s2_messages("[\"" + id + "\", \"ALG-EXT-NOPE-v1\"]", "[alg.ext_vcheck]\na_us = 1\nb_us = 2\n");
  REQUIRE_FALSE(nope.empty());
  CHECK(nope.front() == std::pair<std::string, std::string>{"CFG_PLUGIN", "ALG-EXT-NOPE-v1: not registered. Check --list plugins. If this is a local policy, register it and rebuild."});
}

TEST_CASE("A factory that gives no object stops the run at its construction with PLUGIN_META", "[rrm]") {
  struct Case {
    std::unique_ptr<pl::IPlugin> (*factory)();
    std::string_view message;
  };
  const Case cases[] = {
      {+[]() -> std::unique_ptr<pl::IPlugin> { return nullptr; }, "ALG-EXT-NULL-v1: the factory returned no object"},
      {+[]() -> std::unique_ptr<pl::IPlugin> { throw std::runtime_error("no table"); },
       "ALG-EXT-NULL-v1: the factory threw: no table"},
      {+[]() -> std::unique_ptr<pl::IPlugin> { throw 7; }, "ALG-EXT-NULL-v1: the factory threw"},
  };
  for (const Case& c : cases) {
    INFO(c.message);
    const pl::detail::Registration reg{"ALG-EXT-NULL-v1", {1, 0}, c.factory,
                                       +[](const pl::ParamSet&) -> pl::MayChangeMask { return 0; },
                                       &pl::detail::validate_none};
    const pl::detail::Registration* const table[] = {&reg};
    RunSpec s = default_spec(300000);
    s.plugins = {"ALG-EXT-NULL-v1"};
    try {
      Harness h(s, table);
      FAIL("the plug-in host was created");
    } catch (const sim::core::RunAbort& e) {
      CHECK(e.error().cls == sim::core::ErrorClass::RES);
      CHECK(e.error().rule == "PLUGIN_META");
      CHECK(e.error().t_us == 0);
      CHECK(e.error().message.view() == c.message);
    }
  }
}

TEST_CASE("TV-RRM-031 ParamDecl strings of ALG-EDF-v1", "[rrm][tv]") {
  sim::plugins::edf::EdfPlugin p;
  const pl::PluginMeta& m = p.meta();
  REQUIRE(m.params.size() == 3);
  const std::vector<std::string> keys{std::string(m.params[0].key), std::string(m.params[1].key),
                                      std::string(m.params[2].key)};
  CHECK(keys == std::vector<std::string>{"band_edges_m", "k", "period_us"});   // key byte order
  auto row = [&](std::size_t i) {
    const pl::ParamDecl& d = m.params[i];
    return std::vector<std::string>{std::string(d.key), std::string(d.type), std::string(d.unit),
                                    std::string(d.default_value), std::string(d.range),
                                    d.scope == pl::ParamScope::PLUGIN ? "PLUGIN" : "CLASS"};
  };
  CHECK(row(2) == std::vector<std::string>{"period_us", "array<int64>", "us", "", "[100000, 10000000]", "CLASS"});
  CHECK(row(1) == std::vector<std::string>{"k", "array<int64>", "", "", "[1, 5]", "CLASS"});
}

TEST_CASE("Action rules: J1, J2, layer and phase, STRICT and LENIENT, select contract, may_change", "[rrm][TST-RRM-002]") {
  SECTION("REQ-RRM-002 / -003: pending exists, k = -1, 6, 7 out of range (LENIENT)") {
    {
      RunSpec s = default_spec(300000);
      s.host.error_mode = ph::ErrorMode::LENIENT;
      s.tracks = {{.id = 1, .t_conf = 0}};
      std::vector<pl::ApiStatus> st;
      s.script.l1_confirmed = [&st](pl::L1Context& ctx, const sim::TrackView&) {
        pl::LookRequest q = explicit_req(1, 100000, 200000);
        st.push_back(ctx.request_look(q).status);   // OK
        st.push_back(ctx.request_look(q).status);   // ERR_PENDING_EXISTS
        REQUIRE(ctx.cancel_pending(1) == pl::ApiStatus::OK);
        for (std::int8_t k : {std::int8_t{6}, std::int8_t{7}}) {
          q.k = k;
          const pl::RequestResult r = ctx.request_look(q);
          st.push_back(r.status);
          if (r.status == pl::ApiStatus::OK) REQUIRE(ctx.cancel_pending(1) == pl::ApiStatus::OK);
        }
        q.k = -1;
        st.push_back(ctx.request_look(q).status);
      };
      s.script.l1_complete = [](pl::L1Context&, const sim::LookOutcome&, const pl::JobView&) {};
      Harness h(s);
      h.run();
      CHECK(st == std::vector<pl::ApiStatus>{pl::ApiStatus::OK, pl::ApiStatus::ERR_PENDING_EXISTS,
                                             pl::ApiStatus::ERR_OUT_OF_RANGE, pl::ApiStatus::ERR_OUT_OF_RANGE,
                                             pl::ApiStatus::ERR_OUT_OF_RANGE});
    }
  }
  SECTION("REQ-RRM-036: the default permissions and an explicit empty list") {
    RunSpec s = default_spec(300000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL3-v1"};
    const auto schema = cfg::Schema::load_embedded();
    REQUIRE(schema);
    const auto* permissions = schema->find("radar_control.policy_may_change");
    REQUIRE(permissions);
    REQUIRE(permissions->default_value);
    auto list = *permissions->default_value;
    bool allowed = true;
    SECTION("default") {}
    SECTION("empty") {
      list = sim::serial::TomlValue::array();
      allowed = false;
    }
    sim::serial::TomlValue config;
    config.set("radar_control", sim::serial::TomlValue::table()).set("policy_may_change", list);
    s.host.may_change = cfg::may_change_mask(config);
    s.host.error_mode = ph::ErrorMode::LENIENT;
    s.tracks = {{.id = 1, .t_conf = 0}, {.id = 2, .t_conf = 1000}};
    std::vector<pl::ApiStatus> st;
    s.script.l1_confirmed = [&st](pl::L1Context& ctx, const sim::TrackView& v) {
      pl::LookRequest q = explicit_req(v.id, 100000, 200000);
      q.k = 2;
      st.push_back(ctx.request_look(q).status);
    };
    s.script.l3_confirmed = [&st](pl::L3Context& ctx, const sim::TrackView& v) {
      if (v.id != 2) return;
      st.push_back(ctx.drop(1));
      st.push_back(ctx.reject(2));
    };
    Harness h(s);
    h.run();
    if (allowed) {
      // Rejection prevents the L1 callback for track 2.
      CHECK(st == std::vector<pl::ApiStatus>{pl::ApiStatus::OK, pl::ApiStatus::OK, pl::ApiStatus::OK});
      CHECK(h.count("W-PLG") == 0);
    } else {
      CHECK(st == std::vector<pl::ApiStatus>(4, pl::ApiStatus::ERR_NOT_PERMITTED));
      CHECK(h.count("W-PLG") == 4);
    }
  }
  SECTION("REQ-RRM-019: reject outside its confirm hook, submit_plan in WORK-CONSERVING") {
    RunSpec s = default_spec(300000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1", "ALG-EXT-TL3-v1"};
    s.host.may_change = mask({pl::MayChange::K, pl::MayChange::REJECT});
    s.host.error_mode = ph::ErrorMode::LENIENT;
    s.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000}};
    pl::ApiStatus r1 = pl::ApiStatus::OK, r2 = pl::ApiStatus::OK;
    s.script.l3_complete = [&r1](pl::L3Context& ctx, const sim::LookOutcome& o, const pl::JobView&) { r1 = ctx.reject(o.track_id); };
    s.script.l2_timer = [&r2](pl::L2Context& ctx, std::uint64_t) {
      const pl::PlanEntry e{1, 5000};
      r2 = ctx.submit_plan(std::span<const pl::PlanEntry>(&e, 1));
    };
    Harness h(s);
    h.enqueue(sim::core::make_item(sim::core::EventKind::PLUGIN_TIMER, 10, 1, 0, 0, static_cast<std::uint64_t>(pl::Layer::L2)));
    h.run();
    CHECK(r1 == pl::ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
    CHECK(r2 == pl::ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
    CHECK(h.count("TRACK_REJECT") == 0);
  }
  SECTION("REQ-RRM-020: STRICT stops at the microsecond of the failing action, LENIENT runs on") {
    for (const bool strict : {true, false}) {
      RunSpec s = default_spec(3000000);
      s.host.error_mode = strict ? ph::ErrorMode::STRICT : ph::ErrorMode::LENIENT;
      s.tracks = {{.id = 1, .t_conf = 0}};
      s.script.l1_init = [](pl::InitContext& ctx) { REQUIRE(ctx.set_timer(pl::Layer::L1, 1500000, 0) == pl::ApiStatus::OK); };
      s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView&) {
        REQUIRE(ctx.request_look(explicit_req(1, 2000000, 2500000)).status == pl::ApiStatus::OK);
      };
      s.script.l1_complete = [](pl::L1Context&, const sim::LookOutcome&, const pl::JobView&) {};
      s.script.l1_timer = [](pl::L1Context& ctx, std::uint64_t) {
        (void)ctx.request_look(explicit_req(1, 2100000, 2600000));   // ERR_PENDING_EXISTS at 1 500 000
      };
      Harness h(s);
      if (strict) {
        try {
          h.run();
          FAIL("STRICT run did not stop");
        } catch (const sim::core::RunAbort& e) {
          CHECK(e.error().cls == sim::core::ErrorClass::PLG);
          CHECK(e.error().t_us == 1500000);
          CHECK(e.error().rule == "PLUGIN_ERROR");
          CHECK(e.error().message.view() == "ALG-EXT-TL1-v1 on_timer: request_look returned ERR_PENDING_EXISTS");
        }
        CHECK(h.count("PLUGIN_ERROR") == 1);
        CHECK(h.rows("PLUGIN_ERROR")[0].reason == "ERR_PENDING_EXISTS");
        CHECK(h.rows("PLUGIN_ERROR")[0].tag == "on_timer:request_look");
        CHECK(h.trace.back().t == 1500000);   // last record at 1 500 000
      } else {
        h.run();
        CHECK(h.count("W-PLG") == 1);
        CHECK(h.job(1).state == JS::DONE);
      }
    }
  }
  SECTION("REQ-RRM-020: the message of the STRICT stop names the first refused action of the hook") {
    RunSpec s = default_spec(300000);
    s.tracks = {{.id = 1, .t_conf = 1000}};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView&) {
      CHECK(ctx.cancel_pending(1) == pl::ApiStatus::ERR_NO_PENDING);
      CHECK(ctx.request_look(explicit_req(1, 9000, 5000)).status == pl::ApiStatus::ERR_OUT_OF_RANGE);
    };
    Harness h(s);
    try {
      h.run();
      FAIL("STRICT run did not stop");
    } catch (const sim::core::RunAbort& e) {
      CHECK(e.error().rule == "PLUGIN_ERROR");
      CHECK(e.error().message.view() == "ALG-EXT-TL1-v1 on_track_confirmed: cancel_pending returned ERR_NO_PENDING");
    }
    REQUIRE(h.count("PLUGIN_ERROR") == 1);
    CHECK(h.rows("PLUGIN_ERROR")[0].reason == "ERR_NO_PENDING");
  }
  SECTION("REQ-RRM-021: select_next nullopt or a JobId outside the list is E-PLG in WORK-CONSERVING") {
    for (const bool outside : {false, true}) {
      RunSpec s = default_spec(300000);
      s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2S-v1"};
      s.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000}};
      s.script.l2_select = [outside](pl::L2SelectContext&, std::span<const pl::JobView>, Time) -> std::optional<JobId> {
        if (outside) return JobId{999};
        return std::nullopt;
      };
      Harness h(s);
      try {
        h.run();
        FAIL("run did not stop");
      } catch (const sim::core::RunAbort& e) {
        CHECK(e.error().cls == sim::core::ErrorClass::PLG);
        CHECK(e.error().t_us == 0);
      }
    }
  }
  SECTION("policy names (8.6.2)") {
    RunSpec s = default_spec(1000);
    s.plugins = {"ALG-EXT-TL1-v1"};
    {
      Harness h(s);   // the host creates the plugin objects at construction (CH02 Algorithm 2.6)
      CHECK(h.host().policy_name() == "TL1+EDF");
    }
    s.plugins = {"ALG-EXT-TL3-v1", "ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1"};   // list order does not matter
    {
      Harness h(s);
      CHECK(h.host().policy_name() == "TL1+TL2+TL3");
      CHECK(h.host().meta_of(0).alg_id == "ALG-EXT-TL1-v1");   // plugin index by lowest layer
      CHECK(h.host().meta_of(2).alg_id == "ALG-EXT-TL3-v1");
    }
  }
}

TEST_CASE("PLANNED: fixed starts from submit_plan in on_beam_idle (REQ-RRM-008)", "[rrm]") {
  RunSpec s = default_spec(1000000);
  s.rrm.timeline = rrm::TimelineVariant::PLANNED;
  s.host.error_mode = ph::ErrorMode::LENIENT;   // the first, conflicting plan is answered, not fatal
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2S-v1"};
  s.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000}};
  // The L2 never selects (intentional idle, allowed in PLANNED) and fixes every unfixed unstarted job 30 000 us after
  // its release; the first call also submits a plan that starts before the release (P2).
  s.script.l2_select = [](pl::L2SelectContext&, std::span<const pl::JobView>, Time) -> std::optional<JobId> {
    return std::nullopt;
  };
  std::vector<pl::ApiStatus> res;
  s.script.l2_idle = [&res](pl::L2Context& ctx, Time) {
    std::vector<pl::PlanEntry> plan;
    for (const pl::JobView& j : ctx.timeline().unstarted_jobs()) {
      if (j.fixed_start_us != kNoTime) continue;
      if (res.empty()) {   // the job itself and an unknown JobId: P0 at the second entry
        const pl::PlanEntry bad[2] = {{j.id, j.release_us + 30000}, {999, j.release_us + 60000}};
        res.push_back(ctx.submit_plan(bad));
      }
      plan.push_back({j.id, j.release_us + 30000});
    }
    if (!plan.empty()) res.push_back(ctx.submit_plan(plan));
  };
  Harness h(s);
  h.run();
  REQUIRE(res.size() >= 2);
  CHECK(res[0] == pl::ApiStatus::ERR_PLAN_CONFLICT);
  CHECK(res[1] == pl::ApiStatus::OK);
  const auto rej = h.rows("PLAN_REJECT");
  REQUIRE(rej.size() == 1);
  CHECK(rej[0].reason == "P0");
  CHECK(rej[0].job == 999);
  for (JobId id = 1; id <= 4; ++id) {
    INFO("JobId " << id);
    CHECK(h.job(id).start_us == h.job(id).release_us + 30000);   // every fixed job starts at its fixed start
  }
  CHECK(h.job(1).start_us == 30000);
  CHECK(h.job(5).release_us == 1000000);        // DEFER-MINREV: d_4 = 750 000 + T
  CHECK(h.job(5).fixed_start_us == 1030000);    // accepted: the check does not read T_end (P4 removed)
  CHECK(h.job(5).start_us == kNoTime);          // fixed past T_end: JOB_UNSERVED
  CHECK(h.count("JOB_UNSERVED") == 1);
}

TEST_CASE("REQ-RRM-012: the L2 key applies to host jobs too", "[rrm]") {
  RunSpec s = default_spec(1100000);
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1"};
  s.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 1000000, .dwells_per_frame = 4, .phase_us = 0};
  s.tracks = {{.id = 1, .t_conf = 0, .period_us = 100000}, {.id = 2, .t_conf = 0, .init_track = true, .host_looks = 2}};
  std::set<pl::JobKind> keyed;
  Time last_dispatch = kNoTime;
  JobId previous = 0;
  int comparisons = 0;
  s.script.l2_key = [&](const pl::ReadContext&, const pl::JobView& j, Time t) {
    if (t == last_dispatch) {
      CHECK(j.id > previous);
      ++comparisons;
    }
    previous = j.id;
    last_dispatch = t;
    keyed.insert(j.kind);
    if (j.kind == pl::JobKind::INIT || j.kind == pl::JobKind::CONFIRM) CHECK(j.track == 0);   // masked (8.6.4)
    return pl::DispatchKey{j.kind == pl::JobKind::SEARCH ? 1.0e9 : 0.0, 0.0};
  };
  Harness h(s);
  h.run();
  CHECK(comparisons > 0);
  CHECK(keyed.count(pl::JobKind::SEARCH) == 1);
  CHECK(keyed.count(pl::JobKind::INIT) == 1);
  CHECK(keyed.count(pl::JobKind::CONFIRM) == 1);
  CHECK(keyed.count(pl::JobKind::TRACK) == 1);
  // At every microsecond where a track or host job and a search job were both eligible, the search job waited.
  for (JobId a = 1; a <= h.rrm().jobs().size(); ++a) {
    const JobRecord& s1 = h.job(a);
    if (s1.kind != pl::JobKind::SEARCH || s1.start_us == kNoTime) continue;
    for (JobId b = 1; b <= h.rrm().jobs().size(); ++b) {
      const JobRecord& o = h.job(b);
      if (o.kind == pl::JobKind::SEARCH || o.start_us == kNoTime) continue;
      if (o.release_us <= s1.start_us && o.start_us >= s1.start_us) CHECK(o.start_us < s1.start_us);
    }
  }
  CHECK(h.job(1).kind == pl::JobKind::TRACK);   // JobIds 1 (track 1), 2 (INIT of track 2) start before the cells
  CHECK(h.job(1).start_us == 0);
}
