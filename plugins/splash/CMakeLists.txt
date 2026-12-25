# Native startup splash plugin (yatsu::plugin::splash)

if(YATSU_IS_MIRROR)
    message(FATAL_ERROR "yatsu::plugin::splash requires a Horizon device target")
endif()

yatsu_add_plugin(yatsu_plugin_splash
    ALIAS yatsu::plugin::splash
    SYMBOL yatsu_plugin_splash_desc
    PRIORITY 20
    SOURCES
        splash_plugin.c
        startup_splash.c
)

target_include_directories(yatsu_plugin_splash
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
)
