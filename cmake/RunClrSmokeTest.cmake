# SPDX-License-Identifier: MIT
# CTest wrapper for clr-smoke: clears stale success markers and verifies output.

if(NOT YATSU_EXE OR NOT SMOKE_DLL OR NOT OK_FILE)
    message(FATAL_ERROR "RunClrSmokeTest.cmake requires YATSU_EXE, SMOKE_DLL, and OK_FILE")
endif()

if(NOT EXISTS "${SMOKE_DLL}")
    message(FATAL_ERROR
        "clr-smoke assembly '${SMOKE_DLL}' has not been built; "
        "run target 'check' or build 'clr-smoke' before running ctest.")
endif()

file(REMOVE "${OK_FILE}")

execute_process(
    COMMAND "${YATSU_EXE}" "${SMOKE_DLL}" "${OK_FILE}"
    RESULT_VARIABLE _rc
)

if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "clr-smoke exited with status ${_rc}")
endif()

if(NOT EXISTS "${OK_FILE}")
    message(FATAL_ERROR "clr-smoke did not create marker file '${OK_FILE}'")
endif()

file(READ "${OK_FILE}" _content)
if(NOT _content MATCHES "SUCCESS: CoreCLR ran HelloWorld")
    message(FATAL_ERROR "clr-smoke marker file '${OK_FILE}' did not contain expected success marker")
endif()
