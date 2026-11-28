// SPDX-License-Identifier: MIT
// src/log/manifest.hpp (sim_log). The run manifest builder of INF-MANIFEST-v1 (CH12 12.7, CH02 Algorithm 2.8):
// the manifest object in the member order of the CH12 12.7.1 table (data-named maps in UTF-16 key order,
// CH12 12.2.3), the status rules of 12.7.5, Algorithm 12.3 (flags.exploratory), EQ-12-004 (manifest_digest), the
// check against the embedded schemas/manifest.schema.json before writing, and the CH12 12.2.3 text.
//
// FINALIZE (log/log_sink.hpp, CH12 Algorithm 12.1) calls the ManifestWriter that make_manifest_writer returns.
// The writer never throws for a manifest defect: a value the JSON writer refuses or a failed check switches the
// object to ABORT_IO / MANIFEST_SCHEMA, recomputes the digest and writes it once without a second check (CH12 12.7
// domain, CH02 2.8.7).
#pragma once

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/json.hpp"
#include "core/serial/schema.hpp"
#include "log/log_sink.hpp"
#include "log/manifest_inputs.hpp"

namespace sim::log {

inline constexpr std::string_view kManifestSchemaUrn = "urn:x-pharos:manifest:1.0";
inline constexpr std::string_view kManifestSchemaPath = "schemas/manifest.schema.json";
inline constexpr std::string_view kCampaignManifestSchemaPath = "schemas/campaign_manifest.schema.json";
// SHA-256 of JCS({}) (CH12 12.7.6): the configuration hashes of a run that never reached S2 or S3 (12.7.5).
inline constexpr std::string_view kEmptyObjectHash = "44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a";

// The manifest object for one FINALIZE request (CH12 12.7.1 members, 12.7.5 values), with flags.exploratory* of
// Algorithm 12.3 and manifest_digest of EQ-12-004. Not checked; non-finite numbers are left as they are.
serial::Value build_manifest(const ManifestRequest& req);

// Algorithm 12.3 over a manifest object (env, if present, is not read). Members that are missing or of another
// type count as absent.
std::vector<std::string> exploratory_reasons(const serial::Value& m);
// Sets flags.exploratory and flags.exploratory_reasons of m by Algorithm 12.3.
void apply_exploratory(serial::Value& m);
// EQ-12-004: SHA-256 of JCS(M without env and manifest_digest); empty when JCS refuses a value (see
// clear_unwritable).
std::string manifest_digest(const serial::Value& m);

// The writer pass of CH02 Algorithm 2.8 (2.8.7): every value the CH12 12.2.3 writer and JCS
// refuse (a non-finite number, CH02 2.4b.4; an integer with |v| >= 2^53; a string that is not UTF-8) is replaced by
// null, and every member whose name they refuse (not UTF-8, or equal to an earlier name of the same object) is
// removed, in written order (members in their order, elements ascending). Returns the RFC 6901 pointer of the first
// refusal, nullopt when m was writable as it was. Afterwards write_json and manifest_digest cannot fail on m.
// SPEC-GAP: the pointer of a refused member name is that of the member for a duplicate name and that of its object
// for a name that is not UTF-8 (a pointer holding that name could not be written as run.stop.message).
std::optional<std::string> clear_unwritable(serial::Value& m);

// The tail of CH02 Algorithm 2.8 on a built object: the writer pass (clear_unwritable), the schema check and the
// owner condition the schema does not express (a models[].adr element EXT:<label> only in an ALG-EXT- entry, CH02
// 2.8.1), on a failure of any the switch to ABORT_IO / MANIFEST_SCHEMA with the digest recomputed, then the CH12 12.2.3
// text.
// A refusal is reported before the schema check runs (CH02 2.8.7), whatever the place of
// a schema failure. Never throws for a manifest defect. t_end_us: T_end of the run, the run.stop.t_us of a stop
// raised here when no earlier stop exists and the run reached SCENARIO_END (status OK); -1 otherwise (CH02 2.8.7).
ManifestResult finish_manifest(serial::Value m, const serial::JsonSchema& schema, Time t_end_us);

// build_manifest + finish_manifest.
ManifestResult write_manifest(const ManifestRequest& req, const serial::JsonSchema& schema);

// Called at finalisation, before the object is built, to fill env.wall_end_utc, env.wall_s and env.mxcsr_end
// (CH02 Algorithm 2.8 "at finalisation"); run_one supplies it with the platform layer. May be empty.
using EnvEnd = std::function<void(EnvInputs&)>;
// The ManifestWriter of LogSink (log/log_sink.hpp) for one run.
ManifestWriter make_manifest_writer(serial::JsonSchema schema, EnvEnd env_end = {});

// The compiled embedded schemas (generated/schema_blob.cpp). Each path is parsed and compiled once per process; every
// later call returns a copy of that schema (copies share the immutable compiled form), also from several threads at
// once. nullopt (and *error) when the file is missing or does not compile.
std::optional<serial::JsonSchema> load_embedded_schema(std::string_view path, std::string* error = nullptr);

// The tool and build members (CH12 12.7.1; the campaign manifest uses the same, 12.10.2).
serial::Value tool_json(const ToolInfo& t);
serial::Value build_json(const BuildInfo& b);

// EQ-12-013: K_0 = X without run.master_seed and run.index, as prune patterns.
std::vector<std::string> result_key_exclusions(std::span<const std::string> x);
// SHA-256(JCS(prune(J(C), K_0))) of config.resolved.
std::string result_keys_hash(const serial::Value& resolved, std::span<const std::string> k0);

}  // namespace sim::log
