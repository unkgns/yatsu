# FNA3D plugin, SDL_GPU over Vulkan (yatsu::plugin::fna3d)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/FNA3D/CMakeLists.txt"
   OR NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/FNA3D/MojoShader/mojoshader.c")
    message(FATAL_ERROR "FNA3D submodule missing at plugins/fna3d/FNA3D")
endif()

_yatsu_ensure_plugin(yatsu::plugin::sdl3)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_SDL3 ON CACHE BOOL "" FORCE)
set(TRACING_SUPPORT OFF CACHE BOOL "" FORCE)
set(CMAKE_DISABLE_FIND_PACKAGE_SDL3 TRUE)
set(CMAKE_DISABLE_FIND_PACKAGE_PkgConfig TRUE)
add_compile_definitions(SDL_SLOW_MEMSET SDL_SLOW_MEMCPY SDL_SLOW_MEMMOVE)
add_subdirectory(FNA3D EXCLUDE_FROM_ALL)

yatsu_generate_symtab(
    OUT_VAR _symtab_fna3d
    ID fna3d
    TARGETS FNA3D
    INCLUDE_REGEX "^FNA3D_"
    EXCLUDE_REGEX "^FNA3D_Log(Error|Info|Warn)$"
    OVERRIDES
        "FNA3D_PrepareWindowAttributes=yatsu_FNA3D_PrepareWindowAttributes_hook"
        "FNA3D_CreateDevice=yatsu_FNA3D_CreateDevice_hook"
)

yatsu_add_plugin(yatsu_plugin_fna3d
    ALIAS yatsu::plugin::fna3d
    SYMBOL yatsu_plugin_fna3d_desc
    PRIORITY 50
    SOURCES
        fna3d_plugin.c
        "${_symtab_fna3d}"
    PLUGIN_DEPS
        yatsu::plugin::sdl3
)

target_link_libraries(yatsu_plugin_fna3d
    PUBLIC
        FNA3D
        mojoshader
)
