# SDL3 plugin (yatsu::plugin::sdl3)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/SDL/CMakeLists.txt")
    message(FATAL_ERROR
        "SDL submodule missing at plugins/sdl3/SDL")
endif()

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_UNINSTALL OFF CACHE BOOL "" FORCE)
set(SDL_GPU_OPENXR OFF CACHE BOOL "" FORCE)
add_subdirectory(SDL EXCLUDE_FROM_ALL)

yatsu_generate_symtab(
    OUT_VAR _symtab_sdl3
    ID sdl3
    TARGETS SDL3-static
    INCLUDE_REGEX "^SDL_"
    EXCLUDE_REGEX "_REAL$" "^SDL_DYNAPI"
    OVERRIDES
        "SDL_GetPlatform=yatsu_SDL_GetPlatform"
        "SDL_GetPrefPath=yatsu_SDL_GetPrefPath"
        "SDL_GetJoystickVendor=yatsu_SDL_GetJoystickVendor"
        "SDL_GetJoystickProduct=yatsu_SDL_GetJoystickProduct"
        "SDL_GetGamepadVendor=yatsu_SDL_GetGamepadVendor"
        "SDL_GetGamepadProduct=yatsu_SDL_GetGamepadProduct"
)

yatsu_add_plugin(yatsu_plugin_sdl3
    ALIAS yatsu::plugin::sdl3
    SYMBOL yatsu_plugin_sdl3_desc
    PRIORITY 30
    SOURCES
        sdl3_plugin.c
        sdl3_overrides.c
        "${_symtab_sdl3}"
)

target_link_libraries(yatsu_plugin_sdl3
    PUBLIC
        SDL3::SDL3-static
)
