# Opt-in diagnostic probes plugin (yatsu::plugin::diag)

if(YATSU_IS_MIRROR)
    message(FATAL_ERROR "yatsu::plugin::diag requires a Horizon device target")
endif()

yatsu_add_plugin(yatsu_plugin_diag
    ALIAS yatsu::plugin::diag
    SYMBOL yatsu_plugin_diag_desc
    PRIORITY 10
    SOURCES
        diag_plugin.c
        cxa_throw_trace.c
        heap_profile.c
        io_probe.c
        nx_stats.c
    WRAP_SYMBOLS
        malloc
        calloc
        realloc
        free
        memalign
        aligned_alloc
        posix_memalign
        _malloc_r
        _calloc_r
        _realloc_r
        _memalign_r
        _free_r
        _open_r
        _close_r
        _pread_r
        armICacheInvalidate
        exit
        _exit
        abort
        __cxa_throw
)
