# SPDX-License-Identifier: MIT
# Extension registrations. SOURCES are relative to src/plugins/<name>/ here and to
# <folder>/<name>/ in a policy folder's policies.cmake. Use SIM_PLUGIN_ROOT for test paths.
sim_add_plugin(NAME ext_classfp ALG_ID ALG-EXT-CLASSFP-v1 SOURCES ext_classfp.cpp)
