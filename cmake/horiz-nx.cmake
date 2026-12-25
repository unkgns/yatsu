# SPDX-License-Identifier: MIT
# CMake toolchain for Horizon OS on Nintendo Switch 1 (nx / libnx).
set(_yatsu_variant "nx")
set(_yatsu_dkp_toolchain "cmake/Switch.cmake")
set(_yatsu_dkp_lib "libnx")
include("${CMAKE_CURRENT_LIST_DIR}/horiz-common.cmake")
