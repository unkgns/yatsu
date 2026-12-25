# SPDX-License-Identifier: MIT
# Gear: Celeste + Everest (FNA3D + fauxmod + FMOD_SDL + MonoMod + Lua 5.4)

if(YATSU_IS_MIRROR)
    message(FATAL_ERROR "everest gear requires a Horizon device target")
endif()

add_subdirectory(plugins/lua54)

if(NINTENDO_SWITCH2)
    set(_ev_gpu_plugin yatsu::plugin::ouncevk)
else()
    set(_ev_gpu_plugin yatsu::plugin::mesa_switch)
endif()

set(_gear_everest_plugins
    ${_ev_gpu_plugin}
    yatsu::plugin::sdl3
    yatsu::plugin::fna3d
    yatsu::plugin::fauxmod
    yatsu::plugin::fmod_sdl
    yatsu::plugin::monomod
    yatsu::plugin::lua54
)
if(YATSU_PLUGIN_SPLASH)
    list(APPEND _gear_everest_plugins yatsu::plugin::splash)
endif()
if(YATSU_PLUGIN_DIAG)
    list(APPEND _gear_everest_plugins yatsu::plugin::diag)
endif()

# icon.jpg: Everest mountain & cog logo (Copyright (c) 2019 Everest Team, MIT License).
yatsu_add_nro(yatsu+everest
    TITLE "Yatsu Everest"
    VERSION "0.0.1"
    ICON "icon.jpg"
    ROMFS_FILES "yatsu.ini=${CMAKE_CURRENT_SOURCE_DIR}/everest.ini"
    PLUGINS ${_gear_everest_plugins}
)
