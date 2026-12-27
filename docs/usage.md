# Usage

For game-specific setups (Celeste / Everest and Terraria / tModLoader), see
[gears.md](gears.md).

## SD card layout

Each application lives under `/switch/<app>/`:

```text
/switch/<app>/
├── yatsu.nro                # host NRO
├── yatsu.ini                # configuration overrides
├── stdout.log
├── stderr.log
├── diag.log
├── logs/                    # rotated logs
├── runtime/                 # optional directory or per-file runtime overrides
└── app/                     # managed application files
```

By default, each NRO embeds the .NET 10 `Microsoft.NETCore.App` BCL and ICU data
in its `/romfs` section. Runtime files resolve per file from `<nro_dir>`, then
`runtime/`, then the NRO's embedded `/romfs`. Drop a `.dll` or `icudt77l.dat`
next to the NRO or into `runtime/` to override it without rebuilding the NRO.

## Configuration (`yatsu.ini`)

Config layers load in order, with later layers overriding earlier ones:

1. Built-in defaults
2. `/romfs/yatsu.ini`
3. `<nro_dir>/<config_name>` (`yatsu.ini` by default)
4. CLI `.ini` path, or CLI `.dll` entry and managed arguments

Relative path resolution depends on where a path is specified:

- CLI `.ini` and `.dll` paths resolve against the working directory at launch.
- Relative paths in `yatsu.ini` (`entry`, `framework_dir`, `icu_data`, logs) resolve against `<base_dir>` (the CLI `.ini` directory, or `<nro_dir>`).
- Relative `probe_dirs` entries resolve against `entry`'s parent directory.

```ini
[app]
entry = app/HelloWorld.dll
title = Yatsu
# splash = true
# probe_dirs = libs
# args = --example

[runtime]
# framework_dir = runtime
# icu_data = runtime/icudt77l.dat
# gc_segment_mb = 16
bgc = true
tc = false
pgo = false
gc_precise = false

[log]
stdout = stdout.log
stderr = stderr.log
keep = 3
verbose = false
perfmap = false

[diag]
file = diag.log
stats = true
heap_profile = false
interval = 5
```

| Section     | Keys                                                                                             | Notes                                                  |
|-------------|--------------------------------------------------------------------------------------------------|--------------------------------------------------------|
| `[app]`     | `base_dir`, `entry`, `title`, `splash`, `probe_dirs`, `args`                                     | Entry assembly, splash title, extra TPA dirs, CLI args |
| `[runtime]` | `framework_dir`, `icu_data`, `runtime_override`, `gc_segment_mb`, `bgc`, `tc`, `pgo`, `gc_precise`, `host_core_mask` | CoreCLR, override gating, and CPU affinity options |
| `[log]`     | `stdout`, `stderr`, `keep`, `verbose`, `perfmap`                                                 | Set a log path to `none` to disable it                 |
| `[diag]`    | `file`, `stats`, `heap_profile`, `interval`, `stats_interval`, `heap_interval`                   | Requires `YATSU_PLUGIN_DIAG=ON`; intervals are seconds |
| `[env]`     | `KEY = VALUE`                                                                                    | Applied before plugin init                             |

## Logging

On Switch, `stdout` and `stderr` write to `stdout.log` and `stderr.log` as well
as `svcOutputDebugString`.

On startup, existing non-empty logs move into `logs/`, keeping up to `[log] keep`
files per stream.
