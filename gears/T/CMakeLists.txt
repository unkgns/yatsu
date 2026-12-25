# SPDX-License-Identifier: MIT
# Gear: Terraria + tModLoader (WIP; FNA3D + FAudio + MonoMod)

if(YATSU_IS_MIRROR)
    message(FATAL_ERROR "T gear requires a Horizon device target")
endif()

if(NINTENDO_SWITCH2)
    set(_T_gpu_plugin yatsu::plugin::ouncevk)
else()
    set(_T_gpu_plugin yatsu::plugin::mesa_switch)
endif()

set(_gear_T_plugins
    ${_T_gpu_plugin}
    yatsu::plugin::sdl3
    yatsu::plugin::fna3d
    yatsu::plugin::faudio
    yatsu::plugin::monomod
)
if(YATSU_PLUGIN_SPLASH)
    list(APPEND _gear_T_plugins yatsu::plugin::splash)
endif()
if(YATSU_PLUGIN_DIAG)
    list(APPEND _gear_T_plugins yatsu::plugin::diag)
endif()

yatsu_add_nro(yatsu+T
    TITLE "Yatsu T"
    PLUGINS ${_gear_T_plugins}
)
