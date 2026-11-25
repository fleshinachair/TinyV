# Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
# SPDX-License-Identifier: GPL-3.0-only
# Cross toolchain for the Ableton Move (AArch64 Cortex-A72, glibc).
#   GCC:  sudo apt install g++-aarch64-linux-gnu      (default below)
#   Zig:  cmake ... -DTINYV_USE_ZIG=ON                (zig c++ -target aarch64-linux-gnu.2.28, no sysroot needed)
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

option(TINYV_USE_ZIG "Cross-compile with zig c++ instead of aarch64-linux-gnu-g++" OFF)
if(TINYV_USE_ZIG)
  set(CMAKE_CXX_COMPILER zig c++ -target aarch64-linux-gnu.2.28)
  set(CMAKE_CXX_FLAGS_INIT "-mcpu=cortex_a72")
else()
  set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
  set(CMAKE_CXX_FLAGS_INIT "-mcpu=cortex-a72")
endif()
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
