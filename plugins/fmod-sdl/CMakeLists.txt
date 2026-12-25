# FMOD_SDL plugin, FMOD SDL3 audio output (yatsu::plugin::fmod_sdl)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/FMOD_SDL/FMOD_SDL.c")
    message(FATAL_ERROR "FMOD_SDL submodule missing at plugins/fmod-sdl/FMOD_SDL")
endif()

_yatsu_ensure_plugin(yatsu::plugin::sdl3)

set(YATSU_FMOD_INCLUDE_DIR ""
    CACHE PATH "Optional override path to FMOD Core include directory containing fmod.h and fmod_output.h")

if(NOT YATSU_FMOD_INCLUDE_DIR)
    _yatsu_ensure_plugin(yatsu::plugin::fauxmod)
endif()

set(_fmod_inc "${YATSU_FMOD_INCLUDE_DIR}")
if(NOT _fmod_inc AND TARGET yatsu_plugin_fauxmod)
    get_target_property(_fmod_inc yatsu_plugin_fauxmod YATSU_FMOD_INCLUDE_DIR)
endif()
if(NOT _fmod_inc OR NOT EXISTS "${_fmod_inc}/fmod.h" OR NOT EXISTS "${_fmod_inc}/fmod_output.h")
    message(FATAL_ERROR
        "FMOD Core headers (fmod.h, fmod_output.h) not found; set FAUXMOD_FMOD_SDK or YATSU_FMOD_INCLUDE_DIR")
endif()

set(_fmod_sdl_deps yatsu::plugin::sdl3)
if(TARGET yatsu::plugin::fauxmod)
    list(APPEND _fmod_sdl_deps yatsu::plugin::fauxmod)
endif()

yatsu_add_plugin(yatsu_plugin_fmod_sdl
    ALIAS yatsu::plugin::fmod_sdl
    SYMBOL yatsu_plugin_fmod_sdl_desc
    PRIORITY 65
    SOURCES
        fmod_sdl_plugin.c
        FMOD_SDL/FMOD_SDL.c
    PLUGIN_DEPS
        ${_fmod_sdl_deps}
)

target_include_directories(yatsu_plugin_fmod_sdl
    PRIVATE
        "${_fmod_inc}"
)
