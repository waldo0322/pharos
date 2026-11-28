# SPDX-License-Identifier: MIT
# Spec CH02 2.10.5: replace CMake's default C++ flags. CMAKE_CXX_STANDARD and
# target_compile_options are not used, so the option string O (EQ-02-010) has no duplicates.
set(CMAKE_CXX_FLAGS "/DWIN32 /D_WINDOWS /std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus")
set(CMAKE_CXX_FLAGS_RELEASE "/O2 /Ob2 /DNDEBUG")
set(CMAKE_CXX_FLAGS_DEBUG "/Od /Zi /RTC1")
if(SIM_WERROR)
  string(APPEND CMAKE_CXX_FLAGS " /WX")
endif()
set(CMAKE_EXE_LINKER_FLAGS_RELEASE "/INCREMENTAL:NO")
