# Building

Initialize all submodules first:

```sh
git submodule update --init --recursive
```

## Toolchain and portlibs

### Nix flake

The flake provides the Horizon toolchain, .NET 10 CoreCLR and BCL, ICU, and
Switch 1 Mesa NVK on `aarch64-linux` and `x86_64-linux`:

```sh
nix develop                  # shell with devkitPro, ICU, Mesa NVK, and CoreCLR
nix build .#devkit           # patched devkitPro + libnx + libounce
nix build .#clr-runtime-nx   # Switch 1 .NET 10 CoreCLR + BCL (or clr-runtime-ounce)
nix build .#mesa-nvk-nx      # Switch 1 Mesa NVK static archives
nix build .#ouncevk          # Switch 2 OunceVK static archive
```

Inside `nix develop`, CMake picks up `DEVKITPRO`, ICU, Mesa NVK, and CoreCLR
automatically from the shell environment (local `runtime/` and `build/icu-*`
take precedence if present).

### Manual setup

Without Nix, build the devkitPro overlay, ICU, and CoreCLR first:

```sh
# Repeat with --variant ounce for Switch 2
DEVKITPRO=/opt/devkitpro tools/dkp-overlay/build.sh
DEVKITPRO=/opt/devkitpro tools/build-icu.sh --variant nx

cd runtime
ROOTFS_DIR=/opt/devkitpro ./build.sh -s clr+libs -os horiz -arch arm64 -c Release -cross \
  --cmakeargs -DCMAKE_ICU_DIR=$PWD/../build/icu-horiz
```

## CMake build

By default (`YATSU_GEARS=NONE`), CMake builds only the minimal host:
`yatsu.nro` on Switch, `yatsu` on Linux mirror.

```sh
# Switch 1
DEVKITPRO=/opt/devkitpro cmake -S . -B build/nx -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/horiz-nx.cmake
cmake --build build/nx

# Switch 2
DEVKITPRO=/opt/devkitpro cmake -S . -B build/ounce -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/horiz-ounce.cmake
cmake --build build/ounce

# ARM64 Linux mirror
tools/build-icu.sh --variant mirror
cmake -S . -B build/mirror -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/horiz-mirror.cmake
cmake --build build/mirror
cmake --build build/mirror --target check
```

On mirror, `check` builds the opt-in `clr-smoke` assembly and runs CTest. If
invoking `ctest --test-dir build/mirror` directly, build `clr-smoke` first.

Enable gears with `-DYATSU_GEARS=...` (`everest`, `everest-installer`, `T`, or
`ALL`). `everest` requires `YATSU_MESA_DIR` (or `YATSU_OUNCEVK_DIR` on Switch 2)
and `FAUXMOD_FMOD_SDK`; `everest-installer` and `clr-smoke` require a .NET 10
SDK:

```sh
# Everest launcher + on-device installer
DEVKITPRO=/opt/devkitpro cmake -S . -B build/nx -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/horiz-nx.cmake \
  -DYATSU_GEARS="everest;everest-installer" \
  -DYATSU_MESA_DIR=/path/to/mesa-prefix \
  -DFAUXMOD_FMOD_SDK=/path/to/fmodstudioapi*.zip
cmake --build build/nx

# Smoke assembly (opt-in target)
ninja -C build/nx clr-smoke
```

## CMake options

| Option               | Default                           | Notes                                                         |
|----------------------|-----------------------------------|---------------------------------------------------------------|
| `YATSU_CLR_ROOT`     | `runtime/`                        | .NET 10 `horiz` runtime checkout or Nix store output          |
| `YATSU_ICU_DIR`      | `build/icu-{horiz,ounce,mirror}`  | Static ICU install prefix                                     |
| `YATSU_DKP_OVERLAY`  | `build/dkp-overlay`               | Patched `libnx`/`libounce` and `libsysbase`, if present       |
| `YATSU_MESA_DIR`     | `$YATSU_MESA_DIR`                 | Staged Switch 1 Mesa prefix                                   |
| `YATSU_OUNCEVK_DIR`  | `$YATSU_OUNCEVK_DIR`              | Staged Switch 2 OunceVK prefix                                |
| `FAUXMOD_FMOD_SDK`   | empty                             | Vendor FMOD SDK archive for fauxmod                           |
| `YATSU_GEARS`        | `NONE`                            | `NONE`, `ALL`, or names/paths such as `everest;everest-installer;/path/to/gear` |
| `YATSU_EMBED_RUNTIME`| `ON`                              | Embed .NET 10 BCL and ICU data in NRO RomFS (or `build/mirror/runtime`) |
| `YATSU_PLUGIN_SPLASH`| `ON` (`OFF` on mirror)            | Link startup splash plugin into gears                         |
| `YATSU_PLUGIN_DIAG`  | `OFF`                             | Link diagnostic probes                                        |
