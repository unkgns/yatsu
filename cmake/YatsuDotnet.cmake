# SPDX-License-Identifier: MIT
# Shared .NET 10 SDK discovery for opt-in managed targets (e.g. clr-smoke).

set(YATSU_DOTNET ""
    CACHE FILEPATH "Path to .NET 10 SDK dotnet executable (optional; required only for managed targets)")

set(YATSU_DOTNET_MSBUILD_ARGS
    -c Release
    -p:NuGetAudit=false
    -p:RestoreDisableParallel=true
    -p:UseSharedCompilation=false
    -nr:false
    -m:1
)

function(_yatsu_check_dotnet10 cand out_ok out_ver)
    set(${out_ok} FALSE PARENT_SCOPE)
    set(${out_ver} "" PARENT_SCOPE)
    if(NOT cand OR NOT EXISTS "${cand}" OR IS_DIRECTORY "${cand}")
        return()
    endif()
    execute_process(
        COMMAND "${cand}" --version
        OUTPUT_VARIABLE _ver
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE _rc
    )
    if(_rc EQUAL 0 AND _ver MATCHES "^10\\.")
        set(${out_ok} TRUE PARENT_SCOPE)
        set(${out_ver} "${_ver}" PARENT_SCOPE)
    endif()
endfunction()

set(YATSU_HAVE_DOTNET10 FALSE)
set(YATSU_DOTNET_ROOT "")
set(_yatsu_dotnet_ver "")

if(YATSU_DOTNET)
    _yatsu_check_dotnet10("${YATSU_DOTNET}" _ok _ver)
    if(_ok)
        set(YATSU_HAVE_DOTNET10 TRUE)
        set(_yatsu_dotnet_ver "${_ver}")
    else()
        message(WARNING "YATSU_DOTNET='${YATSU_DOTNET}' is not a .NET 10 SDK; ignoring")
    endif()
endif()

if(NOT YATSU_HAVE_DOTNET10)
    set(_yatsu_dotnet_candidates "")
    if(DEFINED ENV{DOTNET_ROOT} AND NOT "$ENV{DOTNET_ROOT}" STREQUAL "")
        list(APPEND _yatsu_dotnet_candidates "$ENV{DOTNET_ROOT}/dotnet")
    endif()
    if(YATSU_CLR_ROOT)
        list(APPEND _yatsu_dotnet_candidates "${YATSU_CLR_ROOT}/.dotnet/dotnet")
    endif()
    find_program(_yatsu_sys_dotnet NAMES dotnet)
    if(_yatsu_sys_dotnet)
        list(APPEND _yatsu_dotnet_candidates "${_yatsu_sys_dotnet}")
    endif()

    foreach(_cand IN LISTS _yatsu_dotnet_candidates)
        _yatsu_check_dotnet10("${_cand}" _ok _ver)
        if(_ok)
            set(YATSU_DOTNET "${_cand}" CACHE FILEPATH
                "Path to .NET 10 SDK dotnet executable (optional; required only for managed targets)" FORCE)
            set(YATSU_HAVE_DOTNET10 TRUE)
            set(_yatsu_dotnet_ver "${_ver}")
            break()
        endif()
    endforeach()
endif()

if(YATSU_HAVE_DOTNET10)
    get_filename_component(_yatsu_dotnet_real "${YATSU_DOTNET}" REALPATH)
    get_filename_component(YATSU_DOTNET_ROOT "${_yatsu_dotnet_real}" DIRECTORY)
    message(STATUS "yatsu: found .NET 10 SDK ${YATSU_DOTNET} (${_yatsu_dotnet_ver})")
else()
    message(STATUS "yatsu: .NET 10 SDK not found; managed targets will report an error if invoked")
endif()

function(yatsu_dotnet_cmd out_var)
    set(${out_var}
        "${CMAKE_COMMAND}" -E env
        "DOTNET_ROOT=${YATSU_DOTNET_ROOT}"
        "DOTNET_CLI_DO_NOT_USE_MSBUILD_SERVER=1"
        "${YATSU_DOTNET}"
        ${ARGN}
        PARENT_SCOPE
    )
endfunction()

function(yatsu_add_error_targets msg)
    foreach(_tgt IN LISTS ARGN)
        add_custom_target(${_tgt}
            COMMAND "${CMAKE_COMMAND}" -E echo "error: ${msg}"
            COMMAND "${CMAKE_COMMAND}" -E false
            VERBATIM
        )
    endforeach()
endfunction()

function(yatsu_add_missing_dotnet_targets)
    yatsu_add_error_targets(
        ".NET 10 SDK (10.x) not found (reconfigure with -DYATSU_DOTNET=/path/to/dotnet)"
        ${ARGN}
    )
endfunction()
