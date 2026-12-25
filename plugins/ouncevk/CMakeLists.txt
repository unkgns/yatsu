# OunceVK plugin, Switch 2 Mesa NVK Vulkan driver (yatsu::plugin::ouncevk)

if(NOT NINTENDO_SWITCH2)
    message(FATAL_ERROR "ouncevk plugin is only supported on Switch 2 (ounce)")
endif()

if(DEFINED ENV{YATSU_OUNCEVK_DIR} AND NOT "$ENV{YATSU_OUNCEVK_DIR}" STREQUAL "")
    set(_default_ouncevk_dir "$ENV{YATSU_OUNCEVK_DIR}")
elseif(DEFINED OUNCE_PORTLIBS AND EXISTS "${OUNCE_PORTLIBS}/lib/libouncevk.a")
    set(_default_ouncevk_dir "${OUNCE_PORTLIBS}")
elseif(DEFINED ENV{DEVKITPRO} AND EXISTS "$ENV{DEVKITPRO}/portlibs/switch2/lib/libouncevk.a")
    set(_default_ouncevk_dir "$ENV{DEVKITPRO}/portlibs/switch2")
else()
    set(_default_ouncevk_dir "")
endif()
set(YATSU_OUNCEVK_DIR "${_default_ouncevk_dir}"
    CACHE PATH "Staged OunceVK prefix (pass -DYATSU_OUNCEVK_DIR=... or use nix develop)")

if(YATSU_OUNCEVK_DIR)
    set(_default_ouncevk_lib "${YATSU_OUNCEVK_DIR}/lib/libouncevk.a")
else()
    set(_default_ouncevk_lib "")
endif()
set(YATSU_OUNCEVK_LIB "${_default_ouncevk_lib}"
    CACHE FILEPATH "Path to Switch 2 static libouncevk.a")
if(NOT YATSU_OUNCEVK_LIB OR NOT EXISTS "${YATSU_OUNCEVK_LIB}")
    message(FATAL_ERROR "YATSU_OUNCEVK_LIB not found: ${YATSU_OUNCEVK_LIB}")
endif()

yatsu_generate_symtab(
    OUT_VAR _symtab_vulkan
    ID vulkan
    ARCHIVES "${YATSU_OUNCEVK_LIB}"
    INCLUDE_REGEX "^vk[A-Z]"
)

yatsu_add_plugin(yatsu_plugin_ouncevk
    ALIAS yatsu::plugin::ouncevk
    SYMBOL yatsu_plugin_ouncevk_desc
    PRIORITY 25
    SOURCES
        ouncevk_plugin.c
        "${_symtab_vulkan}"
)

target_link_libraries(yatsu_plugin_ouncevk
    PUBLIC
        "${YATSU_OUNCEVK_LIB}"
)
