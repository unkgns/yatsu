# SPDX-License-Identifier: MIT
# Shared Horizon OS (devkitPro) toolchain setup included by horiz-nx.cmake and horiz-ounce.cmake.
cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED ENV{DEVKITPRO} OR "$ENV{DEVKITPRO}" STREQUAL "")
    message(FATAL_ERROR "DEVKITPRO environment variable must be set (e.g. export DEVKITPRO=/opt/devkitpro)")
endif()

set(YATSU_HORIZ_VARIANT "${_yatsu_variant}" CACHE STRING "Horizon variant (nx, ounce, or mirror)" FORCE)

include("$ENV{DEVKITPRO}/${_yatsu_dkp_toolchain}")

get_filename_component(_yatsu_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT DEFINED YATSU_DKP_OVERLAY)
    if(EXISTS "${_yatsu_root}/build/dkp-overlay/${_yatsu_dkp_lib}/lib/${_yatsu_dkp_lib}.a")
        set(YATSU_DKP_OVERLAY "${_yatsu_root}/build/dkp-overlay" CACHE PATH "Patched devkitPro overlay directory (empty for stock)")
    else()
        set(YATSU_DKP_OVERLAY "" CACHE PATH "Patched devkitPro overlay directory (empty for stock)")
    endif()
endif()

if(YATSU_DKP_OVERLAY)
    set(_yatsu_dkp_lib_a "${YATSU_DKP_OVERLAY}/${_yatsu_dkp_lib}/lib/${_yatsu_dkp_lib}.a")
    set(_yatsu_sysbase_a "${YATSU_DKP_OVERLAY}/sysbase/libsysbase.a")
    if(NOT EXISTS "${_yatsu_dkp_lib_a}" OR NOT EXISTS "${_yatsu_sysbase_a}")
        message(FATAL_ERROR
            "YATSU_DKP_OVERLAY='${YATSU_DKP_OVERLAY}' is missing ${_yatsu_dkp_lib}/lib/${_yatsu_dkp_lib}.a or sysbase/libsysbase.a.\n"
            "Run tools/dkp-overlay/build.sh or pass -DYATSU_DKP_OVERLAY= to use stock devkitPro.")
    endif()
    set(NX_ROOT "${YATSU_DKP_OVERLAY}/${_yatsu_dkp_lib}")
    set(NX_DEFAULT_ICON "${NX_ROOT}/default_icon.jpg" CACHE FILEPATH "" FORCE)
    if(EXISTS "${YATSU_DKP_OVERLAY}/sysbase/include")
        include_directories(BEFORE SYSTEM "${YATSU_DKP_OVERLAY}/sysbase/include")
    endif()
endif()
