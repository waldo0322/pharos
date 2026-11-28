// SPDX-License-Identifier: MIT
// tools/regtool/main.cpp: the build tool sim_regtool (CH02 2.8.2 Algorithm 2.7, 2.10.2). Run by CMake in every
// build; it rewrites a generated file only when its bytes change.
//
//   sim_regtool --root <repository root> --out <generated folder> [--plugin <ALG ID>]...
//
// Paths are taken as arguments; on Windows wmain receives them as UTF-16, so non-ASCII folders work (CH02 2.10.4).
// Exit code 0 on success, 1 on any build error (each printed to stderr as "sim_regtool: <where>: <message>"), also
// for an internal error ("sim_regtool: internal error: <what>").
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "regtool.hpp"

namespace fs = std::filesystem;

namespace {

std::string narrow(const fs::path::string_type& s) {
  const std::u8string u = fs::path(s).u8string();
  return std::string(u.begin(), u.end());
}

int parse_args(const std::vector<fs::path::string_type>& args) {
  sim::regtool::BuildOptions o;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string a = narrow(args[i]);
    const bool has_value = i + 1 < args.size();
    if (a == "--root" && has_value) o.root = fs::path(args[++i]);
    else if (a == "--out" && has_value) o.out = fs::path(args[++i]);
    else if (a == "--plugin" && has_value) o.plugins.push_back(narrow(args[++i]));
    else {
      std::cerr << "sim_regtool: unknown or incomplete argument " << a << "\n"
                << "usage: sim_regtool --root <repository> --out <generated folder> [--plugin <ALG ID>]...\n";
      return 1;
    }
  }
  if (o.root.empty() || o.out.empty()) {
    std::cerr << "sim_regtool: --root and --out are required\n";
    return 1;
  }
  const sim::regtool::BuildResult r = sim::regtool::run_build(o);
  if (!r.problems.empty()) {
    for (const sim::regtool::Problem& p : r.problems) std::cerr << "sim_regtool: " << p.where << ": " << p.message << "\n";
    return 1;
  }
  std::cout << "sim_regtool: " << r.files << " registry files, " << r.entries << " entries, H_reg " << r.hash_hex << "\n";
  return 0;
}

int guarded(const std::vector<fs::path::string_type>& args) {
  try {
    return parse_args(args);
  } catch (const std::exception& e) {
    std::cerr << "sim_regtool: internal error: " << e.what() << "\n";
  } catch (...) {
    std::cerr << "sim_regtool: internal error\n";
  }
  return 1;
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
  std::vector<fs::path::string_type> args(argv + 1, argv + argc);
  return guarded(args);
}
#else
int main(int argc, char** argv) {
  std::vector<fs::path::string_type> args(argv + 1, argv + argc);
  return guarded(args);
}
#endif
