# Everest gear plugin: Lua 5.4 C API for KeraLua (yatsu::plugin::lua54)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/lua/lapi.c")
    set(_lua_src "${CMAKE_CURRENT_SOURCE_DIR}/lua")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lapi.c")
    set(_lua_src "${CMAKE_CURRENT_SOURCE_DIR}/lua/src")
else()
    message(FATAL_ERROR "Lua 5.4 submodule missing at gears/everest/plugins/lua54/lua")
endif()

add_library(yatsu_lua54_core STATIC EXCLUDE_FROM_ALL
    "${_lua_src}/lapi.c"
    "${_lua_src}/lauxlib.c"
    "${_lua_src}/lbaselib.c"
    "${_lua_src}/lcode.c"
    "${_lua_src}/lcorolib.c"
    "${_lua_src}/lctype.c"
    "${_lua_src}/ldblib.c"
    "${_lua_src}/ldebug.c"
    "${_lua_src}/ldo.c"
    "${_lua_src}/ldump.c"
    "${_lua_src}/lfunc.c"
    "${_lua_src}/lgc.c"
    "${_lua_src}/linit.c"
    "${_lua_src}/liolib.c"
    "${_lua_src}/llex.c"
    "${_lua_src}/lmathlib.c"
    "${_lua_src}/lmem.c"
    "${_lua_src}/loadlib.c"
    "${_lua_src}/lobject.c"
    "${_lua_src}/lopcodes.c"
    "${_lua_src}/loslib.c"
    "${_lua_src}/lparser.c"
    "${_lua_src}/lstate.c"
    "${_lua_src}/lstring.c"
    "${_lua_src}/lstrlib.c"
    "${_lua_src}/ltable.c"
    "${_lua_src}/ltablib.c"
    "${_lua_src}/ltm.c"
    "${_lua_src}/lundump.c"
    "${_lua_src}/lutf8lib.c"
    "${_lua_src}/lvm.c"
    "${_lua_src}/lzio.c"
)

target_include_directories(yatsu_lua54_core PUBLIC "${_lua_src}")
target_compile_definitions(yatsu_lua54_core PRIVATE LUA_COMPAT_5_3)
target_compile_options(yatsu_lua54_core PRIVATE -std=gnu99)

yatsu_generate_symtab(
    OUT_VAR _symtab_lua54
    ID lua54
    TARGETS yatsu_lua54_core
    INCLUDE_REGEX "^(lua_|luaL_|luaopen_)"
)

yatsu_add_plugin(yatsu_plugin_lua54
    ALIAS yatsu::plugin::lua54
    SYMBOL yatsu_plugin_lua54_desc
    PRIORITY 75
    SOURCES
        lua54_plugin.c
        "${_symtab_lua54}"
)

target_link_libraries(yatsu_plugin_lua54
    PUBLIC
        yatsu_lua54_core
)
