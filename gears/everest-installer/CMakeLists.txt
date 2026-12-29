# SPDX-License-Identifier: MIT
# Gear: On-device Everest installer (MiniInstaller + Celeste.Mod.mm payload)

if(YATSU_IS_MIRROR)
    message(FATAL_ERROR "everest-installer gear requires a Horizon device target")
endif()
if(NOT YATSU_HAVE_DOTNET10)
    message(FATAL_ERROR
        "everest-installer gear requires a .NET 10 SDK (pass -DYATSU_DOTNET=/path/to/dotnet)")
endif()

set(_ev_src_dir "${CMAKE_CURRENT_SOURCE_DIR}/Everest")
if(NOT EXISTS "${_ev_src_dir}/Celeste.Mod.mm/Celeste.Mod.mm.csproj")
    message(FATAL_ERROR
        "Everest submodule missing at gears/everest-installer/Everest")
endif()

if(DEFINED YATSU_NETCOREAPP_PROPS AND EXISTS "${YATSU_NETCOREAPP_PROPS}")
    set(_ev_props "${YATSU_NETCOREAPP_PROPS}")
elseif(EXISTS "${YATSU_CLR_ROOT}/src/libraries/NetCoreAppLibrary.props")
    set(_ev_props "${YATSU_CLR_ROOT}/src/libraries/NetCoreAppLibrary.props")
else()
    set(_ev_props "${PROJECT_SOURCE_DIR}/runtime/src/libraries/NetCoreAppLibrary.props")
endif()

set(_ev_pub_dir "${CMAKE_CURRENT_BINARY_DIR}/everest_publish")
set(_ev_minst_dir "${CMAKE_CURRENT_BINARY_DIR}/miniinstaller_bin")
set(_ev_romfs_dir "${CMAKE_CURRENT_BINARY_DIR}/installer_romfs")
set(_ev_payload_manifest "${CMAKE_CURRENT_BINARY_DIR}/installer_payload.manifest")

yatsu_dotnet_cmd(_ev_publish_cmd
    publish "${_ev_src_dir}/Celeste.Mod.mm/Celeste.Mod.mm.csproj"
    ${YATSU_DOTNET_MSBUILD_ARGS}
    -p:NETCoreAppMaximumVersion=11.0
    -p:ShouldIncludeEverestSplash=false
    "-p:CustomAfterMicrosoftCommonTargets=${CMAKE_CURRENT_SOURCE_DIR}/everest.targets"
    -o "${_ev_pub_dir}"
)
yatsu_dotnet_cmd(_ev_minst_cmd
    build "${_ev_src_dir}/MiniInstaller/MiniInstaller.csproj"
    ${YATSU_DOTNET_MSBUILD_ARGS}
    -p:ShouldIncludeAppHosts=false
    -o "${_ev_minst_dir}"
)

# Delegate incremental C# / resource / asset checks directly to MSBuild;
# stage_installer_payload.py only updates installer_romfs/ and the manifest
# byproduct when normalized payload contents actually change so Ninja's restat
# prunes RomFS/NRO repacking on no-op builds.
add_custom_target(yatsu_everest_installer_payload
    COMMAND ${_ev_publish_cmd}
    COMMAND ${_ev_minst_cmd}
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/stage_installer_payload.py"
        --publish-dir "${_ev_pub_dir}"
        --miniinstaller-dir "${_ev_minst_dir}"
        --props "${_ev_props}"
        --out-dir "${_ev_romfs_dir}"
        --manifest "${_ev_payload_manifest}"
    BYPRODUCTS "${_ev_payload_manifest}"
    COMMENT "Building and staging Everest installer payload"
    VERBATIM
)

set(_gear_everest_installer_plugins "")
if(YATSU_PLUGIN_SPLASH)
    list(APPEND _gear_everest_installer_plugins yatsu::plugin::splash)
endif()
if(YATSU_PLUGIN_DIAG)
    list(APPEND _gear_everest_installer_plugins yatsu::plugin::diag)
endif()

set(_ev_base_ver "")
if(DEFINED YATSU_EVEREST_VERSION AND NOT "${YATSU_EVEREST_VERSION}" STREQUAL "")
    if("${YATSU_EVEREST_VERSION}" MATCHES "^(stable-|v)?([0-9]+\\.[0-9]+(\\.[0-9]+)?)")
        set(_ev_base_ver "${CMAKE_MATCH_2}")
    endif()
endif()
if(NOT _ev_base_ver)
    find_package(Git QUIET)
    if(GIT_FOUND)
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${_ev_src_dir}"
                describe --tags --match "stable-*" --match "v[0-9]*" --match "[0-9]*" --always
            OUTPUT_VARIABLE _ev_git_desc
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
            RESULT_VARIABLE _ev_git_rc
        )
        if(_ev_git_rc EQUAL 0 AND "${_ev_git_desc}" MATCHES "^(stable-|v)?([0-9]+\\.[0-9]+(\\.[0-9]+)?)")
            set(_ev_base_ver "${CMAKE_MATCH_2}")
        endif()
        foreach(_git_ref IN ITEMS HEAD packed-refs)
            execute_process(
                COMMAND "${GIT_EXECUTABLE}" -C "${_ev_src_dir}"
                    rev-parse --path-format=absolute --git-path "${_git_ref}"
                OUTPUT_VARIABLE _ev_git_dep
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET
                RESULT_VARIABLE _dep_rc
            )
            if(_dep_rc EQUAL 0 AND EXISTS "${_ev_git_dep}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ev_git_dep}")
            endif()
        endforeach()
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${_ev_src_dir}" symbolic-ref -q HEAD
            OUTPUT_VARIABLE _ev_symref
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
            RESULT_VARIABLE _sym_rc
        )
        if(_sym_rc EQUAL 0 AND _ev_symref)
            execute_process(
                COMMAND "${GIT_EXECUTABLE}" -C "${_ev_src_dir}"
                    rev-parse --path-format=absolute --git-path "${_ev_symref}"
                OUTPUT_VARIABLE _ev_ref_dep
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET
                RESULT_VARIABLE _ref_rc
            )
            if(_ref_rc EQUAL 0 AND EXISTS "${_ev_ref_dep}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ev_ref_dep}")
            endif()
        endif()
    endif()
endif()
if(NOT _ev_base_ver)
    set(_ev_base_ver "0.0.0")
endif()
set(_ev_nacp_ver "${_ev_base_ver}-yatsu")
string(LENGTH "${_ev_nacp_ver}" _ev_nacp_len)
if(_ev_nacp_len GREATER 15)
    string(SUBSTRING "${_ev_nacp_ver}" 0 15 _ev_nacp_ver)
endif()

# icon.jpg: Everest mountain logo with Olympus src/data/installshapes/monomod.svg
# wrench & sharp cutout (Copyright (c) 2019 Everest Team, MIT License).
yatsu_add_nro(yatsu+everest-installer
    NO_RUNTIME_OVERRIDE
    NO_ICU
    TITLE "Yatsu Everest Installer"
    VERSION "${_ev_nacp_ver}"
    ICON "icon.jpg"
    CONFIG_NAME "everest-installer.ini"
    ROMFS "${_ev_romfs_dir}"
    ROMFS_FILES "yatsu.ini=${CMAKE_CURRENT_SOURCE_DIR}/installer.ini"
    ROMFS_DEPENDS
        yatsu_everest_installer_payload
        "${_ev_payload_manifest}"
        "${CMAKE_CURRENT_SOURCE_DIR}/stage_installer_payload.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/everest.targets"
        "${PROJECT_SOURCE_DIR}/tools/pe-arm64-ilonly.py"
    PLUGINS ${_gear_everest_installer_plugins}
)
