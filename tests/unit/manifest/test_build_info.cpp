// SPDX-License-Identifier: MIT
// tests/unit/manifest/test_build_info.cpp: the generated header of CH02 2.10.2 (cmake/BuildInfo.cmake). Its values,
// copied as the run assembler does, give a manifest that passes the schema; O satisfies EQ-02-010; a git tree records
#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "generated/build_info.hpp"
#include "log/manifest.hpp"
#include "manifest_test_util.hpp"

namespace {

namespace lg = sim::log;
namespace bi = sim::build_info;

bool contains_token(std::string_view options, std::string_view token) {
  std::size_t pos = 0;
  while (pos <= options.size()) {
    const std::size_t end = std::min(options.find(' ', pos), options.size());
    if (options.substr(pos, end - pos) == token) return true;
    pos = end + 1;
  }
  return false;
}

}  // namespace

TEST_CASE("build_info.hpp: the constants give schema-valid tool and build members", "[manifest][build_info]") {
  mt::Tv006Request t;
  t.inputs->tool = {std::string(bi::kToolName), std::string(bi::kSpecVersion),
                    bi::kCodeHasTag ? std::optional<std::string>(bi::kCodeTag) : std::nullopt,
                    std::string(bi::kCodeCommit), bi::kCodeDirty};
  // build.* of CH12 12.7.1.
  lg::BuildInfo& b = t.inputs->build;
  b.config = std::string(bi::kBuildConfig);
  b.msc_full_ver = std::string(bi::kMscFullVer);
  b.windows_sdk = std::string(bi::kWindowsSdk);
  b.crt_link = std::string(bi::kCrtLink);
  b.compile_options = std::string(bi::kCompileOptions);
  b.cmake_version = std::string(bi::kCmakeVersion);
  b.generator = std::string(bi::kGenerator);
  const lg::ManifestResult r = lg::write_manifest(t.request(), mt::manifest_schema());
  INFO(r.bytes.substr(0, 1200));
  CHECK(r.schema_ok);
  CHECK(bi::kToolName == "PHAROS");
  CHECK(bi::kMscFullVer == std::to_string(_MSC_FULL_VER));
  CHECK(bi::kCrtLink == "STATIC");
  CHECK((bi::kBuildConfig == "Release" || bi::kBuildConfig == "Debug"));
  CHECK(bi::kCodeCommit.size() == 40);
}

TEST_CASE("build_info.hpp: O of EQ-02-010 holds the required tokens, no definitions and no forbidden token",
          "[manifest][build_info]") {
  const std::string_view o = bi::kCompileOptions;
  INFO(o);
  for (std::string_view req : {"/std:c++20", "/permissive-", "/utf-8", "/W4", "/EHsc", "/fp:precise", "/Zc:__cplusplus"}) {
    CHECK(contains_token(o, req));
  }
  if (bi::kBuildConfig == "Release") {
    CHECK(contains_token(o, "/O2"));
    CHECK(contains_token(o, "/MT"));
  }
  CHECK(o.find("/D") == std::string_view::npos);
  CHECK(o.find("/I") == std::string_view::npos);
  CHECK_FALSE(contains_token(o, "/fp:fast"));
  CHECK_FALSE(contains_token(o, "/GL"));
  CHECK(o.find("/arch:") == std::string_view::npos);
}

TEST_CASE("build_info.hpp: a git tree records a commit of that tree (CH02 2.10.2, CH12 12.7.1 tool.code.*)",
          "[manifest][build_info]") {
  // The tree this test was built from holds .git: the build records the commit at HEAD when it ran (git rev-parse
  // HEAD), never the zero commit of a tree without git information. HEAD may have moved since the build, so the
  // commit must be HEAD now or a commit HEAD has pointed at (the HEAD reflog). The git identity cases of
  // cmake/BuildInfo.cmake (ctest pu_manifest_build_info_options) check the tag and the dirty rule on a test repository.
  const mt::fs::path git = mt::fs::path(PILOT_REPO_ROOT_U8) / ".git";
  if (!PILOT_GIT_AVAILABLE || !mt::fs::is_directory(git)) {
    SUCCEED("checkout identity requires a metadata directory and a git executable");
    return;
  }
  const std::string_view commit = bi::kCodeCommit;
  INFO(commit);
  REQUIRE(commit.size() == 40);
  CHECK(commit.find_first_not_of("0123456789abcdef") == std::string_view::npos);
  CHECK(commit != "0000000000000000000000000000000000000000");
  // HEAD now: "ref: refs/heads/<branch>" and that ref (loose or packed), or a detached commit.
  std::string head = mt::read_file(git / "HEAD");
  while (!head.empty() && (head.back() == '\n' || head.back() == '\r')) head.pop_back();
  std::string head_commit = head;
  if (head.rfind("ref: ", 0) == 0) {
    const std::string ref = head.substr(5);
    head_commit = mt::read_file(git / mt::fs::path(ref));
    if (head_commit.empty()) {   // a packed ref: "<commit> <ref>" lines of packed-refs
      const std::string packed = mt::read_file(git / "packed-refs");
      const std::size_t at = packed.find(" " + ref + "\n");
      if (at != std::string::npos && at >= 40) head_commit = packed.substr(at - 40, 40);
    }
  }
  head_commit = head_commit.substr(0, 40);
  const std::string reflog = mt::read_file(git / "logs" / "HEAD");
  const bool in_reflog = reflog.find(" " + std::string(commit) + " ") != std::string::npos;
  CHECK((head_commit == commit || in_reflog));
  CHECK(bi::kCodeHasTag == !bi::kCodeTag.empty());
  mt::Tv006Request t;
  t.inputs->tool = {"PHAROS", std::string(bi::kSpecVersion),
                    bi::kCodeHasTag ? std::optional<std::string>(bi::kCodeTag) : std::nullopt, std::string(commit),
                    bi::kCodeDirty};
  CHECK(lg::exploratory_reasons(lg::build_manifest(t.request())) == std::vector<std::string>{"VALIDATION_VARIANT"});
}

TEST_CASE("build_info.hpp: a tree without git information and SOURCE_COMMIT is untagged and dirty", "[manifest][build_info]") {
  const mt::fs::path root(PILOT_REPO_ROOT_U8);
  if ((PILOT_GIT_AVAILABLE && mt::fs::exists(root / ".git")) || mt::fs::exists(root / "SOURCE_COMMIT")) {
    SUCCEED("the build has a source for its code identity");
    return;
  }
  CHECK(bi::kCodeCommit == "0000000000000000000000000000000000000000");
  CHECK_FALSE(bi::kCodeHasTag);
  CHECK(bi::kCodeTag.empty());
  CHECK(bi::kCodeDirty);
  mt::Tv006Request t;
  t.inputs->tool = {"PHAROS", std::string(bi::kSpecVersion), std::nullopt, std::string(bi::kCodeCommit), true};
  const sim::serial::Value m = lg::build_manifest(t.request());
  const std::vector<std::string> reasons = lg::exploratory_reasons(m);
  CHECK(reasons == std::vector<std::string>{"VALIDATION_VARIANT"});
}
