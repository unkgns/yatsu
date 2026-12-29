cmake_minimum_required(VERSION 3.24)
project(yatsu LANGUAGES C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON
    CACHE BOOL "Enable link-time optimization (LTO)")

if(NOT NINTENDO_SWITCH AND NOT YATSU_HORIZ_VARIANT STREQUAL "mirror")
    message(FATAL_ERROR
        "Yatsu top-level build targets Horizon OS (or the aarch64-linux mirror).\n"
        "Pass -DCMAKE_TOOLCHAIN_FILE=cmake/horiz-nx.cmake, cmake/horiz-ounce.cmake, or cmake/horiz-mirror.cmake.")
endif()

if(NOT DEFINED YATSU_HORIZ_VARIANT OR YATSU_HORIZ_VARIANT STREQUAL "")
    if(NINTENDO_SWITCH2)
        set(YATSU_HORIZ_VARIANT "ounce")
    else()
        set(YATSU_HORIZ_VARIANT "nx")
    endif()
endif()

set(YATSU_IS_MIRROR OFF)
if(YATSU_HORIZ_VARIANT STREQUAL "mirror")
    set(YATSU_IS_MIRROR ON)
    message(STATUS "yatsu: building native Linux mirror (variant=mirror)")
elseif(YATSU_DKP_OVERLAY AND EXISTS "${YATSU_DKP_OVERLAY}/sysbase/libsysbase.a")
    add_link_options("-L${YATSU_DKP_OVERLAY}/sysbase")
    message(STATUS "yatsu: using DKP overlay ${YATSU_DKP_OVERLAY} (variant=${YATSU_HORIZ_VARIANT})")
else()
    message(STATUS "yatsu: using stock devkitPro (variant=${YATSU_HORIZ_VARIANT})")
endif()

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(YatsuPlugin)

# ---------------------------------------------------------------------------
# CoreCLR & ICU paths
# ---------------------------------------------------------------------------
set(YATSU_CLR_TFM "net10.0"
    CACHE STRING ".NET target framework moniker")
set(YATSU_CLR_CONFIG "Release"
    CACHE STRING "CoreCLR build configuration (Release, Checked, Debug)")

set(_default_clr_root "${PROJECT_SOURCE_DIR}/runtime")
if(NOT EXISTS "${_default_clr_root}/artifacts/bin/coreclr/horiz-${YATSU_HORIZ_VARIANT}.arm64.${YATSU_CLR_CONFIG}/libcoreclr_static.a"
   AND NOT (YATSU_HORIZ_VARIANT STREQUAL "nx"
            AND EXISTS "${_default_clr_root}/artifacts/bin/coreclr/horiz.arm64.${YATSU_CLR_CONFIG}/libcoreclr_static.a"))
    if(YATSU_HORIZ_VARIANT STREQUAL "ounce" AND DEFINED ENV{YATSU_CLR_OUNCE_ROOT} AND NOT "$ENV{YATSU_CLR_OUNCE_ROOT}" STREQUAL "")
        set(_default_clr_root "$ENV{YATSU_CLR_OUNCE_ROOT}")
    elseif(YATSU_HORIZ_VARIANT STREQUAL "nx" AND DEFINED ENV{YATSU_CLR_NX_ROOT} AND NOT "$ENV{YATSU_CLR_NX_ROOT}" STREQUAL "")
        set(_default_clr_root "$ENV{YATSU_CLR_NX_ROOT}")
    elseif(DEFINED ENV{YATSU_CLR_ROOT} AND NOT "$ENV{YATSU_CLR_ROOT}" STREQUAL "")
        set(_default_clr_root "$ENV{YATSU_CLR_ROOT}")
    endif()
endif()
set(YATSU_CLR_ROOT "${_default_clr_root}"
    CACHE PATH "Path to .NET 10 horiz runtime checkout")

include(YatsuDotnet)

if(YATSU_IS_MIRROR)
    set(_default_icu_dir "${PROJECT_SOURCE_DIR}/build/icu-mirror")
elseif(YATSU_HORIZ_VARIANT STREQUAL "ounce")
    if(EXISTS "${PROJECT_SOURCE_DIR}/build/icu-ounce/lib/libicuuc.a")
        set(_default_icu_dir "${PROJECT_SOURCE_DIR}/build/icu-ounce")
    elseif(DEFINED ENV{YATSU_ICU_OUNCE_DIR} AND NOT "$ENV{YATSU_ICU_OUNCE_DIR}" STREQUAL "")
        set(_default_icu_dir "$ENV{YATSU_ICU_OUNCE_DIR}")
    elseif(DEFINED ENV{YATSU_ICU_DIR} AND NOT "$ENV{YATSU_ICU_DIR}" STREQUAL "")
        set(_default_icu_dir "$ENV{YATSU_ICU_DIR}")
    else()
        set(_default_icu_dir "${PROJECT_SOURCE_DIR}/build/icu-ounce")
    endif()
else()
    if(EXISTS "${PROJECT_SOURCE_DIR}/build/icu-horiz/lib/libicuuc.a")
        set(_default_icu_dir "${PROJECT_SOURCE_DIR}/build/icu-horiz")
    elseif(DEFINED ENV{YATSU_ICU_NX_DIR} AND NOT "$ENV{YATSU_ICU_NX_DIR}" STREQUAL "")
        set(_default_icu_dir "$ENV{YATSU_ICU_NX_DIR}")
    elseif(DEFINED ENV{YATSU_ICU_DIR} AND NOT "$ENV{YATSU_ICU_DIR}" STREQUAL "")
        set(_default_icu_dir "$ENV{YATSU_ICU_DIR}")
    else()
        set(_default_icu_dir "${PROJECT_SOURCE_DIR}/build/icu-horiz")
    endif()
endif()
set(YATSU_ICU_DIR "${_default_icu_dir}"
    CACHE PATH "Path to Horizon static ICU install prefix")

set(_clr_var_bin "${YATSU_CLR_ROOT}/artifacts/bin/coreclr/horiz-${YATSU_HORIZ_VARIANT}.arm64.${YATSU_CLR_CONFIG}")
set(_clr_def_bin "${YATSU_CLR_ROOT}/artifacts/bin/coreclr/horiz.arm64.${YATSU_CLR_CONFIG}")
if(EXISTS "${_clr_var_bin}/libcoreclr_static.a")
    set(YATSU_CLR_BIN "${_clr_var_bin}")
elseif(YATSU_HORIZ_VARIANT STREQUAL "nx" AND EXISTS "${_clr_def_bin}/libcoreclr_static.a")
    set(YATSU_CLR_BIN "${_clr_def_bin}")
else()
    message(FATAL_ERROR "libcoreclr_static.a not found in ${_clr_var_bin}")
endif()

set(_clr_var_nat "${YATSU_CLR_ROOT}/artifacts/bin/native/${YATSU_CLR_TFM}-horiz-${YATSU_HORIZ_VARIANT}-${YATSU_CLR_CONFIG}-arm64")
set(_clr_def_nat "${YATSU_CLR_ROOT}/artifacts/bin/native/${YATSU_CLR_TFM}-horiz-${YATSU_CLR_CONFIG}-arm64")
if(EXISTS "${_clr_var_nat}/libSystem.Native.a")
    set(YATSU_CLR_NATIVE "${_clr_var_nat}")
elseif(YATSU_IS_MIRROR AND EXISTS "${YATSU_CLR_BIN}/libSystem.Native.a")
    set(YATSU_CLR_NATIVE "${YATSU_CLR_BIN}")
elseif(YATSU_HORIZ_VARIANT STREQUAL "nx" AND EXISTS "${_clr_def_nat}/libSystem.Native.a")
    set(YATSU_CLR_NATIVE "${_clr_def_nat}")
else()
    message(FATAL_ERROR "libSystem.Native.a not found in ${_clr_var_nat}")
endif()

set(_minipal_paths
    "${YATSU_CLR_NATIVE}"
    "${YATSU_CLR_ROOT}/artifacts/obj/coreclr/horiz-${YATSU_HORIZ_VARIANT}.arm64.${YATSU_CLR_CONFIG}/shared_minipal"
    "${YATSU_CLR_ROOT}/artifacts/obj/native/${YATSU_CLR_TFM}-horiz-${YATSU_HORIZ_VARIANT}-${YATSU_CLR_CONFIG}-arm64/minipal"
)
if(YATSU_IS_MIRROR)
    list(APPEND _minipal_paths "${YATSU_CLR_BIN}")
elseif(YATSU_HORIZ_VARIANT STREQUAL "nx")
    list(APPEND _minipal_paths
        "${YATSU_CLR_ROOT}/artifacts/obj/coreclr/horiz.arm64.${YATSU_CLR_CONFIG}/shared_minipal"
        "${YATSU_CLR_ROOT}/artifacts/obj/native/${YATSU_CLR_TFM}-horiz-${YATSU_CLR_CONFIG}-arm64/minipal"
    )
endif()

unset(YATSU_CLR_MINIPAL CACHE)
set(YATSU_CLR_MINIPAL "")
foreach(_mp_dir IN LISTS _minipal_paths)
    if(EXISTS "${_mp_dir}/libminipal.a")
        set(YATSU_CLR_MINIPAL "${_mp_dir}/libminipal.a")
        break()
    endif()
endforeach()
if(NOT YATSU_CLR_MINIPAL)
    message(FATAL_ERROR "libminipal.a not found in: ${_minipal_paths}")
endif()

option(YATSU_EMBED_RUNTIME
    "Embed .NET 10 Microsoft.NETCore.App BCL and ICU data into NRO RomFS (or build/mirror/runtime)" ON)

if(YATSU_EMBED_RUNTIME)
    if(EXISTS "${YATSU_CLR_BIN}/IL/System.Private.CoreLib.dll")
        set(YATSU_CORELIB_DLL "${YATSU_CLR_BIN}/IL/System.Private.CoreLib.dll")
    elseif(EXISTS "${YATSU_CLR_ROOT}/framework/System.Private.CoreLib.dll")
        set(YATSU_CORELIB_DLL "${YATSU_CLR_ROOT}/framework/System.Private.CoreLib.dll")
    else()
        message(FATAL_ERROR "System.Private.CoreLib.dll not found under ${YATSU_CLR_BIN}/IL or ${YATSU_CLR_ROOT}/framework")
    endif()

    if(EXISTS "${YATSU_ICU_DIR}/share/icu/77.1/icudt77l.dat")
        set(YATSU_ICU_DATA "${YATSU_ICU_DIR}/share/icu/77.1/icudt77l.dat")
    else()
        file(GLOB _yatsu_icu_candidates "${YATSU_ICU_DIR}/share/icu/*/icudt*.dat")
        list(SORT _yatsu_icu_candidates)
        if(_yatsu_icu_candidates)
            list(GET _yatsu_icu_candidates 0 YATSU_ICU_DATA)
        else()
            message(FATAL_ERROR "ICU data (icudt*.dat) not found under ${YATSU_ICU_DIR}/share/icu")
        endif()
    endif()

    if(EXISTS "${YATSU_CLR_ROOT}/src/libraries/NetCoreAppLibrary.props")
        set(YATSU_NETCOREAPP_PROPS "${YATSU_CLR_ROOT}/src/libraries/NetCoreAppLibrary.props")
    elseif(EXISTS "${PROJECT_SOURCE_DIR}/runtime/src/libraries/NetCoreAppLibrary.props")
        set(YATSU_NETCOREAPP_PROPS "${PROJECT_SOURCE_DIR}/runtime/src/libraries/NetCoreAppLibrary.props")
    else()
        message(FATAL_ERROR "NetCoreAppLibrary.props not found in ${YATSU_CLR_ROOT} or ${PROJECT_SOURCE_DIR}/runtime")
    endif()

    set(YATSU_RUNTIME_ROMFS_BASE_ARGS
        "${PROJECT_SOURCE_DIR}/tools/romfs.py" runtime
        --clr "${YATSU_CLR_ROOT}"
        --tfm "${YATSU_CLR_TFM}"
        --config "${YATSU_CLR_CONFIG}"
        --variant "${YATSU_HORIZ_VARIANT}"
        --corelib "${YATSU_CORELIB_DLL}"
        --props "${YATSU_NETCOREAPP_PROPS}"
    )
    set(YATSU_RUNTIME_ROMFS_BASE_DEPS
        "${PROJECT_SOURCE_DIR}/tools/romfs.py"
        "${YATSU_CORELIB_DLL}"
        "${YATSU_NETCOREAPP_PROPS}"
    )
    set(YATSU_RUNTIME_ROMFS_ARGS
        ${YATSU_RUNTIME_ROMFS_BASE_ARGS}
        --icu "${YATSU_ICU_DATA}"
    )
    set(YATSU_RUNTIME_ROMFS_DEPS
        ${YATSU_RUNTIME_ROMFS_BASE_DEPS}
        "${YATSU_ICU_DATA}"
    )

    if(YATSU_IS_MIRROR)
        set(_yatsu_mirror_rt_stamp "${CMAKE_BINARY_DIR}/runtime/.stamp")
        set(_yatsu_mirror_rt_dep "${CMAKE_BINARY_DIR}/runtime.stamp.d")
        add_custom_command(
            OUTPUT "${_yatsu_mirror_rt_stamp}"
            COMMAND "${Python3_EXECUTABLE}" ${YATSU_RUNTIME_ROMFS_ARGS}
                --out-dir "${CMAKE_BINARY_DIR}/runtime"
                --stamp "${_yatsu_mirror_rt_stamp}"
                --depfile "${_yatsu_mirror_rt_dep}"
            DEPENDS ${YATSU_RUNTIME_ROMFS_DEPS}
            DEPFILE "${_yatsu_mirror_rt_dep}"
            COMMENT "Staging .NET 10 runtime directory (${CMAKE_BINARY_DIR}/runtime)"
            VERBATIM
        )
        add_custom_target(yatsu_mirror_runtime ALL DEPENDS "${_yatsu_mirror_rt_stamp}")
    else()
        set(YATSU_RUNTIME_ROMFS "${CMAKE_BINARY_DIR}/runtime.romfs")
        set(_yatsu_rt_romfs_dep "${YATSU_RUNTIME_ROMFS}.d")
        add_custom_command(
            OUTPUT "${YATSU_RUNTIME_ROMFS}"
            COMMAND "${Python3_EXECUTABLE}" ${YATSU_RUNTIME_ROMFS_ARGS}
                --depfile "${_yatsu_rt_romfs_dep}"
                --out "${YATSU_RUNTIME_ROMFS}"
            DEPENDS ${YATSU_RUNTIME_ROMFS_DEPS}
            DEPFILE "${_yatsu_rt_romfs_dep}"
            COMMENT "Building .NET 10 runtime RomFS (runtime.romfs)"
            VERBATIM
        )
        add_custom_target(yatsu_runtime_romfs DEPENDS "${YATSU_RUNTIME_ROMFS}")
    endif()
endif()

# ---------------------------------------------------------------------------
# Host library (CoreCLR runtime host)
# ---------------------------------------------------------------------------
add_subdirectory(src)

# ---------------------------------------------------------------------------
# Plugin options
# ---------------------------------------------------------------------------

if(YATSU_IS_MIRROR)
    set(_default_splash OFF)
else()
    set(_default_splash ON)
endif()

option(YATSU_PLUGIN_SPLASH "Link startup splash plugin into gears" ${_default_splash})
option(YATSU_PLUGIN_DIAG   "Link diagnostic probe plugin into targets" OFF)

# ---------------------------------------------------------------------------
# Minimal CoreCLR host executable (yatsu.nro / mirror yatsu) & gears
# ---------------------------------------------------------------------------
option(YATSU_BUILD_MINIMAL_NRO "Build minimal CoreCLR host executable (yatsu.nro)" ON)
if(YATSU_BUILD_MINIMAL_NRO)
    set(_minimal_plugins "")
    if(YATSU_PLUGIN_DIAG)
        list(APPEND _minimal_plugins yatsu::plugin::diag)
    endif()
    yatsu_add_nro(yatsu
        TITLE "Yatsu"
        PLUGINS ${_minimal_plugins}
    )
endif()

if(YATSU_HAVE_DOTNET10)
    set(_clr_smoke_dir "${CMAKE_BINARY_DIR}/clr_smoke")
    set(_clr_smoke_dll "${_clr_smoke_dir}/bin/HelloWorld.dll")
    yatsu_dotnet_cmd(_clr_smoke_cmd
        build "${PROJECT_SOURCE_DIR}/managed/clr_smoke/HelloWorld.csproj"
        ${YATSU_DOTNET_MSBUILD_ARGS}
        "-p:BaseIntermediateOutputPath=${_clr_smoke_dir}/obj/"
        -o "${_clr_smoke_dir}/bin"
    )
    add_custom_command(
        OUTPUT "${_clr_smoke_dll}"
        COMMAND ${_clr_smoke_cmd}
        DEPENDS
            "${PROJECT_SOURCE_DIR}/managed/clr_smoke/HelloWorld.csproj"
            "${PROJECT_SOURCE_DIR}/managed/clr_smoke/Program.cs"
        COMMENT "Building managed clr_smoke (HelloWorld.dll)"
        VERBATIM
    )
    set(_clr_smoke_deps "${_clr_smoke_dll}")
    if(YATSU_BUILD_MINIMAL_NRO)
        list(APPEND _clr_smoke_deps yatsu)
        if(YATSU_IS_MIRROR AND YATSU_EMBED_RUNTIME)
            list(APPEND _clr_smoke_deps yatsu_mirror_runtime)
        endif()
    endif()
    add_custom_target(clr-smoke DEPENDS ${_clr_smoke_deps})
    if(YATSU_IS_MIRROR AND YATSU_BUILD_MINIMAL_NRO)
        enable_testing()
        add_test(
            NAME clr-smoke
            COMMAND "${CMAKE_COMMAND}"
                "-DYATSU_EXE=$<TARGET_FILE:yatsu>"
                "-DSMOKE_DLL=${_clr_smoke_dll}"
                "-DOK_FILE=${_clr_smoke_dir}/ctest-ok.txt"
                -P "${PROJECT_SOURCE_DIR}/cmake/RunClrSmokeTest.cmake"
        )
        add_custom_target(check
            COMMAND "${CMAKE_CTEST_COMMAND}" --output-on-failure
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
            DEPENDS clr-smoke
            COMMENT "Running mirror smoke tests"
            USES_TERMINAL
            VERBATIM
        )
    endif()
else()
    yatsu_add_missing_dotnet_targets(clr-smoke)
endif()

set(YATSU_GEARS "NONE"
    CACHE STRING "Gears to enable (NONE, ALL, or semicolon-separated gear names or directory paths)")
if(YATSU_GEARS AND NOT YATSU_GEARS STREQUAL "NONE")
    if(YATSU_GEARS STREQUAL "ALL")
        file(GLOB _yatsu_gear_cmakes CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/gears/*/CMakeLists.txt")
        list(SORT _yatsu_gear_cmakes)
        foreach(_gear_cmake IN LISTS _yatsu_gear_cmakes)
            get_filename_component(_gear_dir "${_gear_cmake}" DIRECTORY)
            get_filename_component(_gear_name "${_gear_dir}" NAME)
            add_subdirectory("${_gear_dir}" "${CMAKE_BINARY_DIR}/gears/${_gear_name}")
        endforeach()
    else()
        foreach(_gear_entry IN LISTS YATSU_GEARS)
            if(EXISTS "${PROJECT_SOURCE_DIR}/gears/${_gear_entry}/CMakeLists.txt")
                set(_gear_dir "${PROJECT_SOURCE_DIR}/gears/${_gear_entry}")
                set(_gear_name "${_gear_entry}")
            else()
                get_filename_component(_gear_dir "${_gear_entry}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
                if(NOT EXISTS "${_gear_dir}/CMakeLists.txt")
                    message(FATAL_ERROR
                        "Unknown YATSU_GEARS entry '${_gear_entry}' "
                        "(expected gears/${_gear_entry}/CMakeLists.txt or external directory containing CMakeLists.txt)")
                endif()
                get_filename_component(_gear_name "${_gear_dir}" NAME)
            endif()
            add_subdirectory("${_gear_dir}" "${CMAKE_BINARY_DIR}/gears/${_gear_name}")
        endforeach()
    endif()
endif()
