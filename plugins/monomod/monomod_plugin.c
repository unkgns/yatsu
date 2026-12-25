// MonoMod plugin: exports mmhoriz symbol table for dual-mapped ARM64 JIT detours.
#include "yatsu/plugin.h"

YATSU_DEFINE_SYMTAB_PLUGIN(yatsu_plugin_monomod_desc, "monomod", "mmhoriz", mmhoriz);
