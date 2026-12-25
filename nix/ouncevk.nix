# SPDX-License-Identifier: MIT
{
  pkgs,
  devkit,
  ouncevkSrc,
}:

let
  pythonForMesa = pkgs.python3.withPackages (ps: [
    ps.mako
    ps.packaging
    ps.pyyaml
  ]);

  buildStamp = ouncevkSrc.rev or "yatsu-ouncevk-26.2.2";

  # Custom Horizon (newlib) Rust sysroot built offline from nixpkgs rustLibSrc.
  horizonRustSysroot = pkgs.stdenv.mkDerivation {
    pname = "yatsu-rust-sysroot-ounce";
    version = pkgs.rustc.version;

    dontUnpack = true;
    dontConfigure = true;
    dontStrip = true;
    dontFixup = true;

    nativeBuildInputs = [
      pkgs.cargo
      pkgs.python3
      pkgs.rustc
    ];

    buildPhase = ''
      runHook preBuild

      DEVKITPRO="${devkit}/opt/devkitpro"
      TARGET_DIR="$TMPDIR/target-spec"
      RUST_SRC="$TMPDIR/rust-src"
      CRATE_DIR="$TMPDIR/crate"
      mkdir -p "$TARGET_DIR" "$RUST_SRC" "$CRATE_DIR/src" "$CRATE_DIR/.cargo"

      cp "${ouncevkSrc}/switch2/toolchain/rust/aarch64-switch-horizon.json" "$TARGET_DIR/"

      # Stage rustLibSrc with a writable copy of std/ to patch Horizon set_perm.
      for entry in "${pkgs.rustPlatform.rustLibSrc}"/* "${pkgs.rustPlatform.rustLibSrc}"/.cargo; do
        base="$(basename "$entry")"
        if [ "$base" = "std" ]; then
          cp -r "$entry" "$RUST_SRC/std"
          chmod -R u+w "$RUST_SRC/std"
        else
          ln -s "$entry" "$RUST_SRC/$base"
        fi
      done

      python3 - "$RUST_SRC/std/src/sys/fs/unix.rs" <<'PY'
import sys

p = sys.argv[1]
with open(p, "r", encoding="utf-8") as f:
    src = f.read()

guard = 'any(target_os = "espidf", target_os = "horizon") => {'
if guard not in src:
    target = (
        "        _ => {\n"
        "            cvt_r(|| unsafe {\n"
        "                libc::fchmodat(libc::AT_FDCWD, p.as_ptr(), perm.mode, 0)\n"
        "            })\n"
        "            .map(|_| ())\n"
        "        }"
    )
    assert target in src, "expected fchmodat fallback arm in std/src/sys/fs/unix.rs"
    repl = (
        "        any(target_os = \"espidf\", target_os = \"horizon\") => {\n"
        "            cvt_r(|| unsafe { libc::chmod(p.as_ptr(), perm.mode) }).map(|_| ())\n"
        "        }\n"
        + target
    )
    src = src.replace(target, repl, 1)
    with open(p, "w", encoding="utf-8") as f:
        f.write(src)
PY

      cat > "$CRATE_DIR/Cargo.toml" <<'EOF'
[package]
name = "horizon-sysroot"
version = "0.0.0"
edition = "2021"

[lib]
crate-type = ["rlib"]
path = "src/lib.rs"

[profile.release]
panic = "abort"
EOF
      printf '#![no_main]\n' > "$CRATE_DIR/src/lib.rs"

      cat > "$CRATE_DIR/.cargo/config.toml" <<EOF
[source.crates-io]
replace-with = "vendored-sources"

[source.vendored-sources]
directory = "${pkgs.rustPlatform.rustLibSrc}/vendor"
EOF

      (
        cd "$CRATE_DIR"
        HOME="$TMPDIR" \
        CARGO_HOME="$TMPDIR/cargo" \
        RUSTC_BOOTSTRAP=1 \
        RUSTC="${pkgs.rustc}/bin/rustc" \
        __CARGO_TESTS_ONLY_SRC_ROOT="$RUST_SRC" \
        RUST_TARGET_PATH="$TARGET_DIR" \
        RUSTFLAGS="-Zunstable-options -L $DEVKITPRO/devkitA64/aarch64-none-elf/lib/pic -L $DEVKITPRO/devkitA64/aarch64-none-elf/lib" \
          cargo build --offline --release -j"$NIX_BUILD_CORES" \
            -Zbuild-std=core,alloc,std,panic_abort \
            --target aarch64-switch-horizon
      )

      runHook postBuild
    '';

    installPhase = ''
      runHook preInstall

      TARGET_LIB_DIR="$out/lib/rustlib/aarch64-switch-horizon/lib"
      mkdir -p "$TARGET_LIB_DIR"
      cp "$TMPDIR/crate/target/aarch64-switch-horizon/release/deps"/*.rlib \
         "$TMPDIR/crate/target/aarch64-switch-horizon/release/deps"/*.rmeta \
         "$TARGET_LIB_DIR/"

      HOST_RUSTLIB="$(${pkgs.rustc}/bin/rustc --print sysroot)/lib/rustlib"
      for entry in "$HOST_RUSTLIB"/*; do
        name="$(basename "$entry")"
        if [ ! -e "$out/lib/rustlib/$name" ]; then
          ln -s "$entry" "$out/lib/rustlib/$name"
        fi
      done

      runHook postInstall
    '';
  };
in
pkgs.stdenv.mkDerivation {
  pname = "yatsu-ouncevk";
  version = "26.2.2";

  src = ouncevkSrc;

  nativeBuildInputs = [
    pkgs.meson
    pkgs.mesa.cross_tools
    pkgs.ninja
    pkgs.pkg-config
    pkgs.rust-bindgen-unwrapped
    pkgs.rust-cbindgen
    pythonForMesa
    pkgs.rustc
  ];

  dontConfigure = true;
  dontStrip = true;
  dontFixup = true;

  postPatch = ''
    python3 - src/nouveau/vulkan/meson.build "${buildStamp}" <<'PY'
import json, sys

p, stamp = sys.argv[1], sys.argv[2]
with open(p, "r", encoding="utf-8") as f:
    src = f.read()

old_cmd = "str(time.time_ns())"
assert old_cmd in src, "expected time.time_ns() build stamp in src/nouveau/vulkan/meson.build"
src = src.replace(old_cmd, json.dumps(stamp), 1)
src = src.replace("build_always_stale : true,", "build_always_stale : false,", 1)

with open(p, "w", encoding="utf-8") as f:
    f.write(src)
PY
  '';

  buildPhase = ''
    runHook preBuild

    export DEVKITPRO="${devkit}/opt/devkitpro"
    TOOLS="$DEVKITPRO/devkitA64/bin/aarch64-none-elf"
    SRC_ROOT="$PWD"
    CROSS_INC="$TMPDIR/switch-cross-include"
    BIN_DIR="$TMPDIR/bin"
    STUB_LIB_DIR="$TMPDIR/stub-lib"
    mkdir -p "$CROSS_INC/libdrm" "$BIN_DIR" "$STUB_LIB_DIR" subprojects/packagecache

    # Stage libdrm headers and OunceVK Horizon stub headers.
    cp "${pkgs.libdrm.dev}/include/xf86drm.h" "${pkgs.libdrm.dev}/include/xf86drmMode.h" "$CROSS_INC/"
    cp -r "${pkgs.libdrm.dev}/include/libdrm/." "$CROSS_INC/"
    cp -r "${pkgs.libdrm.dev}/include/libdrm/." "$CROSS_INC/libdrm/"
    cp -r switch2/toolchain/cross-include/. "$CROSS_INC/"

    # Populate Meson subprojects/packagecache for offline --wrap-mode=nodownload.
    cp "${pkgs.fetchurl {
      url = "https://static.crates.io/crates/paste/1.0.14/download";
      sha256 = "de3145af08024dea9fa9914f381a17b8fc6034dfb00f3a84013f7ff43f29ed4c";
    }}" subprojects/packagecache/paste-1.0.14.tar.gz
    cp "${pkgs.fetchurl {
      url = "https://static.crates.io/crates/proc-macro2/1.0.86/download";
      sha256 = "5e719e8df665df0d1c8fbfd238015744736151d4445ec0836b8e628aae103b77";
    }}" subprojects/packagecache/proc-macro2-1.0.86.tar.gz
    cp "${pkgs.fetchurl {
      url = "https://static.crates.io/crates/quote/1.0.35/download";
      sha256 = "291ec9ab5efd934aaf503a6466c5d5251535d108ee747472c3977cc5acc868ef";
    }}" subprojects/packagecache/quote-1.0.35.tar.gz
    cp "${pkgs.fetchurl {
      url = "https://static.crates.io/crates/rustc-hash/2.1.1/download";
      sha256 = "357703d41365b4b27c590e3ed91eabb1b663f07c4c084095e60cbed4362dff0d";
    }}" subprojects/packagecache/rustc-hash-2.1.1.tar.gz
    cp "${pkgs.fetchurl {
      url = "https://static.crates.io/crates/syn/2.0.87/download";
      sha256 = "25aa4ce346d03a6dcd68dd8b4010bcb74e54e62c90c573f394c46eae99aba32d";
    }}" subprojects/packagecache/syn-2.0.87.tar.gz
    cp "${pkgs.fetchurl {
      url = "https://static.crates.io/crates/unicode-ident/1.0.12/download";
      sha256 = "3354b9ac3fae1ff6755cb6db53683adb661634f67557942dea4facebec0fee4b";
    }}" subprojects/packagecache/unicode-ident-1.0.12.tar.gz

    # Empty libdl.a satisfies Meson's -ldl probe.
    "$TOOLS-ar" rcs "$STUB_LIB_DIR/libdl.a"

    CLANG_RES_DIR="$(${pkgs.llvmPackages.clang-unwrapped}/bin/clang -print-resource-dir)/include"

    cat > "$BIN_DIR/bindgen-ounce" <<EOF
#!${pkgs.bash}/bin/bash
set -e
BINDGEN_BIN="${pkgs.rust-bindgen-unwrapped}/bin/bindgen"
export LIBCLANG_PATH="${pkgs.llvmPackages.libclang.lib}/lib"

case "\$*" in
    *--version*) exec "\$BINDGEN_BIN" "\$@" ;;
esac

SHIM="${./mesa-shims}/bindgen-atomic-shim.h"
CROSS_INC="$CROSS_INC"
CLANG_RES_DIR="$CLANG_RES_DIR"
NEWLIB_INC="$DEVKITPRO/devkitA64/aarch64-none-elf/include"
LIBOUNCE_INC="$DEVKITPRO/libounce/include"
LIBOUNCE_BSD="$DEVKITPRO/libounce/external/bsd/include"

inject_done=0
set -- "\$@" "__BINDGEN_WRAPPER_END__"
while [ "\$1" != "__BINDGEN_WRAPPER_END__" ]; do
    arg="\$1"
    shift
    set -- "\$@" "\$arg"
    if [ "\$arg" = "--" ] && [ "\$inject_done" = "0" ]; then
        set -- "\$@" "--target=aarch64-none-elf" \
            "-nostdlibinc" \
            "-include" "\$SHIM" \
            "-isystem" "\$CROSS_INC" \
            "-isystem" "\$CLANG_RES_DIR" \
            "-isystem" "\$NEWLIB_INC" \
            "-isystem" "\$LIBOUNCE_INC" \
            "-isystem" "\$LIBOUNCE_BSD" \
            "-D__SWITCH__" \
            "-D__SWITCH2__" \
            "-D_GNU_SOURCE"
        inject_done=1
    fi
done
shift

export BINDGEN_EXTRA_CLANG_ARGS="--target=aarch64-none-elf -nostdlibinc -include \$SHIM -isystem \$CROSS_INC -isystem \$CLANG_RES_DIR -isystem \$NEWLIB_INC -isystem \$LIBOUNCE_INC -isystem \$LIBOUNCE_BSD -D__SWITCH__ -D__SWITCH2__ -D_GNU_SOURCE"

exec "\$BINDGEN_BIN" "\$@"
EOF
    chmod +x "$BIN_DIR/bindgen-ounce"

    cat > "$BIN_DIR/rustc-ounce" <<EOF
#!${pkgs.bash}/bin/bash
set -euo pipefail
RUSTC_BIN="${pkgs.rustc}/bin/rustc"

is_sanity=0
for arg in "\$@"; do
    case "\$arg" in
        *sanity_check_for_rust.rs*|*sanitycheckrs.rs*|*meson-private/sanity.rs)
            is_sanity=1
            ;;
    esac
done

ARGS=()
skip_next=0
for arg in "\$@"; do
    if [ "\$skip_next" -eq 1 ]; then
        skip_next=0
        case "\$arg" in
            linker=*) continue ;;
        esac
        ARGS+=("-C" "\$arg")
        continue
    fi
    case "\$arg" in
        -Clinker=*) continue ;;
        -C) skip_next=1 ;;
        *) ARGS+=("\$arg") ;;
    esac
done

if [ "\$is_sanity" -eq 1 ]; then
    exec "\$RUSTC_BIN" -C linker="${pkgs.stdenv.cc}/bin/cc" "\''${ARGS[@]}"
fi

export RUSTC_BOOTSTRAP=1
export RUST_TARGET_PATH="$SRC_ROOT/switch2/toolchain/rust"
exec "\$RUSTC_BIN" -Zunstable-options \
    --sysroot "${horizonRustSysroot}" \
    --target aarch64-switch-horizon \
    -L "$DEVKITPRO/devkitA64/aarch64-none-elf/lib/pic" \
    -L "$DEVKITPRO/devkitA64/aarch64-none-elf/lib" \
    "\''${ARGS[@]}"
EOF
    chmod +x "$BIN_DIR/rustc-ounce"

    cat > "$TMPDIR/horizon.cross" <<EOF
[constants]
cpu_args = [
    '-mcpu=cortex-a78c+crypto',
    '-mtp=soft',
    '-fPIC',
    '-ftls-model=local-exec',
  ]
compile_args = [
    '-D__SWITCH__',
    '-D__SWITCH2__',
    '-D_GNU_SOURCE',
    '-D_DEFAULT_SOURCE',
    '-I$CROSS_INC',
    '-I$DEVKITPRO/portlibs/switch/include',
    '-isystem', '$DEVKITPRO/libounce/include',
    '-isystem', '$DEVKITPRO/libounce/external/bsd/include',
    '-include', 'alloca.h',
  ] + cpu_args + [
    '-O2',
    '-ffunction-sections',
    '-fdata-sections',
  ]
link_args = cpu_args + [
    '-L$STUB_LIB_DIR',
    '-L$DEVKITPRO/portlibs/switch/lib',
    '-lc',
    '-lm',
  ]

[binaries]
c = '$DEVKITPRO/devkitA64/bin/aarch64-none-elf-gcc'
cpp = '$DEVKITPRO/devkitA64/bin/aarch64-none-elf-g++'
ar = '$DEVKITPRO/devkitA64/bin/aarch64-none-elf-gcc-ar'
strip = '$DEVKITPRO/devkitA64/bin/aarch64-none-elf-strip'
pkg-config = '$DEVKITPRO/portlibs/switch2/bin/aarch64-none-elf-pkg-config'
rust = '$BIN_DIR/rustc-ounce'
bindgen = '$BIN_DIR/bindgen-ounce'
cbindgen = '${pkgs.rust-cbindgen}/bin/cbindgen'

[built-in options]
c_args = compile_args
cpp_args = compile_args
c_link_args = link_args
cpp_link_args = link_args

[host_machine]
system = 'horizon'
cpu_family = 'aarch64'
cpu = 'cortex-a57'
endian = 'little'

[target_machine]
system = 'horizon'
cpu_family = 'aarch64'
cpu = 'cortex-a57'
endian = 'little'
EOF

    cat > "$TMPDIR/native_tools.ini" <<EOF
[binaries]
c = '${pkgs.stdenv.cc}/bin/cc'
cpp = '${pkgs.stdenv.cc}/bin/c++'
rust = '${pkgs.rustc}/bin/rustc'
bindgen = '$BIN_DIR/bindgen-ounce'
cbindgen = '${pkgs.rust-cbindgen}/bin/cbindgen'
python3 = '${pythonForMesa}/bin/python3'
python = '${pythonForMesa}/bin/python3'
mesa_clc = '${pkgs.mesa.cross_tools}/bin/mesa_clc'
vtn_bindgen2 = '${pkgs.mesa.cross_tools}/bin/vtn_bindgen2'
EOF

    meson setup "$TMPDIR/build" \
      --cross-file="$TMPDIR/horizon.cross" \
      --native-file="$TMPDIR/native_tools.ini" \
      --wrap-mode=nodownload \
      --buildtype=release \
      -Dmesa-clc=system \
      -Dprecomp-compiler=system \
      -Dllvm=disabled \
      -Dspirv-tools=disabled \
      -Dvulkan-drivers=nouveau \
      -Dvideo-codecs= \
      -Dvulkan-layers= \
      -Dvulkan-beta=false \
      -Dshader-cache=enabled \
      -Dshader-cache-max-size=256M \
      -Dxmlconfig=disabled \
      -Ddriconf-policy=defaults-only \
      -Dzstd=disabled \
      -Dlibunwind=disabled \
      -Dlmsensors=disabled \
      -Dvalgrind=disabled \
      -Dperfetto=false \
      -Dandroid-libbacktrace=disabled \
      -Dbuild-tests=false \
      -Dgallium-drivers= \
      -Dplatforms= \
      -Dglx=disabled \
      -Degl=disabled \
      -Dgbm=disabled \
      -Dopengl=false \
      -Dgles1=disabled \
      -Dgles2=disabled \
      -Dnvk-libounce-nx="$DEVKITPRO/libounce"

    HEADLESS_ARCHIVES=(
      src/nouveau/vulkan/libnvk.a
      src/nouveau/vulkan/libnvk_native_map.a
      src/nouveau/compiler/libnak.a
      src/nouveau/compiler/libnak_rs.a
      src/compiler/rust/libcompiler_c_helpers.a
      src/nouveau/nil/libnil.a
      src/nouveau/nil/liblibnil_format_table.a
      src/nouveau/headers/libnvidia_headers_c.a
      src/nouveau/mme/libnouveau_mme.a
      src/nouveau/winsys/libnouveau_ws.a
      src/compiler/spirv/libvtn.a
      src/compiler/nir/libnir.a
      src/compiler/libcompiler.a
      src/vulkan/util/libvulkan_util.a
      src/util/libxmlconfig.a
      src/util/libmesa_util.a
      src/util/libmesa_util_simd.a
      src/util/blake3/libblake3.a
      src/c11/impl/libmesa_util_c11.a
    )
    ninja -C "$TMPDIR/build" -j"$NIX_BUILD_CORES" "''${HEADLESS_ARCHIVES[@]}"

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    export DEVKITPRO="${devkit}/opt/devkitpro"
    TOOLS="$DEVKITPRO/devkitA64/bin/aarch64-none-elf"
    BUILD_DIR="$TMPDIR/build"
    ZLIB_ARCHIVE="$DEVKITPRO/portlibs/switch/lib/libz.a"

    DRIVER_ARCHIVES=(
      "$BUILD_DIR/src/nouveau/vulkan/libnvk_native_map.a"
      "$BUILD_DIR/src/nouveau/compiler/libnak.a"
      "$BUILD_DIR/src/nouveau/compiler/libnak_rs.a"
      "$BUILD_DIR/src/compiler/rust/libcompiler_c_helpers.a"
      "$BUILD_DIR/src/nouveau/nil/libnil.a"
      "$BUILD_DIR/src/nouveau/nil/liblibnil_format_table.a"
      "$BUILD_DIR/src/nouveau/headers/libnvidia_headers_c.a"
      "$BUILD_DIR/src/nouveau/mme/libnouveau_mme.a"
      "$BUILD_DIR/src/nouveau/winsys/libnouveau_ws.a"
      "$BUILD_DIR/src/compiler/spirv/libvtn.a"
      "$BUILD_DIR/src/compiler/nir/libnir.a"
      "$BUILD_DIR/src/compiler/libcompiler.a"
      "$BUILD_DIR/src/vulkan/util/libvulkan_util.a"
      "$BUILD_DIR/src/util/libxmlconfig.a"
      "$BUILD_DIR/src/util/libmesa_util.a"
      "$BUILD_DIR/src/util/libmesa_util_simd.a"
      "$BUILD_DIR/src/util/blake3/libblake3.a"
      "$BUILD_DIR/src/c11/impl/libmesa_util_c11.a"
    )

    mapfile -t NVK_OBJECTS < <(
      cd "$BUILD_DIR" && "$TOOLS-ar" t src/nouveau/vulkan/libnvk.a | sort -u | while read -r member; do
        case "$member" in
          /*) echo "$member" ;;
          *) echo "$BUILD_DIR/$member" ;;
        esac
      done
    )

    # Prelink into a single relocatable object with localized Mesa/zlib internals,
    # matching switch2/build/package-portlib.sh.
    "$TOOLS-ld" -r --force-group-allocation -o "$TMPDIR/vulkan.o" \
      "''${NVK_OBJECTS[@]}" \
      --start-group "''${DRIVER_ARCHIVES[@]}" "$ZLIB_ARCHIVE" --end-group

    POSIX_SHIMS=(
      getuid geteuid getgid getegid sysconf pthread_sigmask posix_memalign secure_getenv
    )
    OBJCOPY_FLAGS=(
      --wildcard
      "--keep-global-symbol=vk[A-Z]*"
      "--keep-global-symbol=ouncevk_profile_*"
      "--keep-global-symbol=__nx_gpu_exit"
    )
    for sym in "''${POSIX_SHIMS[@]}"; do
      OBJCOPY_FLAGS+=("--keep-global-symbol=$sym" "--weaken-symbol=$sym")
    done
    "$TOOLS-objcopy" "''${OBJCOPY_FLAGS[@]}" "$TMPDIR/vulkan.o"

    mkdir -p "$out/lib/pkgconfig" "$out/include/ouncevk" "$out/share/licenses/ouncevk"
    "$TOOLS-ar" rcs "$out/lib/libouncevk.a" "$TMPDIR/vulkan.o"
    echo 'INPUT(-louncevk -lstdc++ -lm)' > "$out/lib/libvulkan.a"

    cp -r include/vulkan include/vk_video include/KHR "$out/include/"
    cp include/ouncevk/profile.h "$out/include/ouncevk/"

    VERSION="$(sed -n '1p' VERSION)"
    cat > "$out/lib/pkgconfig/vulkan.pc" <<EOF
prefix=\''${pcfiledir}/../..
includedir=\''${prefix}/include
libdir=\''${prefix}/lib

Name: vulkan
Description: Vulkan for Switch 2 (OunceVK)
Version: $VERSION
Libs: -L\''${libdir} -lvulkan
Cflags: -I\''${includedir} -D__SWITCH2__
EOF

    cp docs/license.rst "$out/share/licenses/ouncevk/mesa-license.rst"
    if [ -f "$DEVKITPRO/portlibs/switch/licenses/switch-zlib/LICENSE" ]; then
      cp "$DEVKITPRO/portlibs/switch/licenses/switch-zlib/LICENSE" "$out/share/licenses/ouncevk/zlib-license.txt"
    fi
    if [ -f switch2/README.md ]; then
      cp switch2/README.md "$out/share/licenses/ouncevk/README.md"
    fi

    runHook postInstall
  '';

  meta = {
    description = "OunceVK Vulkan driver for Nintendo Switch 2";
  };
}
