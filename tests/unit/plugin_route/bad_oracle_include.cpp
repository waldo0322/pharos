// SPDX-License-Identifier: MIT
// tests/unit/plugin_route/bad_oracle_include.cpp: must not compile. src/core/oracle_access.hpp is included only under
// src/control/plugin_host/ and src/app/ (CH02 2.3.1); reached from a plug-in translation unit (SIM_PLUGIN_TU) by a
// path relative to this file, its guard stops the compilation.
#include "../../../src/core/oracle_access.hpp"
