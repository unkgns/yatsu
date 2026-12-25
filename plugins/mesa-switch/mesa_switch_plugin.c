// Switch 1 Mesa NVK Vulkan driver plugin.
#include "yatsu/plugin.h"

#include <stdlib.h>

YATSU_DECLARE_SYMTAB(vulkan);

static void mesa_switch_on_init(const char* framework_dir, const char* app_dir)
{
    (void)framework_dir;
    (void)app_dir;
    if (yatsu_config_verbose()) {
        setenv("NVK_SWITCH_PERF_LOG", "1", 0);
    }
}

static const yatsu_sym_lib_t k_mesa_switch_lib = YATSU_SYM_LIB("vulkan", vulkan);

const yatsu_plugin_desc_t yatsu_plugin_mesa_switch_desc = {
    .name      = "mesa-switch",
    .on_init   = mesa_switch_on_init,
    .libs      = &k_mesa_switch_lib,
    .lib_count = 1,
};
