# mesa-switch plugin, Switch 1 Mesa NVK Vulkan driver (yatsu::plugin::mesa_switch)

if(NINTENDO_SWITCH2 OR YATSU_IS_MIRROR)
    message(FATAL_ERROR "mesa-switch plugin is only supported on Switch 1 (nx)")
endif()

if(DEFINED ENV{YATSU_MESA_DIR} AND NOT "$ENV{YATSU_MESA_DIR}" STREQUAL "")
    set(_default_mesa_dir "$ENV{YATSU_MESA_DIR}")
elseif(DEFINED ENV{DEVKITPRO} AND EXISTS "$ENV{DEVKITPRO}/portlibs/switch/lib/libnvk.a")
    set(_default_mesa_dir "$ENV{DEVKITPRO}/portlibs/switch")
else()
    set(_default_mesa_dir "")
endif()
set(YATSU_MESA_DIR "${_default_mesa_dir}"
    CACHE PATH "Staged Mesa prefix (pass -DYATSU_MESA_DIR=... or use nix develop)")

set(_objcopy "${CMAKE_OBJCOPY}")
if(NOT _objcopy)
    find_program(_objcopy NAMES aarch64-none-elf-objcopy HINTS "$ENV{DEVKITPRO}/devkitA64/bin" REQUIRED)
endif()

set(_nvk_malloc "")
if(DEFINED NX_ROOT AND EXISTS "${NX_ROOT}/lib/libnx_malloc.a")
    set(_nvk_malloc "${NX_ROOT}/lib/libnx_malloc.a")
elseif(EXISTS "$ENV{DEVKITPRO}/libnx/lib/libnx_malloc.a")
    set(_nvk_malloc "$ENV{DEVKITPRO}/libnx/lib/libnx_malloc.a")
endif()

set(_nvk_static_libs
    "${YATSU_MESA_DIR}/lib/libnak.a"
    "${YATSU_MESA_DIR}/lib/libnak_rs.a"
    "${YATSU_MESA_DIR}/lib/libnil.a"
    "${YATSU_MESA_DIR}/lib/libnouveau_horizon.a"
    "${YATSU_MESA_DIR}/lib/libnouveau_ws.a"
    "${YATSU_MESA_DIR}/lib/libnouveau_mme.a"
    "${YATSU_MESA_DIR}/lib/libvulkan_util.a"
    "${YATSU_MESA_DIR}/lib/libvtn.a"
    "${YATSU_MESA_DIR}/lib/libnir.a"
    "${YATSU_MESA_DIR}/lib/libcompiler.a"
    "${YATSU_MESA_DIR}/lib/libcompiler_c_helpers.a"
    "${YATSU_MESA_DIR}/lib/libmesa_util.a"
    "${YATSU_MESA_DIR}/lib/libmesa_util_c11.a"
    "${YATSU_MESA_DIR}/lib/libmesa_util_simd.a"
    "${YATSU_MESA_DIR}/lib/libblake3.a"
    "${YATSU_MESA_DIR}/lib/libxmlconfig.a"
    "${YATSU_MESA_DIR}/lib/liblibnil_format_table.a"
    "${YATSU_MESA_DIR}/lib/libnvidia_headers_c.a"
)

set(_nvk_weak_libs "")
foreach(_weak_name IN ITEMS libvulkan.a libnvk.a)
    set(_src_ar "${YATSU_MESA_DIR}/lib/${_weak_name}")
    if(NOT EXISTS "${_src_ar}")
        message(FATAL_ERROR "mesa-switch plugin missing archive: ${_src_ar}")
    endif()
    set(_dst_ar "${CMAKE_CURRENT_BINARY_DIR}/${_weak_name}")
    # Weaken munmap and posix_memalign so host/newlib definitions take precedence.
    add_custom_command(
        OUTPUT "${_dst_ar}"
        COMMAND "${CMAKE_COMMAND}" -E copy "${_src_ar}" "${_dst_ar}"
        COMMAND "${_objcopy}" -W munmap -W posix_memalign "${_dst_ar}"
        DEPENDS "${_src_ar}"
        COMMENT "Preparing Mesa NVK archive ${_weak_name}"
        VERBATIM
    )
    list(APPEND _nvk_weak_libs "${_dst_ar}")
endforeach()

foreach(_lib IN LISTS _nvk_static_libs)
    if(NOT EXISTS "${_lib}")
        message(FATAL_ERROR "mesa-switch plugin missing archive: ${_lib}")
    endif()
endforeach()

add_custom_target(yatsu_mesa_nvk_archives DEPENDS ${_nvk_weak_libs})

yatsu_generate_symtab(
    OUT_VAR _symtab_vulkan
    ID vulkan
    ARCHIVES "${CMAKE_CURRENT_BINARY_DIR}/libvulkan.a"
    INCLUDE_REGEX "^vk[A-Z]"
)

yatsu_add_plugin(yatsu_plugin_mesa_switch
    ALIAS yatsu::plugin::mesa_switch
    SYMBOL yatsu_plugin_mesa_switch_desc
    PRIORITY 25
    SOURCES
        mesa_switch_plugin.c
        nv_cleanup_guard.c
        "${_symtab_vulkan}"
    WRAP_SYMBOLS
        tmemWaitForPermission
)

add_dependencies(yatsu_plugin_mesa_switch yatsu_mesa_nvk_archives)

target_link_libraries(yatsu_plugin_mesa_switch
    PUBLIC
        -Wl,--start-group
        ${_nvk_malloc}
        ${_nvk_weak_libs}
        ${_nvk_static_libs}
        -Wl,--end-group
        expat
        zstd
        z
)
