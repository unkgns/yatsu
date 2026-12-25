# MonoMod native plugin: mmhoriz JIT detours (yatsu::plugin::monomod)

yatsu_add_plugin(yatsu_plugin_monomod
    ALIAS yatsu::plugin::monomod
    SYMBOL yatsu_plugin_monomod_desc
    PRIORITY 70
    SOURCES
        monomod_plugin.c
        mmhoriz.c
        exhelper_linux_macos_arm64.S
)
