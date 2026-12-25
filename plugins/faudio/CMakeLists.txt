# FAudio plugin, XAudio2/FACT over SDL3 (yatsu::plugin::faudio)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/FAudio/CMakeLists.txt")
    message(FATAL_ERROR
        "FAudio submodule missing at plugins/faudio/FAudio")
endif()

_yatsu_ensure_plugin(yatsu::plugin::sdl3)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_SDL3 ON CACHE BOOL "" FORCE)
set(BUILD_UTILS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(FAUDIO_INSTALL OFF CACHE BOOL "" FORCE)
set(CMAKE_DISABLE_FIND_PACKAGE_SDL3 TRUE)
add_compile_definitions(SDL_SLOW_MEMSET SDL_SLOW_MEMCPY SDL_SLOW_MEMMOVE)
add_subdirectory(FAudio EXCLUDE_FROM_ALL)

yatsu_generate_symtab(
    OUT_VAR _symtab_faudio
    ID faudio
    TARGETS FAudio-static
    INCLUDE_REGEX "^(FAudio|F3DAudio|FACT|FAPO|CreateFAPO|XNA_|stb_vorbis_)"
    EXCLUDE_REGEX "^FAudio_INTERNAL_"
)

yatsu_add_plugin(yatsu_plugin_faudio
    ALIAS yatsu::plugin::faudio
    SYMBOL yatsu_plugin_faudio_desc
    PRIORITY 55
    SOURCES
        faudio_plugin.c
        "${_symtab_faudio}"
    PLUGIN_DEPS
        yatsu::plugin::sdl3
)

target_link_libraries(yatsu_plugin_faudio
    PUBLIC
        FAudio-static
)
