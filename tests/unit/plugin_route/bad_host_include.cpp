// SPDX-License-Identifier: MIT
// tests/unit/plugin_route/bad_host_include.cpp: must not compile. A plug-in translation unit includes the public API
// (include/pharos/) and the sim_base headers only (CH02 2.1.3, 2.3.1); the sim_core header core/services.hpp is under
// no include root of a plug-in target (cmake/SimPlugins.cmake), so the include below finds no file.
#include "core/services.hpp"
