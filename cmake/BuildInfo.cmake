# SPDX-License-Identifier: MIT
# cmake/BuildInfo.cmake: generated/build_info.hpp of spec CH02 2.10.2, the constants of the executable for manifest
# tool.* and build.* (CH12 12.7.1) and --version (CH02 2.5.6).
#
# Included at configure time, it computes the values CMake knows (specification version, build configuration, the
# compile option string O of EQ-02-010 and its check, CRT link, Windows SDK, CMake version, generator) into
# generated/build_info_config.cmake and adds the target pharos_build_info, which runs this file in script mode on
# every build. Script mode determines the code identity (git, else the SOURCE_COMMIT file, else the "no git
# information" values) and rewrites generated/build_info.hpp only when its text changes.
#
#   cmake -DBI_CONFIG=generated/build_info_config.cmake -P <this file>   generate (working directory: build folder)
#   cmake -DBI_SELFTEST=ON -P <this file>                                 CH02 TV-ARC-008 cases of the O rule, further
#                                                                         O cases and the code identity cases

if(CMAKE_SCRIPT_MODE_FILE)
  cmake_policy(VERSION 3.25)   # script mode starts without the project's policies (IN_LIST needs CMP0057)
endif()

# --- the compile option string O (CH02 2.10.5, EQ-02-010) ----------------------------------------------------------

# O from a token list: '-' at the start becomes '/'. Dropped: /D, /I and /external:I with their value (definitions
# and paths, REQ-LOG-017), whether the value is attached or the next token, and /Qvec-report:<n>, which
# SIM_VEC_REPORT=ON adds and O leaves out (CH02 2.10.5).
function(pharos_canonical_options out_var)
  set(_o "")
  set(_skip_value OFF)
  foreach(_t IN LISTS ARGN)
    if(_t STREQUAL "")
      continue()
    endif()
    if(_skip_value)
      set(_skip_value OFF)
      continue()
    endif()
    string(REGEX REPLACE "^-" "/" _t "${_t}")
    if(_t STREQUAL "/D" OR _t STREQUAL "/I" OR _t STREQUAL "/external:I")
      set(_skip_value ON)
      continue()
    endif()
    if(_t MATCHES "^/D" OR _t MATCHES "^/I" OR _t MATCHES "^/external:I" OR _t MATCHES "^/Qvec-report")
      continue()
    endif()
    list(APPEND _o "${_t}")
  endforeach()
  set(${out_var} "${_o}" PARENT_SCOPE)
endfunction()

# EQ-02-010: the required tokens of the configuration that are missing and the forbidden tokens present.
function(pharos_check_options options config missing_var forbidden_var)
  set(_req /std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus)
  if(config STREQUAL "Release")
    list(APPEND _req /O2 /MT)
  endif()
  set(_missing "")
  foreach(_r IN LISTS _req)
    if(NOT _r IN_LIST options)
      list(APPEND _missing "${_r}")
    endif()
  endforeach()
  set(_forb /fp:fast /fp:contract /fp:strict /fp:except /Qpar /Qfast_transcendentals /openmp /openmp:llvm
            /openmp:experimental /GL /MD /MDd)
  set(_found "")
  foreach(_t IN LISTS options)
    if(_t IN_LIST _forb OR _t MATCHES "^/arch:" OR _t MATCHES "^/favor:")
      list(APPEND _found "${_t}")
    endif()
  endforeach()
  set(${missing_var} "${_missing}" PARENT_SCOPE)
  set(${forbidden_var} "${_found}" PARENT_SCOPE)
endfunction()

# The CRT option of a CMAKE_MSVC_RUNTIME_LIBRARY value for one configuration (CMake's default when empty).
function(pharos_crt_option out_var runtime config)
  if(runtime STREQUAL "")
    set(runtime "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
  endif()
  if(config STREQUAL "Debug")
    string(REPLACE "$<$<CONFIG:Debug>:Debug>" "Debug" runtime "${runtime}")
  else()
    string(REPLACE "$<$<CONFIG:Debug>:Debug>" "" runtime "${runtime}")
  endif()
  if(runtime STREQUAL "MultiThreaded")
    set(_opt /MT)
  elseif(runtime STREQUAL "MultiThreadedDebug")
    set(_opt /MTd)
  elseif(runtime STREQUAL "MultiThreadedDLL")
    set(_opt /MD)
  elseif(runtime STREQUAL "MultiThreadedDebugDLL")
    set(_opt /MDd)
  else()
    message(FATAL_ERROR "BuildInfo: CMAKE_MSVC_RUNTIME_LIBRARY value not understood: ${runtime}")
  endif()
  set(${out_var} "${_opt}" PARENT_SCOPE)
endfunction()

# A C++ string literal body (backslash and quote escaped).
function(pharos_cpp_escape out_var text)
  string(REPLACE "\\" "\\\\" text "${text}")
  string(REPLACE "\"" "\\\"" text "${text}")
  set(${out_var} "${text}" PARENT_SCOPE)
endfunction()

# True when text is a commit ID as CH02 2.10.2 and the manifest schema require it: 40 lower-case hexadecimal digits.
function(pharos_is_commit_id out_var text)
  string(LENGTH "${text}" _n)
  if(_n EQUAL 40 AND text MATCHES "^[0-9a-f]+$")
    set(${out_var} TRUE PARENT_SCOPE)
  else()
    set(${out_var} FALSE PARENT_SCOPE)
  endif()
endfunction()

# Code identity of the source tree at root (CH02 2.10.2): git when root holds .git, else the SOURCE_COMMIT file (two
# LF-terminated lines: the commit of the public tag and the tag name v<s>; dirty false), else the "no git information"
# values: 40 zeros, no tag, dirty. A commit that is not 40 lower-case hexadecimal digits
# counts as no information (SPEC-GAP: the spec does not say what a malformed SOURCE_COMMIT means; such a build is
# reported with unknown identity rather than failing every run's manifest at /tool/code/commit).
# SPEC-GAP: the spec does not define when a source tree "has git information"; it counts as a git checkout only when
# its root holds .git itself, so a tree that sits inside another repository does not report that repository's commit.
function(pharos_code_identity root commit_var has_tag_var tag_var dirty_var)
  set(_commit "")
  set(_has_tag 0)
  set(_tag "")
  set(_dirty 1)
  set(_source "")
  # The result variable must not exist before find_program: a normal variable of that name, even an empty one, makes
  # find_program return without searching (policy CMP0125, CMake 3.21 and later), and the build would record no
  # git information. NO_CACHE keeps the result out of the cache, so every run searches PATH again. (The function runs
  # in script mode only, which has no cache.)
  unset(_pharos_git)
  if(EXISTS "${root}/.git")
    find_program(_pharos_git NAMES git NO_CACHE)
    if(NOT _pharos_git)
      message(WARNING "BuildInfo: ${root} holds .git but no git program was found on PATH; the build reports no git "
                      "information (commit 0 x 40, untagged, dirty)")
    endif()
  endif()
  set(_git "${_pharos_git}")
  if(_git)
    set(_source "git")
    execute_process(COMMAND "${_git}" -C "${root}" rev-parse HEAD
                    OUTPUT_VARIABLE _commit OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _rc ERROR_QUIET)
    if(NOT _rc EQUAL 0)
      set(_commit "")
    endif()
    execute_process(COMMAND "${_git}" -C "${root}" describe --tags --exact-match HEAD
                    OUTPUT_VARIABLE _tag OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _rc ERROR_QUIET)
    if(_rc EQUAL 0 AND NOT _tag STREQUAL "")
      set(_has_tag 1)
    else()
      set(_tag "")
    endif()
    # --no-optional-locks: the status call must not rewrite the index of a tree that other processes use.
    execute_process(COMMAND "${_git}" --no-optional-locks -C "${root}" status --porcelain=v1 --untracked-files=no
                    OUTPUT_VARIABLE _status RESULT_VARIABLE _rc ERROR_QUIET)
    if(_rc EQUAL 0 AND _status STREQUAL "")
      set(_dirty 0)
    endif()
  elseif(EXISTS "${root}/SOURCE_COMMIT")
    set(_source "SOURCE_COMMIT")
    file(STRINGS "${root}/SOURCE_COMMIT" _lines LIMIT_COUNT 2)
    list(LENGTH _lines _n)
    if(_n GREATER_EQUAL 1)
      list(GET _lines 0 _commit)
      string(STRIP "${_commit}" _commit)
    endif()
    if(_n GREATER_EQUAL 2)
      list(GET _lines 1 _tag)
      string(STRIP "${_tag}" _tag)
      if(NOT _tag STREQUAL "")
        set(_has_tag 1)
      endif()
    endif()
    set(_dirty 0)
  endif()
  pharos_is_commit_id(_valid "${_commit}")
  if(NOT _valid)
    if(NOT _source STREQUAL "")
      message(WARNING "BuildInfo: the ${_source} commit '${_commit}' is not 40 lower-case hexadecimal digits; "
                      "the build reports no git information (commit 0 x 40, untagged, dirty)")
    endif()
    set(_commit "0000000000000000000000000000000000000000")
    set(_has_tag 0)
    set(_tag "")
    set(_dirty 1)
  endif()
  set(${commit_var} "${_commit}" PARENT_SCOPE)
  set(${has_tag_var} "${_has_tag}" PARENT_SCOPE)
  set(${tag_var} "${_tag}" PARENT_SCOPE)
  set(${dirty_var} "${_dirty}" PARENT_SCOPE)
endfunction()

# --- script mode -----------------------------------------------------------------------------------------------------

if(CMAKE_SCRIPT_MODE_FILE)
  if(BI_SELFTEST)
    # CH02 TV-ARC-008: input token sequence, configuration, expected O, expected missing, expected forbidden.
    set(_base /DWIN32 /D_WINDOWS /std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus)
    set(_rel ${_base} /O2 /Ob2 /DNDEBUG /MT)
    set(_rel_o "/std:c++20;/permissive-;/utf-8;/W4;/EHsc;/fp:precise;/Zc:__cplusplus;/O2;/Ob2;/MT")
    set(_dash "")
    foreach(_t IN LISTS _rel)
      string(REGEX REPLACE "^/" "-" _t "${_t}")
      list(APPEND _dash "${_t}")
    endforeach()
    set(_md ${_rel})
    list(TRANSFORM _md REPLACE "^/MT$" "/MD")
    set(_fail 0)
    # One case: name, configuration, expected O, expected missing, expected forbidden, then the input tokens.
    function(_bi_case name cfg exp_o exp_missing exp_forbidden)
      pharos_canonical_options(_o ${ARGN})
      pharos_check_options("${_o}" "${cfg}" _missing _forbidden)
      if(NOT "${_o}" STREQUAL "${exp_o}" OR NOT "${_missing}" STREQUAL "${exp_missing}" OR
         NOT "${_forbidden}" STREQUAL "${exp_forbidden}")
        message(SEND_ERROR "O case ${name}: O=[${_o}] missing=[${_missing}] forbidden=[${_forbidden}]")
        set(_fail 1 PARENT_SCOPE)
      endif()
    endfunction()
    _bi_case(release Release "${_rel_o}" "" "" ${_rel})
    _bi_case(dash Release "${_rel_o}" "" "" ${_dash})
    _bi_case(fp_fast Release "${_rel_o};/fp:fast" "" "/fp:fast" ${_rel} /fp:fast)
    _bi_case(arch Release "${_rel_o};/arch:AVX2" "" "/arch:AVX2" ${_rel} /arch:AVX2)
    _bi_case(md Release "/std:c++20;/permissive-;/utf-8;/W4;/EHsc;/fp:precise;/Zc:__cplusplus;/O2;/Ob2;/MD" "/MT"
             "/MD" ${_md})
    _bi_case(debug Debug "/std:c++20;/permissive-;/utf-8;/W4;/EHsc;/fp:precise;/Zc:__cplusplus;/Od;/MTd;/Zi;/RTC1" ""
             "" /std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus /Od /MTd /Zi /RTC1)
    # Further cases of the O rule: the win-publish option (CH02 2.10.5) and definitions or paths given as two tokens.
    _bi_case(vec_report Release "${_rel_o}" "" "" ${_base} /Qvec-report:2 /O2 /Ob2 /DNDEBUG /MT)
    _bi_case(split_values Release "${_rel_o}" "" "" ${_rel} /D "NAME=a b" /I C:/some/abs/path /external:I C:/x
             -D OTHER=1 -I include)

    # Code identity (CH02 2.10.2) of trees with a SOURCE_COMMIT file (content) or without one (no content): case
    # name, file content, expected commit, has tag, tag, dirty. The trees are made under the working directory.
    set(_c40 "0123456789abcdef0123456789abcdef01234567")
    set(_zero "0000000000000000000000000000000000000000")
    function(_bi_identity_case name content exp_commit exp_has_tag exp_tag exp_dirty)
      set(_root "${CMAKE_CURRENT_BINARY_DIR}/bi_selftest/${name}")
      file(REMOVE_RECURSE "${_root}")
      file(MAKE_DIRECTORY "${_root}")
      if(NOT content STREQUAL "")
        file(WRITE "${_root}/SOURCE_COMMIT" "${content}")
      endif()
      pharos_code_identity("${_root}" _commit _has_tag _tag _dirty)
      if(NOT _commit STREQUAL exp_commit OR NOT _has_tag EQUAL exp_has_tag OR NOT _tag STREQUAL exp_tag OR
         NOT _dirty EQUAL exp_dirty)
        message(SEND_ERROR "identity ${name}: commit=${_commit} has_tag=${_has_tag} tag=[${_tag}] dirty=${_dirty}")
        set(_fail 1 PARENT_SCOPE)
      endif()
    endfunction()
    _bi_identity_case(two_lines "${_c40}\nv0.2.0\n" "${_c40}" 1 "v0.2.0" 0)
    _bi_identity_case(one_line "${_c40}\n" "${_c40}" 0 "" 0)
    _bi_identity_case(crlf "${_c40}\r\nv0.2.0\r\n" "${_c40}" 1 "v0.2.0" 0)
    _bi_identity_case(short_commit "abc123\nv0.2.0\n" "${_zero}" 0 "" 1)
    _bi_identity_case(upper_case "0123456789ABCDEF0123456789abcdef01234567\nv0.2.0\n" "${_zero}" 0 "" 1)
    _bi_identity_case(no_file "" "${_zero}" 0 "" 1)

    # Code identity of git trees (CH02 2.10.2, CH12 12.7.1 tool.code.*): a repository made here. After a commit:
    # that commit, no tag, clean; an untracked file leaves it clean; a tag on HEAD gives the tag; a changed tracked
    # file makes it dirty. A repository without a commit has no git information. The trees are given to
    # pharos_code_identity relative to the working directory (the build folder), as the build gives the source tree.
    set(_git_cases 0)
    unset(_st_git)
    find_program(_st_git NAMES git NO_CACHE)
    if(_st_git)
      function(_bi_git_case name tree exp_commit exp_has_tag exp_tag exp_dirty)
        pharos_code_identity("${tree}" _commit _has_tag _tag _dirty)
        if(NOT _commit STREQUAL exp_commit OR NOT _has_tag EQUAL exp_has_tag OR NOT _tag STREQUAL exp_tag OR
           NOT _dirty EQUAL exp_dirty)
          message(SEND_ERROR "git identity ${name}: commit=${_commit} has_tag=${_has_tag} tag=[${_tag}] dirty=${_dirty}"
                             " (expected ${exp_commit} ${exp_has_tag} [${exp_tag}] ${exp_dirty})")
          set(_fail 1 PARENT_SCOPE)
        endif()
      endfunction()
      set(_tree "bi_selftest/git_tree")
      file(REMOVE_RECURSE "${_tree}")
      file(MAKE_DIRECTORY "${_tree}")
      # One tracked file in a fixed, clean repository. Exercise the read-only
      # identity commands without requiring a committer, hooks, or Git writes.
      set(_fixture "${CMAKE_CURRENT_LIST_DIR}/../tests/unit/manifest/build_info_fixture.zip")
      file(ARCHIVE_EXTRACT INPUT "${_fixture}" DESTINATION "${_tree}")
      execute_process(COMMAND "${_st_git}" -C "${_tree}" rev-parse HEAD OUTPUT_VARIABLE _head
                      OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _rc ERROR_QUIET)
      pharos_is_commit_id(_head_ok "${_head}")
      if(NOT _rc EQUAL 0 OR NOT _head_ok OR _head STREQUAL _zero)
        message(SEND_ERROR "git identity: the test repository has no commit (${_rc}, ${_head})")
        set(_fail 1)
      endif()
      _bi_git_case(committed "${_tree}" "${_head}" 0 "" 0)
      file(WRITE "${_tree}/untracked.txt" "u\n")
      _bi_git_case(untracked_only "${_tree}" "${_head}" 0 "" 0)
      file(WRITE "${_tree}/.git/refs/tags/v9.8.7" "${_head}\n")
      _bi_git_case(tagged "${_tree}" "${_head}" 1 "v9.8.7" 0)
      file(WRITE "${_tree}/a.txt" "changed\n")
      _bi_git_case(changed "${_tree}" "${_head}" 1 "v9.8.7" 1)
      set(_empty "bi_selftest/git_empty")
      file(REMOVE_RECURSE "${_empty}")
      file(MAKE_DIRECTORY "${_empty}")
      file(ARCHIVE_EXTRACT INPUT "${_fixture}" DESTINATION "${_empty}")
      file(REMOVE "${_empty}/.git/refs/heads/main" "${_empty}/.git/index")
      _bi_git_case(no_commit "${_empty}" "${_zero}" 0 "" 1)
      set(_git_cases 5)
    else()
      message(WARNING "build-info self-test: no git program on PATH; the git identity cases did not run")
    endif()

    file(REMOVE_RECURSE "${CMAKE_CURRENT_BINARY_DIR}/bi_selftest")
    if(_fail)
      message(FATAL_ERROR "build-info self-test failed")
    endif()
    message(STATUS "build-info self-test: TV-ARC-008 (6 cases), 2 further O cases, 6 identity cases and "
                   "${_git_cases} git identity cases pass")
    return()
  endif()

  if(NOT BI_CONFIG)
    message(FATAL_ERROR "BuildInfo: -DBI_CONFIG=<config file> is required")
  endif()
  include("${BI_CONFIG}")

  pharos_code_identity("${BI_SOURCE_ROOT}" _commit _has_tag _tag _dirty)
  pharos_cpp_escape(_tag_e "${_tag}")
  set(_bool_has_tag false)
  if(_has_tag)
    set(_bool_has_tag true)
  endif()
  set(_bool_dirty false)
  if(_dirty)
    set(_bool_dirty true)
  endif()
  set(_text "// SPDX-License-Identifier: MIT
// generated/build_info.hpp: generated by cmake/BuildInfo.cmake on every build and rewritten only when this text
// changes; do not edit. Constants of the executable for manifest tool.* and build.* (CH12 12.7.1) and --version
// (CH02 2.5.6). Only sim_app translation units include it (CH02 2.10.2); the run assembler copies the values into
// sim::log::ManifestInputs (tool, build) at run start.
#pragma once

#include <string_view>

#define PHAROS_BUILD_INFO_STR2(x) #x
#define PHAROS_BUILD_INFO_STR(x) PHAROS_BUILD_INFO_STR2(x)

namespace sim::build_info {

inline constexpr std::string_view kToolName = \"PHAROS\";
inline constexpr std::string_view kProgramVersion = \"${BI_PROGRAM_VERSION}\";
inline constexpr std::string_view kSpecVersion = \"${BI_SPEC_VERSION}\";
inline constexpr bool kCodeHasTag = ${_bool_has_tag};          // false: tool.code.tag is null
inline constexpr std::string_view kCodeTag = \"${_tag_e}\";
inline constexpr std::string_view kCodeCommit = \"${_commit}\";
inline constexpr bool kCodeDirty = ${_bool_dirty};
inline constexpr std::string_view kBuildConfig = \"${BI_BUILD_CONFIG}\";
inline constexpr std::string_view kMscFullVer = PHAROS_BUILD_INFO_STR(_MSC_FULL_VER);
inline constexpr std::string_view kWindowsSdk = \"${BI_WINDOWS_SDK}\";
inline constexpr std::string_view kCrtLink = \"${BI_CRT_LINK}\";
inline constexpr std::string_view kCompileOptions = \"${BI_COMPILE_OPTIONS}\";
inline constexpr std::string_view kCmakeVersion = \"${BI_CMAKE_VERSION}\";
inline constexpr std::string_view kGenerator = \"${BI_GENERATOR}\";

}  // namespace sim::build_info
")
  set(_out "${BI_OUTPUT}")
  set(_old "")
  if(EXISTS "${_out}")
    file(READ "${_out}" _old)
  endif()
  if(NOT _old STREQUAL _text)
    file(WRITE "${_out}" "${_text}")
  endif()
  return()
endif()

# --- configure mode (included from cmake/units/manifest.cmake) ------------------------------------------------------

if(TARGET pharos_build_info)
  return()
endif()

# CH02 2.10.2: the specification version comes from the cache variable PHAROS_SPEC_VERSION, overridable at configure
# time.
set(PHAROS_SPEC_VERSION "1.0.0" CACHE STRING "specification version implemented (manifest tool.spec_version)")

set(_bi_config "${CMAKE_BUILD_TYPE}")
if(NOT _bi_config STREQUAL "Debug")
  set(_bi_config "Release")
endif()
string(TOUPPER "${_bi_config}" _bi_cfg_upper)
pharos_crt_option(_bi_crt "${CMAKE_MSVC_RUNTIME_LIBRARY}" "${_bi_config}")
separate_arguments(_bi_tokens WINDOWS_COMMAND "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${_bi_cfg_upper}}")
pharos_canonical_options(_bi_o ${_bi_tokens} ${_bi_crt})
pharos_check_options("${_bi_o}" "${_bi_config}" _bi_missing _bi_forbidden)
if(_bi_missing OR _bi_forbidden)
  message(FATAL_ERROR "EQ-02-010: compile options [${_bi_o}] miss [${_bi_missing}] and hold forbidden [${_bi_forbidden}]")
endif()
string(REPLACE ";" " " _bi_o_text "${_bi_o}")
if(_bi_crt MATCHES "^/MD")
  set(_bi_crt_link "DYNAMIC")
else()
  set(_bi_crt_link "STATIC")
endif()

if(CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION)
  set(_bi_sdk "${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")
else()
  # Ninja under the developer shell: the environment of vcvarsall.bat (CH02 2.10.1) names the SDK.
  set(_bi_sdk "$ENV{WindowsSDKVersion}")
  string(REGEX REPLACE "[\\\\/]+$" "" _bi_sdk "${_bi_sdk}")
endif()
if(_bi_sdk STREQUAL "")
  set(_bi_sdk "unknown")
endif()

# The script runs in the build folder with the tree given relative to it when the build folder lies inside the
# tree, so the command line stays ASCII (CH02 2.10.4).
file(RELATIVE_PATH _bi_root_rel "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}")
if(_bi_root_rel STREQUAL "")
  set(_bi_root_rel ".")
endif()
if(NOT _bi_root_rel MATCHES "^[./]*$")
  set(_bi_root_rel "${CMAKE_SOURCE_DIR}")
endif()
set(_bi_script "${_bi_root_rel}/cmake/BuildInfo.cmake")

file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
pharos_cpp_escape(_bi_o_e "${_bi_o_text}")
file(WRITE "${CMAKE_BINARY_DIR}/generated/build_info_config.cmake"
"# generated by cmake/BuildInfo.cmake at configure time; read by its script mode
set(BI_PROGRAM_VERSION \"${pharos_VERSION}\")
set(BI_SPEC_VERSION \"${PHAROS_SPEC_VERSION}\")
set(BI_BUILD_CONFIG \"${_bi_config}\")
set(BI_WINDOWS_SDK \"${_bi_sdk}\")
set(BI_CRT_LINK \"${_bi_crt_link}\")
set(BI_COMPILE_OPTIONS \"${_bi_o_e}\")
set(BI_CMAKE_VERSION \"${CMAKE_VERSION}\")
set(BI_GENERATOR \"${CMAKE_GENERATOR}\")
set(BI_SOURCE_ROOT \"${_bi_root_rel}\")
set(BI_OUTPUT \"generated/build_info.hpp\")
")

set(PHAROS_BUILD_INFO_INCLUDE_DIR "${CMAKE_BINARY_DIR}")   # #include "generated/build_info.hpp"
set(PHAROS_BUILD_INFO_SCRIPT "${_bi_script}")              # relative to CMAKE_BINARY_DIR
execute_process(COMMAND "${CMAKE_COMMAND}" -DBI_CONFIG=generated/build_info_config.cmake -P "${_bi_script}"
                WORKING_DIRECTORY "${CMAKE_BINARY_DIR}" RESULT_VARIABLE _bi_rc)
if(NOT _bi_rc EQUAL 0)
  message(FATAL_ERROR "BuildInfo: generating generated/build_info.hpp failed (${_bi_rc})")
endif()
add_custom_target(pharos_build_info ALL
  COMMAND "${CMAKE_COMMAND}" -DBI_CONFIG=generated/build_info_config.cmake -P "${_bi_script}"
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
  BYPRODUCTS "${CMAKE_BINARY_DIR}/generated/build_info.hpp"
  COMMENT "BuildInfo: generated/build_info.hpp"
  VERBATIM)
