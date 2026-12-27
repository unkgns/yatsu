# Architecture

`yatsu` splits into four components:

- `runtime/`: .NET 10 `horiz` CoreCLR and BCL.
- `src/` and `include/`: CoreCLR host and Horizon POSIX/RomFS glue.
- `plugins/`: Statically linked plugins.
- `gears/`: Per-game recipes that pick plugins and provide configuration templates.

## Host runtime

Since Horizon has no memory overcommitment, CoreCLR runs in segment GC mode on
Switch. `mimalloc` handles `malloc`/`free` on the process heap.

Before booting CoreCLR, the host checks available heap and shows a Title
Takeover notice when launched in Applet Mode with too little memory.

At runtime, the host mounts the NRO's embedded RomFS (containing the .NET
BCL and ICU data) at `/romfs` and flushes logs and applet state before
`svcExitProcess()`.

## Symbol resolution and plugins

Switch homebrew generally does not use or provide a dynamic loader. At build
time, `tools/gen_symtab.py` inspects static archives with `nm` and emits sorted
symbol tables.

`src/registry.cpp` resolves `dlopen` and `dlsym` against the host and plugin
lookup tables first, forwarding misses to the system dynamic linker when one is
present (such as on the Linux mirror or a dynamically linked build).

Each plugin exports a `yatsu_plugin_desc_t` registered into a manifest by
`yatsu_add_nro()` in `cmake/YatsuPlugin.cmake`, with optional `on_init`,
`on_display_handoff`, `on_log_write`, `on_exit`, and `on_shutdown` callbacks.

| Plugin        | Role                                                                    |
|---------------|-------------------------------------------------------------------------|
| `mesa-switch` | Switch 1 Mesa NVK Vulkan driver (`"vulkan"`)                            |
| `ouncevk`     | Switch 2 OunceVK Vulkan driver (`"vulkan"`)                             |
| `sdl3`        | SDL3 video, audio, input, and `SDL_GPU` (`"sdl3"`)                      |
| `fna3d`       | FNA3D (`SDL_GPU` over Vulkan), MojoShader, and deferred display handoff |
| `faudio`      | FAudio (`XAudio2` / `FACT` / `F3DAudio` / `stb_vorbis`) over SDL3       |
| `fauxmod`     | FMOD Core and Studio via WAMR                                           |
| `fmod-sdl`    | FMOD_SDL audio output over SDL3                                         |
| `monomod`     | ARM64 JIT detour helpers for MonoMod `HorizSystem`                      |
| `splash`      | Startup splash screen                                                   |
| `diag`        | Opt-in stats monitor, memory, I/O, and exception probes                 |

## Gears and Linux mirror

Gears under `gears/<name>/` (or external directories passed via `YATSU_GEARS`)
link the host with the shared plugins a game needs, can define gear-local
plugins such as `gears/everest/plugins/lua54` for Everest's Lua 5.4 binding,
and ship reference `yatsu.ini` configurations.

We provide three gears: `gears/everest/` (`yatsu+everest`),
`gears/everest-installer/` (`yatsu+everest-installer`), and the unsupported
`gears/T/` (`yatsu+T`).

`src/mirror/mirror_host.cpp` provides Linux host hooks and weak Horizon SSL stubs
so the same `TARGET_HORIZ` CoreCLR configuration can run natively on ARM64 Linux.
