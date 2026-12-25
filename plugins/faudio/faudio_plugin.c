// FAudio plugin: exports faudio symbol table (XAudio2, FACT, F3DAudio, FAPO, stb_vorbis).
#include "yatsu/plugin.h"

YATSU_DEFINE_SYMTAB_PLUGIN(yatsu_plugin_faudio_desc, "faudio", "faudio", faudio);
