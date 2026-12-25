# fauxmod plugin, FMOD Core + Studio over WAMR (yatsu::plugin::fauxmod)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/fauxmod/CMakeLists.txt"
   OR NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/fauxmod/third_party/wamr/build-scripts/runtime_lib.cmake")
    message(FATAL_ERROR
        "fauxmod submodule missing at plugins/fauxmod/fauxmod"
        )
endif()

set(YATSU_FAUXMOD_DEFAULT_MODULE "fmod203st.faux.aot"
    CACHE STRING "Default fauxmod AOT module filename (resolved in base_dir or framework_dir)")

if(NOT DEFINED FETCHCONTENT_SOURCE_DIR_SIMDE
   AND DEFINED ENV{FETCHCONTENT_SOURCE_DIR_SIMDE}
   AND EXISTS "$ENV{FETCHCONTENT_SOURCE_DIR_SIMDE}")
    set(FETCHCONTENT_SOURCE_DIR_SIMDE "$ENV{FETCHCONTENT_SOURCE_DIR_SIMDE}" CACHE PATH "")
endif()

set(FAUXMOD_HORIZ ON CACHE BOOL "" FORCE)
set(FAUXMOD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(FAUXMOD_DIAG ${YATSU_PLUGIN_DIAG} CACHE BOOL "" FORCE)
add_subdirectory(fauxmod EXCLUDE_FROM_ALL)

get_directory_property(_fauxmod_fmod_inc
    DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/fauxmod"
    DEFINITION FAUXMOD_FMOD_CORE_INC
)

yatsu_generate_symtab(
    OUT_VAR _symtab_fmod
    ID fmod
    TARGETS fauxmod
    INCLUDE_REGEX "^FMOD5?_"
    EXCLUDE_REGEX "^FMOD_Studio_"
)

yatsu_generate_symtab(
    OUT_VAR _symtab_fmodstudio
    ID fmodstudio
    TARGETS fauxmod
    INCLUDE_REGEX "^FMOD_Studio_"
)

yatsu_add_plugin(yatsu_plugin_fauxmod
    ALIAS yatsu::plugin::fauxmod
    SYMBOL yatsu_plugin_fauxmod_desc
    PRIORITY 60
    SOURCES
        fauxmod_plugin.c
        "${_symtab_fmod}"
        "${_symtab_fmodstudio}"
)

set_target_properties(yatsu_plugin_fauxmod PROPERTIES
    YATSU_FMOD_INCLUDE_DIR "${_fauxmod_fmod_inc}"
)

target_compile_definitions(yatsu_plugin_fauxmod
    PRIVATE
        "YATSU_FAUXMOD_DEFAULT_MODULE=\"${YATSU_FAUXMOD_DEFAULT_MODULE}\""
)

target_link_libraries(yatsu_plugin_fauxmod
    PUBLIC
        fauxmod
)
