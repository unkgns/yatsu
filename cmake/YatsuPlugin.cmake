# SPDX-License-Identifier: MIT
# Build-time symbol table, static plugin, and NRO target helpers.

find_package(Python3 REQUIRED COMPONENTS Interpreter)

function(yatsu_generate_symtab)
    cmake_parse_arguments(PARSE_ARGV 0 GS
        ""
        "OUT_VAR;ID;OUTPUT"
        "ARCHIVES;TARGETS;INCLUDE_REGEX;EXCLUDE_REGEX;OVERRIDES"
    )
    if(GS_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "yatsu_generate_symtab: unexpected arguments: ${GS_UNPARSED_ARGUMENTS}")
    endif()
    foreach(_kw IN LISTS GS_KEYWORDS_MISSING_VALUES)
        if(_kw MATCHES "^(OUT_VAR|ID|OUTPUT)$")
            message(FATAL_ERROR "yatsu_generate_symtab: missing value for keyword: ${_kw}")
        endif()
    endforeach()
    if(NOT GS_OUT_VAR OR NOT GS_ID)
        message(FATAL_ERROR "yatsu_generate_symtab requires OUT_VAR and ID")
    endif()
    if(NOT GS_ARCHIVES AND NOT GS_TARGETS)
        message(FATAL_ERROR "yatsu_generate_symtab requires at least one ARCHIVES or TARGETS entry")
    endif()
    if(NOT GS_OUTPUT)
        set(GS_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/symtab_${GS_ID}.c")
    endif()

    set(_nm "")
    if(YATSU_HORIZ_VARIANT STREQUAL "mirror")
        if(CMAKE_C_COMPILER_NM AND EXISTS "${CMAKE_C_COMPILER_NM}")
            set(_nm "${CMAKE_C_COMPILER_NM}")
        elseif(CMAKE_NM AND EXISTS "${CMAKE_NM}")
            set(_nm "${CMAKE_NM}")
        else()
            find_program(_YATSU_SYMTAB_NM NAMES llvm-nm-19 llvm-nm nm REQUIRED)
            set(_nm "${_YATSU_SYMTAB_NM}")
        endif()
    else()
        if(CMAKE_C_COMPILER_NM AND EXISTS "${CMAKE_C_COMPILER_NM}")
            set(_nm "${CMAKE_C_COMPILER_NM}")
        else()
            find_program(_YATSU_SYMTAB_NM
                NAMES aarch64-none-elf-gcc-nm aarch64-none-elf-nm
                HINTS "$ENV{DEVKITPRO}/devkitA64/bin"
                REQUIRED
            )
            set(_nm "${_YATSU_SYMTAB_NM}")
        endif()
    endif()

    set(_args
        "${PROJECT_SOURCE_DIR}/tools/gen_symtab.py"
        --nm "${_nm}"
        --id "${GS_ID}"
        --out "${GS_OUTPUT}"
    )
    set(_deps "${PROJECT_SOURCE_DIR}/tools/gen_symtab.py")
    foreach(_ar IN LISTS GS_ARCHIVES)
        list(APPEND _args --archive "${_ar}")
        list(APPEND _deps "${_ar}")
    endforeach()
    foreach(_tgt IN LISTS GS_TARGETS)
        list(APPEND _args --archive "$<TARGET_FILE:${_tgt}>")
        list(APPEND _deps "${_tgt}" "$<TARGET_FILE:${_tgt}>")
    endforeach()
    foreach(_inc IN LISTS GS_INCLUDE_REGEX)
        list(APPEND _args --include "${_inc}")
    endforeach()
    foreach(_exc IN LISTS GS_EXCLUDE_REGEX)
        list(APPEND _args --exclude "${_exc}")
    endforeach()
    foreach(_ovr IN LISTS GS_OVERRIDES)
        list(APPEND _args --override "${_ovr}")
    endforeach()

    add_custom_command(
        OUTPUT "${GS_OUTPUT}"
        COMMAND "${Python3_EXECUTABLE}" ${_args}
        DEPENDS ${_deps}
        COMMENT "Generating symbol table ${GS_ID}"
        VERBATIM
    )
    set_source_files_properties("${GS_OUTPUT}" PROPERTIES
        COMPILE_OPTIONS "$<$<C_COMPILER_ID:GNU>:-fno-lto>"
    )
    set(${GS_OUT_VAR} "${GS_OUTPUT}" PARENT_SCOPE)
endfunction()

function(_yatsu_ensure_plugin tgt)
    if(TARGET "${tgt}")
        return()
    endif()
    if("${tgt}" MATCHES "^yatsu::plugin::(.+)$")
        set(_id "${CMAKE_MATCH_1}")
        set(_dir "${_id}")
        if(NOT EXISTS "${PROJECT_SOURCE_DIR}/plugins/${_dir}/CMakeLists.txt")
            string(REPLACE "_" "-" _dir "${_id}")
        endif()
        if(EXISTS "${PROJECT_SOURCE_DIR}/plugins/${_dir}/CMakeLists.txt")
            add_subdirectory(
                "${PROJECT_SOURCE_DIR}/plugins/${_dir}"
                "${CMAKE_BINARY_DIR}/plugins/${_dir}"
            )
        endif()
    endif()
endfunction()

function(yatsu_add_plugin target)
    cmake_parse_arguments(PARSE_ARGV 1 PLG
        ""
        "ALIAS;SYMBOL;PRIORITY"
        "SOURCES;PLUGIN_DEPS;WRAP_SYMBOLS"
    )
    if(PLG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "yatsu_add_plugin(${target}): unexpected arguments: ${PLG_UNPARSED_ARGUMENTS}")
    endif()
    foreach(_kw IN LISTS PLG_KEYWORDS_MISSING_VALUES)
        if(_kw MATCHES "^(ALIAS|SYMBOL|PRIORITY|SOURCES)$")
            message(FATAL_ERROR "yatsu_add_plugin(${target}): missing value for keyword: ${_kw}")
        endif()
    endforeach()
    if(NOT PLG_ALIAS OR NOT PLG_SYMBOL OR NOT DEFINED PLG_PRIORITY OR NOT PLG_SOURCES)
        message(FATAL_ERROR "yatsu_add_plugin(${target}) requires ALIAS, SYMBOL, PRIORITY, and SOURCES")
    endif()

    foreach(_dep IN LISTS PLG_PLUGIN_DEPS)
        _yatsu_ensure_plugin("${_dep}")
    endforeach()

    add_library(${target} STATIC EXCLUDE_FROM_ALL ${PLG_SOURCES})
    add_library(${PLG_ALIAS} ALIAS ${target})

    set_target_properties(${target} PROPERTIES
        YATSU_PLUGIN_SYMBOL "${PLG_SYMBOL}"
        YATSU_PLUGIN_PRIORITY "${PLG_PRIORITY}"
        YATSU_PLUGIN_DEPS "${PLG_PLUGIN_DEPS}"
    )

    target_link_libraries(${target} PUBLIC yatsu::headers ${PLG_PLUGIN_DEPS})

    if(PLG_WRAP_SYMBOLS)
        set(_wrap_opts "")
        foreach(_sym IN LISTS PLG_WRAP_SYMBOLS)
            # Pair --wrap with -u,__wrap_<sym> so GNU ld pulls the wrapper
            # object out of this STATIC plugin archive even when callers live
            # in libraries scanned later on the link line.
            list(APPEND _wrap_opts "-Wl,--wrap=${_sym}" "-Wl,-u,__wrap_${_sym}")
        endforeach()
        target_link_options(${target} PUBLIC ${_wrap_opts})
    endif()
endfunction()

function(_yatsu_resolve_plugin_target out_var tgt)
    get_target_property(_aliased "${tgt}" ALIASED_TARGET)
    if(_aliased)
        set(${out_var} "${_aliased}" PARENT_SCOPE)
    else()
        set(${out_var} "${tgt}" PARENT_SCOPE)
    endif()
endfunction()

function(yatsu_add_nro target)
    cmake_parse_arguments(PARSE_ARGV 1 NRO
        "NO_RUNTIME_OVERRIDE;EXCLUDE_FROM_ALL;NO_ICU"
        "TITLE;AUTHOR;VERSION;ICON;ROMFS;OUTPUT;CONFIG_NAME"
        "PLUGINS;ROMFS_FILES;ROMFS_DEPENDS"
    )
    if(NRO_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "yatsu_add_nro(${target}): unexpected arguments: ${NRO_UNPARSED_ARGUMENTS}")
    endif()
    foreach(_kw IN LISTS NRO_KEYWORDS_MISSING_VALUES)
        if(_kw MATCHES "^(TITLE|AUTHOR|VERSION|ICON|ROMFS|OUTPUT|CONFIG_NAME)$")
            message(FATAL_ERROR "yatsu_add_nro(${target}): missing value for keyword: ${_kw}")
        endif()
    endforeach()
    if(NRO_NO_RUNTIME_OVERRIDE AND NOT YATSU_EMBED_RUNTIME)
        message(FATAL_ERROR
            "yatsu_add_nro(${target}): NO_RUNTIME_OVERRIDE requires YATSU_EMBED_RUNTIME=ON")
    endif()
    if(NRO_NO_ICU AND NOT YATSU_EMBED_RUNTIME)
        message(FATAL_ERROR
            "yatsu_add_nro(${target}): NO_ICU requires YATSU_EMBED_RUNTIME=ON")
    endif()
    if(NOT NRO_TITLE)
        set(NRO_TITLE "${target}")
    endif()
    if(NOT DEFINED NRO_CONFIG_NAME)
        set(NRO_CONFIG_NAME "yatsu.ini")
    endif()
    if(NOT NRO_AUTHOR)
        set(NRO_AUTHOR "Yatsu")
    endif()
    if(NOT NRO_VERSION)
        set(NRO_VERSION "1.0.0")
    endif()
    if(NOT NRO_OUTPUT)
        set(NRO_OUTPUT "${CMAKE_BINARY_DIR}/${target}.nro")
    endif()

    set(_queue ${NRO_PLUGINS})
    set(_visited "")
    while(_queue)
        list(POP_FRONT _queue _item)
        _yatsu_ensure_plugin("${_item}")
        if(NOT TARGET "${_item}")
            message(FATAL_ERROR "yatsu_add_nro(${target}): unknown plugin target '${_item}'")
        endif()
        _yatsu_resolve_plugin_target(_real "${_item}")
        if(NOT _real IN_LIST _visited)
            list(APPEND _visited "${_real}")
            get_target_property(_deps "${_real}" YATSU_PLUGIN_DEPS)
            if(_deps)
                list(APPEND _queue ${_deps})
            endif()
        endif()
    endwhile()

    set(_keyed_plugins "")
    foreach(_p IN LISTS _visited)
        get_target_property(_sym "${_p}" YATSU_PLUGIN_SYMBOL)
        get_target_property(_prio "${_p}" YATSU_PLUGIN_PRIORITY)
        if(NOT _sym OR NOT DEFINED _prio OR _prio STREQUAL "_prio-NOTFOUND")
            message(FATAL_ERROR "yatsu_add_nro(${target}): target '${_p}' was not created with yatsu_add_plugin()")
        endif()
        get_target_property(_p_deps "${_p}" YATSU_PLUGIN_DEPS)
        foreach(_dep IN LISTS _p_deps)
            _yatsu_resolve_plugin_target(_real_dep "${_dep}")
            get_target_property(_dep_prio "${_real_dep}" YATSU_PLUGIN_PRIORITY)
            if(NOT DEFINED _dep_prio OR _dep_prio STREQUAL "_dep_prio-NOTFOUND")
                message(FATAL_ERROR "yatsu_add_nro(${target}): dependency '${_real_dep}' of '${_p}' was not created with yatsu_add_plugin()")
            endif()
            if(NOT _dep_prio LESS _prio)
                message(FATAL_ERROR
                    "yatsu_add_nro(${target}): plugin '${_p}' (priority ${_prio}) depends on '${_real_dep}' "
                    "(priority ${_dep_prio}); dependencies must have strictly smaller priority")
            endif()
        endforeach()
        string(LENGTH "${_prio}" _plen)
        set(_pad "${_prio}")
        while(_plen LESS 6)
            set(_pad "0${_pad}")
            string(LENGTH "${_pad}" _plen)
        endwhile()
        list(APPEND _keyed_plugins "${_pad}:${_p}:${_sym}")
    endforeach()
    list(SORT _keyed_plugins)

    set(_sorted_plugins "")
    set(_extern_decls "")
    set(_array_entries "")
    foreach(_entry IN LISTS _keyed_plugins)
        string(REPLACE ":" ";" _parts "${_entry}")
        list(GET _parts 1 _p)
        list(GET _parts 2 _sym)
        list(APPEND _sorted_plugins "${_p}")
        string(APPEND _extern_decls "extern const yatsu_plugin_desc_t ${_sym};\n")
        string(APPEND _array_entries "    &${_sym},\n")
    endforeach()

    list(LENGTH _sorted_plugins _plugin_count)
    string(REPLACE "\\" "\\\\" _escaped_title "${NRO_TITLE}")
    string(REPLACE "\"" "\\\"" _escaped_title "${_escaped_title}")
    string(REPLACE "\\" "\\\\" _escaped_config_name "${NRO_CONFIG_NAME}")
    string(REPLACE "\"" "\\\"" _escaped_config_name "${_escaped_config_name}")
    if(NRO_NO_RUNTIME_OVERRIDE)
        set(_runtime_override_lit "false")
    else()
        set(_runtime_override_lit "true")
    endif()

    set(_manifest_cpp "${CMAKE_CURRENT_BINARY_DIR}/${target}_manifest.cpp")
    set(_manifest_content "// Auto-generated by yatsu_add_nro(${target}) — do not edit.\n")
    string(APPEND _manifest_content "#include \"yatsu/plugin.h\"\n\n")
    string(APPEND _manifest_content "extern \"C\" {\n\n")
    string(APPEND _manifest_content "extern const char *const g_yatsu_default_title = \"${_escaped_title}\";\n")
    string(APPEND _manifest_content "extern const char *const g_yatsu_config_name = \"${_escaped_config_name}\";\n")
    string(APPEND _manifest_content "extern const bool g_yatsu_allow_runtime_override = ${_runtime_override_lit};\n\n")
    if(_plugin_count GREATER 0)
        string(APPEND _manifest_content "${_extern_decls}\n")
        string(APPEND _manifest_content "static const yatsu_plugin_desc_t *const k_yatsu_plugins[] = {\n")
        string(APPEND _manifest_content "${_array_entries}")
        string(APPEND _manifest_content "};\n\n")
        string(APPEND _manifest_content "extern const yatsu_plugin_desc_t *const *const g_yatsu_plugins = k_yatsu_plugins;\n")
        string(APPEND _manifest_content "extern const size_t g_yatsu_plugin_count = ${_plugin_count};\n")
    else()
        string(APPEND _manifest_content "extern const yatsu_plugin_desc_t *const *const g_yatsu_plugins = nullptr;\n")
        string(APPEND _manifest_content "extern const size_t g_yatsu_plugin_count = 0;\n")
    endif()
    string(APPEND _manifest_content "\n} // extern \"C\"\n")

    set(_write_manifest TRUE)
    if(EXISTS "${_manifest_cpp}")
        file(READ "${_manifest_cpp}" _existing_content)
        if(_existing_content STREQUAL _manifest_content)
            set(_write_manifest FALSE)
        endif()
    endif()
    if(_write_manifest)
        file(WRITE "${_manifest_cpp}" "${_manifest_content}")
    endif()

    if(YATSU_HORIZ_VARIANT STREQUAL "mirror")
        set(_elf_target "${target}")
        if(NRO_EXCLUDE_FROM_ALL)
            add_executable(${_elf_target} EXCLUDE_FROM_ALL "${_manifest_cpp}")
        else()
            add_executable(${_elf_target} "${_manifest_cpp}")
        endif()
    else()
        set(_elf_target "${target}_elf")
        add_executable(${_elf_target} EXCLUDE_FROM_ALL "${_manifest_cpp}")
    endif()
    set_target_properties(${_elf_target} PROPERTIES
        OUTPUT_NAME "${target}"
        LINKER_LANGUAGE CXX
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    )
    target_compile_options(${_elf_target} PRIVATE -fno-exceptions -fno-rtti)
    # Plugins precede yatsu::host so plugin archives (e.g. mmhoriz calling
    # minipal_horiz_* / getJit) resolve against CoreCLR archives in yatsu::host.
    target_link_libraries(${_elf_target} PRIVATE ${_sorted_plugins} yatsu::host)
    target_link_options(${_elf_target} PRIVATE
        -Wl,--gc-sections
        "-Wl,-Map,${CMAKE_BINARY_DIR}/${target}.map"
    )

    if(YATSU_HORIZ_VARIANT STREQUAL "mirror")
        target_link_options(${_elf_target} PRIVATE -rdynamic)
    else()
        if(NOT NX_ELF2NRO_EXE)
            message(FATAL_ERROR "yatsu_add_nro(${target}): elf2nro not found")
        endif()

        set_target_properties(${_elf_target} PROPERTIES SUFFIX ".elf")
        set(_nacp "${CMAKE_CURRENT_BINARY_DIR}/${target}.nacp")
        nx_generate_nacp(
            OUTPUT "${_nacp}"
            NAME "${NRO_TITLE}"
            AUTHOR "${NRO_AUTHOR}"
            VERSION "${NRO_VERSION}"
        )

        if(NRO_ICON)
            get_filename_component(_nro_icon "${NRO_ICON}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        elseif(NX_DEFAULT_ICON)
            set(_nro_icon "${NX_DEFAULT_ICON}")
        else()
            message(FATAL_ERROR "yatsu_add_nro(${target}): no icon provided and NX_DEFAULT_ICON is unset")
        endif()

        set(_romfs_arg "")
        set(_romfs_deps "")
        if(YATSU_EMBED_RUNTIME)
            if(NOT NRO_ROMFS AND NOT NRO_ROMFS_FILES AND NOT NRO_NO_ICU)
                set(_romfs_arg "--romfs=${YATSU_RUNTIME_ROMFS}")
                set(_romfs_deps yatsu_runtime_romfs "${YATSU_RUNTIME_ROMFS}")
            else()
                set(_rt_cmd_args ${YATSU_RUNTIME_ROMFS_BASE_ARGS})
                set(_rt_cmd_deps ${YATSU_RUNTIME_ROMFS_BASE_DEPS})
                if(NRO_NO_ICU)
                    list(APPEND _rt_cmd_args --no-icu)
                else()
                    list(APPEND _rt_cmd_args --icu "${YATSU_ICU_DATA}")
                    list(APPEND _rt_cmd_deps "${YATSU_ICU_DATA}")
                endif()
                set(_overlay_args "")
                set(_overlay_deps "")
                if(NRO_ROMFS)
                    get_filename_component(_romfs_dir "${NRO_ROMFS}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
                    list(APPEND _overlay_args --overlay-dir "${_romfs_dir}")
                endif()
                foreach(_spec IN LISTS NRO_ROMFS_FILES)
                    string(FIND "${_spec}" "=" _eq)
                    if(_eq LESS 1)
                        message(FATAL_ERROR "yatsu_add_nro(${target}): invalid ROMFS_FILES entry '${_spec}' (expected DEST=SRC)")
                    endif()
                    string(SUBSTRING "${_spec}" 0 ${_eq} _dest)
                    math(EXPR _src_off "${_eq} + 1")
                    string(SUBSTRING "${_spec}" ${_src_off} -1 _src)
                    get_filename_component(_src_abs "${_src}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
                    list(APPEND _overlay_args --overlay-file "${_dest}=${_src_abs}")
                    list(APPEND _overlay_deps "${_src_abs}")
                endforeach()
                set(_tgt_romfs "${CMAKE_CURRENT_BINARY_DIR}/${target}.romfs")
                set(_tgt_romfs_dep "${_tgt_romfs}.d")
                add_custom_command(
                    OUTPUT "${_tgt_romfs}"
                    COMMAND "${Python3_EXECUTABLE}" ${_rt_cmd_args}
                        ${_overlay_args}
                        --depfile "${_tgt_romfs_dep}"
                        --out "${_tgt_romfs}"
                    DEPENDS ${_rt_cmd_deps} ${_overlay_deps} ${NRO_ROMFS_DEPENDS}
                    DEPFILE "${_tgt_romfs_dep}"
                    COMMENT "Building embedded RomFS for ${target}"
                    VERBATIM
                )
                set(_romfs_arg "--romfs=${_tgt_romfs}")
                set(_romfs_deps "${_tgt_romfs}")
            endif()
        elseif(NRO_ROMFS OR NRO_ROMFS_FILES)
            set(_overlay_args "")
            set(_overlay_deps "")
            if(NRO_ROMFS)
                get_filename_component(_romfs_dir "${NRO_ROMFS}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
                if(NOT NRO_ROMFS_DEPENDS AND NOT IS_DIRECTORY "${_romfs_dir}")
                    message(FATAL_ERROR "yatsu_add_nro(${target}): cannot find romfs dir: ${_romfs_dir}")
                endif()
                list(APPEND _overlay_args --overlay-dir "${_romfs_dir}")
            endif()
            foreach(_spec IN LISTS NRO_ROMFS_FILES)
                string(FIND "${_spec}" "=" _eq)
                if(_eq LESS 1)
                    message(FATAL_ERROR "yatsu_add_nro(${target}): invalid ROMFS_FILES entry '${_spec}' (expected DEST=SRC)")
                endif()
                string(SUBSTRING "${_spec}" 0 ${_eq} _dest)
                math(EXPR _src_off "${_eq} + 1")
                string(SUBSTRING "${_spec}" ${_src_off} -1 _src)
                get_filename_component(_src_abs "${_src}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
                list(APPEND _overlay_args --overlay-file "${_dest}=${_src_abs}")
                list(APPEND _overlay_deps "${_src_abs}")
            endforeach()
            set(_tgt_romfs "${CMAKE_CURRENT_BINARY_DIR}/${target}.romfs")
            set(_tgt_romfs_dep "${_tgt_romfs}.d")
            add_custom_command(
                OUTPUT "${_tgt_romfs}"
                COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/romfs.py" build
                    ${_overlay_args}
                    --depfile "${_tgt_romfs_dep}"
                    --out "${_tgt_romfs}"
                DEPENDS "${PROJECT_SOURCE_DIR}/tools/romfs.py" ${_overlay_deps} ${NRO_ROMFS_DEPENDS}
                DEPFILE "${_tgt_romfs_dep}"
                COMMENT "Building RomFS for ${target}"
                VERBATIM
            )
            set(_romfs_arg "--romfs=${_tgt_romfs}")
            set(_romfs_deps "${_tgt_romfs}")
        endif()

        add_custom_command(
            OUTPUT "${NRO_OUTPUT}"
            COMMAND "${NX_ELF2NRO_EXE}"
                "$<TARGET_FILE:${_elf_target}>"
                "${NRO_OUTPUT}"
                "--icon=${_nro_icon}"
                "--nacp=${_nacp}"
                ${_romfs_arg}
            DEPENDS ${_elf_target} "${_nro_icon}" "${_nacp}" ${_romfs_deps}
            COMMENT "Building NRO ${NRO_OUTPUT}"
            VERBATIM
        )
        if(NRO_EXCLUDE_FROM_ALL)
            add_custom_target(${target} DEPENDS "${NRO_OUTPUT}")
        else()
            add_custom_target(${target} ALL DEPENDS "${NRO_OUTPUT}")
        endif()
        if(COMMAND dkp_set_target_file)
            dkp_set_target_file(${target} "${NRO_OUTPUT}")
        endif()
    endif()
endfunction()
