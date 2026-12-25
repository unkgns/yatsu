# CoreCLR runtime host library (yatsu::host)

add_library(yatsu_host_headers INTERFACE)
add_library(yatsu::headers ALIAS yatsu_host_headers)
target_include_directories(yatsu_host_headers
    INTERFACE
        "${PROJECT_SOURCE_DIR}/include"
        "${YATSU_CLR_ROOT}/src/coreclr/pal/inc"
)

# Generate sorted static symbol tables for .NET BCL native libraries.
# System.Globalization.Native is resolved natively by CoreCLR's built-in
# GlobalizationResolveDllImport table in libSystem.Globalization.Native.a.
set(_sysnative_overrides "SystemNative_Socket=yatsu_SystemNative_Socket_hook")
if(YATSU_IS_MIRROR)
    list(APPEND _sysnative_overrides
        "SystemNative_HorizSslCreate=SystemNative_HorizSslCreate"
        "SystemNative_HorizSslDestroy=SystemNative_HorizSslDestroy"
        "SystemNative_HorizSslHandshake=SystemNative_HorizSslHandshake"
        "SystemNative_HorizSslRead=SystemNative_HorizSslRead"
        "SystemNative_HorizSslWrite=SystemNative_HorizSslWrite"
        "SystemNative_HorizSslGetCipherInfo=SystemNative_HorizSslGetCipherInfo"
        "SystemNative_HorizSslGetAlpnProtocol=SystemNative_HorizSslGetAlpnProtocol"
    )
endif()

yatsu_generate_symtab(
    OUT_VAR _symtab_sysnative
    ID system_native
    ARCHIVES "${YATSU_CLR_NATIVE}/libSystem.Native.a"
    INCLUDE_REGEX "^SystemNative_"
    OVERRIDES ${_sysnative_overrides}
)

yatsu_generate_symtab(
    OUT_VAR _symtab_compnative
    ID compression_native
    ARCHIVES
        "${YATSU_CLR_NATIVE}/libSystem.IO.Compression.Native.a"
        "${YATSU_CLR_NATIVE}/libbrotlidec.a"
        "${YATSU_CLR_NATIVE}/libbrotlienc.a"
    INCLUDE_REGEX
        "^CompressionNative_"
        "^Brotli(Decoder|Encoder)(CreateInstance|DestroyInstance|Decompress|DecompressStream|IsFinished|Compress|CompressStream|HasMoreOutput|SetParameter)$"
)

set(_host_sources
    config.cpp
    icu.cpp
    log.cpp
    main.cpp
    registry.cpp
    "${_symtab_sysnative}"
    "${_symtab_compnative}"
)

if(YATSU_IS_MIRROR)
    list(APPEND _host_sources mirror/mirror_host.cpp)
else()
    list(APPEND _host_sources
        heap.cpp
        romfs_vfs.cpp
        runtime_exit.cpp
        thread_pin.cpp
    )
endif()

# OBJECT library so strong overrides (__libnx_initheap, __libnx_exit,
# dlopen/dlsym/dlclose/dlerror/dladdr, runtime_exit_pal_terminate, main) are
# always placed directly on the executable link line ahead of
# libcoreclr_static.a and -lnx/-lounce.
add_library(yatsu_host OBJECT ${_host_sources})
add_library(yatsu::host ALIAS yatsu_host)

target_include_directories(yatsu_host
    PRIVATE
        "${YATSU_CLR_ROOT}/src/coreclr/hosts/inc"
        "${YATSU_ICU_DIR}/include"
)

target_compile_definitions(yatsu_host
    PRIVATE
        U_DISABLE_RENAMING=1
        "YATSU_EMBED_RUNTIME=$<BOOL:${YATSU_EMBED_RUNTIME}>"
)

target_compile_options(yatsu_host
    PRIVATE
        -Wall -Wextra -Wno-unused-parameter
        $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti>
)

set(_host_archive_libs
    "${YATSU_CLR_BIN}/libcoreclr_static.a"
    "${YATSU_CLR_NATIVE}/libSystem.Native.a"
    "${YATSU_CLR_NATIVE}/libSystem.Globalization.Native.a"
    "${YATSU_CLR_NATIVE}/libSystem.IO.Compression.Native.a"
    "${YATSU_CLR_MINIPAL}"
    "${YATSU_CLR_NATIVE}/libz.a"
    "${YATSU_CLR_NATIVE}/libbrotlidec.a"
    "${YATSU_CLR_NATIVE}/libbrotlienc.a"
    "${YATSU_CLR_NATIVE}/libbrotlicommon.a"
    "${YATSU_ICU_DIR}/lib/libicui18n.a"
    "${YATSU_ICU_DIR}/lib/libicuuc.a"
    "${YATSU_ICU_DIR}/lib/libicudata.a"
)

if(YATSU_IS_MIRROR OR OUNCE_SHARED)
    target_compile_definitions(yatsu_host PRIVATE YATSU_WRAP_DLFCN=1)
    target_link_options(yatsu_host
        PUBLIC
            -Wl,--wrap=dlopen  -Wl,-u,__wrap_dlopen
            -Wl,--wrap=dlsym   -Wl,-u,__wrap_dlsym
            -Wl,--wrap=dlclose -Wl,-u,__wrap_dlclose
            -Wl,--wrap=dlerror -Wl,-u,__wrap_dlerror
    )
endif()

if(YATSU_IS_MIRROR)
    target_compile_definitions(yatsu_host PUBLIC YATSU_HORIZ_MIRROR=1)
    # Resolve dlopen/dlsym/dlclose/dlerror/dladdr against glibc before scanning
    # libcoreclr_static.a so weak Horizon dlfcn-horiz.c stubs are not extracted.
    target_link_options(yatsu_host PUBLIC -Wl,-u,dladdr)
    target_link_libraries(yatsu_host
        PUBLIC
            yatsu::headers
            -Wl,--no-as-needed
            c
            dl
            -Wl,--as-needed
            -Wl,--start-group
            ${_host_archive_libs}
            -Wl,--end-group
            pthread
            m
    )
else()
    target_link_options(yatsu_host
        PUBLIC
            -Wl,--wrap=pthread_create -Wl,-u,__wrap_pthread_create
            -Wl,--wrap=FindDevice     -Wl,-u,__wrap_FindDevice
            -Wl,--wrap=chdir          -Wl,-u,__wrap_chdir
            -Wl,--wrap=realpath       -Wl,-u,__wrap_realpath
    )
    target_link_libraries(yatsu_host
        PUBLIC
            yatsu::headers
            ${_host_archive_libs}
            $<$<BOOL:${NINTENDO_SWITCH2}>:kaihen>
    )
endif()
