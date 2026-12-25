# SPDX-License-Identifier: MIT
{
  pkgs,
  devkit,
  mesaSrc,
}:

let
  # Use native pkgs.rustc on aarch64-linux (already has aarch64-unknown-linux-gnu
  # target rlibs) and cross-target rustc on x86_64-linux.
  rustcForMesa =
    if pkgs.stdenv.hostPlatform.isAarch64 then
      pkgs.rustc
    else
      pkgs.pkgsCross.aarch64-multiplatform.buildPackages.rustc;

  pythonForMesa = pkgs.python3.withPackages (ps: [
    ps.mako
    ps.packaging
    ps.pyyaml
  ]);
in
pkgs.stdenv.mkDerivation {
  pname = "yatsu-mesa-nvk-nx";
  version = "26.3.1";

  src = mesaSrc;

  nativeBuildInputs = [
    pkgs.cmake
    pkgs.meson
    pkgs.mesa.cross_tools
    pkgs.ninja
    pkgs.pkg-config
    pkgs.rust-bindgen-unwrapped
    pkgs.rust-cbindgen
    pythonForMesa
    rustcForMesa
  ];

  dontConfigure = true;
  dontStrip = true;
  dontFixup = true;

  postPatch = ''
    python3 - src/nouveau/vulkan/rust_switch_stubs.c <<'PY'
import re, sys
p = sys.argv[1]
with open(p, "r", encoding="utf-8") as f:
    src = f.read()
patched, n = re.subn(
    r"(?:__attribute__\(\(weak\)\)\s*)?int\s+posix_memalign\s*\([^)]*\)\s*\{[^}]*\}\n?",
    "",
    src,
    count=1,
)
assert n == 1, "expected posix_memalign stub in rust_switch_stubs.c"
with open(p, "w", encoding="utf-8") as f:
    f.write(patched)
PY
  '';

  buildPhase = ''
    runHook preBuild

    export DEVKITPRO="${devkit}/opt/devkitpro"
    TOOLS="$DEVKITPRO/devkitA64/bin/aarch64-none-elf"
    SHIMS_DIR="$TMPDIR/mesa-shims"
    BIN_DIR="$TMPDIR/bin"
    STUB_LIB_DIR="$TMPDIR/stub-lib"
    mkdir -p "$SHIMS_DIR" "$BIN_DIR" "$STUB_LIB_DIR" subprojects/packagecache

    cp "${./mesa-shims}/bindgen-atomic-shim.h" "$SHIMS_DIR/"
    cp "${./mesa-shims}/nouveau.h" "$SHIMS_DIR/"
    cp "${./mesa-shims}/nv_device_info.h" "$SHIMS_DIR/"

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

    # Empty stub archives so Meson's -ldl / -lrt / -lutil link checks pass.
    printf 'void __mesa_switch_stub_lib(void) {}\n' > "$TMPDIR/stub_posix.c"
    "$TOOLS-gcc" -mcpu=cortex-a57+crc+crypto -mtp=soft -fPIC \
      -c "$TMPDIR/stub_posix.c" -o "$TMPDIR/stub_posix.o"
    for libname in libdl.a librt.a libutil.a; do
      "$TOOLS-ar" rcs "$STUB_LIB_DIR/$libname" "$TMPDIR/stub_posix.o"
    done

    CLANG_RES_DIR="$(${pkgs.llvmPackages.clang-unwrapped}/bin/clang -print-resource-dir)/include"

    cat > "$BIN_DIR/bindgen-switch" <<EOF
#!${pkgs.bash}/bin/bash
set -e
BINDGEN_BIN="${pkgs.rust-bindgen-unwrapped}/bin/bindgen"
export LIBCLANG_PATH="${pkgs.llvmPackages.libclang.lib}/lib"

case "\$*" in
    *--version*) exec "\$BINDGEN_BIN" "\$@" ;;
esac

SHIM="$SHIMS_DIR/bindgen-atomic-shim.h"
EXTRA_INC="$SHIMS_DIR"
CLANG_RES_DIR="$CLANG_RES_DIR"
SWITCH_SYS_INCLUDE="$DEVKITPRO/devkitA64/aarch64-none-elf/include"
SWITCH_LIBNX_INCLUDE="$DEVKITPRO/libnx/include"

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
            "-isystem" "\$EXTRA_INC" \
            "-isystem" "\$CLANG_RES_DIR" \
            "-isystem" "\$SWITCH_SYS_INCLUDE" \
            "-isystem" "\$SWITCH_LIBNX_INCLUDE"
        inject_done=1
    fi
done
shift

export BINDGEN_EXTRA_CLANG_ARGS="--target=aarch64-none-elf -nostdlibinc -include \$SHIM -isystem \$EXTRA_INC -isystem \$CLANG_RES_DIR -isystem \$SWITCH_SYS_INCLUDE -isystem \$SWITCH_LIBNX_INCLUDE"

exec "\$BINDGEN_BIN" "\$@"
EOF
    chmod +x "$BIN_DIR/bindgen-switch"

    cat > "$BIN_DIR/rustc-switch" <<EOF
#!${pkgs.bash}/bin/bash
set -e
RUSTC_BIN="${rustcForMesa}/bin/rustc"
RUST_TARGET="aarch64-unknown-linux-gnu"

for arg in "\$@"; do
    case "\$arg" in
        *sanity_check_for_rust.rs*|*sanitycheckrs.rs*|*meson-private/sanity.rs)
            RUST_TARGET=""
            ;;
    esac
done

if [ -n "\$RUST_TARGET" ]; then
    exec "\$RUSTC_BIN" --target="\$RUST_TARGET" "\$@"
fi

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

exec "\$RUSTC_BIN" -C linker="${pkgs.stdenv.cc}/bin/cc" "\''${ARGS[@]}"
EOF
    chmod +x "$BIN_DIR/rustc-switch"

    cat > "$TMPDIR/cross_switch.ini" <<EOF
[binaries]
c = '$DEVKITPRO/devkitA64/bin/aarch64-none-elf-gcc'
cpp = '$DEVKITPRO/devkitA64/bin/aarch64-none-elf-g++'
ar = '$DEVKITPRO/devkitA64/bin/aarch64-none-elf-gcc-ar'
strip = '$DEVKITPRO/devkitA64/bin/aarch64-none-elf-strip'
pkg-config = '$DEVKITPRO/portlibs/switch/bin/aarch64-none-elf-pkg-config'
rust = '$BIN_DIR/rustc-switch'
bindgen = '$BIN_DIR/bindgen-switch'
cbindgen = '${pkgs.rust-cbindgen}/bin/cbindgen'

[built-in options]
c_args = ['-D__SWITCH__','-DHAVE_TIMESPEC_GET','-I$SHIMS_DIR','-I$DEVKITPRO/portlibs/switch/include','-isystem','$DEVKITPRO/libnx/include','-mcpu=cortex-a57+crc+crypto','-mtp=soft','-fPIC','-ftls-model=local-exec','-ffunction-sections','-fdata-sections']
c_link_args = ['-mcpu=cortex-a57+crc+crypto','-mtp=soft','-fPIC','-ftls-model=local-exec','-L$STUB_LIB_DIR','-L$DEVKITPRO/portlibs/switch/lib','-L$DEVKITPRO/libnx/lib','-lnx']
cpp_args = ['-D__SWITCH__','-DHAVE_TIMESPEC_GET','-I$SHIMS_DIR','-I$DEVKITPRO/portlibs/switch/include','-isystem','$DEVKITPRO/libnx/include','-mcpu=cortex-a57+crc+crypto','-mtp=soft','-fPIC','-ftls-model=local-exec','-ffunction-sections','-fdata-sections']
cpp_link_args = ['-mcpu=cortex-a57+crc+crypto','-mtp=soft','-fPIC','-ftls-model=local-exec','-L$STUB_LIB_DIR','-L$DEVKITPRO/portlibs/switch/lib','-L$DEVKITPRO/libnx/lib','-lnx']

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
rust = '${rustcForMesa}/bin/rustc'
bindgen = '$BIN_DIR/bindgen-switch'
cbindgen = '${pkgs.rust-cbindgen}/bin/cbindgen'
python3 = '${pythonForMesa}/bin/python3'
python = '${pythonForMesa}/bin/python3'
mesa_clc = '${pkgs.mesa.cross_tools}/bin/mesa_clc'
vtn_bindgen2 = '${pkgs.mesa.cross_tools}/bin/vtn_bindgen2'
EOF

    meson setup "$TMPDIR/build" \
      --cross-file="$TMPDIR/cross_switch.ini" \
      --native-file="$TMPDIR/native_tools.ini" \
      --wrap-mode=nodownload \
      -Dprefix="$out" \
      -Dlibdir=lib \
      -Dbuildtype=release \
      -Doptimization=2 \
      -Db_lto=false \
      -Db_ndebug=true \
      -Ddefault_library=static \
      -Dvulkan-drivers=nouveau \
      -Dgallium-drivers= \
      -Dgallium-rusticl=false \
      -Dplatforms=switch \
      -Dglx=disabled \
      -Degl=disabled \
      -Dopengl=false \
      -Dgles1=disabled \
      -Dgles2=disabled \
      -Dvideo-codecs= \
      -Dshader-cache=enabled \
      -Dxmlconfig=enabled \
      -Dexpat=enabled \
      -Dtools=[] \
      -Dllvm=disabled \
      -Dmesa-clc=system \
      -Dprecomp-compiler=system \
      -Dcpp_rtti=false \
      -Dbuild-tests=false \
      -Dnvk-build-id=4a04094393de0000000000000000000000000001

    ninja -C "$TMPDIR/build" -j"$NIX_BUILD_CORES"

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    export DEVKITPRO="${devkit}/opt/devkitpro"
    OBJCOPY="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-objcopy"

    meson install -C "$TMPDIR/build"
    mkdir -p "$out/lib" "$out/include"

    # Install Vulkan headers alongside the static NVK archives.
    if [ -d include/vulkan ]; then
      cp -a include/vulkan "$out/include/"
    fi
    if [ -d include/vk_video ]; then
      cp -a include/vk_video "$out/include/"
    fi

    # Collect all 20 static NVK/NAK/Mesa archives required by yatsu's mesa-switch plugin.
    REQUIRED_ARCHIVES=(
      src/nouveau/vulkan/libvulkan.a
      src/nouveau/vulkan/libnvk.a
      src/nouveau/compiler/libnak.a
      src/nouveau/compiler/libnak_rs.a
      src/nouveau/nil/libnil.a
      src/nouveau/horizon/libnouveau_horizon.a
      src/nouveau/winsys/libnouveau_ws.a
      src/nouveau/mme/libnouveau_mme.a
      src/vulkan/util/libvulkan_util.a
      src/compiler/spirv/libvtn.a
      src/compiler/nir/libnir.a
      src/compiler/libcompiler.a
      src/compiler/rust/libcompiler_c_helpers.a
      src/util/libmesa_util.a
      src/c11/impl/libmesa_util_c11.a
      src/util/libmesa_util_simd.a
      src/util/blake3/libblake3.a
      src/util/libxmlconfig.a
      src/nouveau/nil/liblibnil_format_table.a
      src/nouveau/headers/libnvidia_headers_c.a
    )
    for rel in "''${REQUIRED_ARCHIVES[@]}"; do
      cp -f "$TMPDIR/build/$rel" "$out/lib/"
    done

    # Weaken Mesa's munmap stub so host/newlib munmap takes precedence.
    "$OBJCOPY" -W munmap "$out/lib/libvulkan.a"
    "$OBJCOPY" -W munmap "$out/lib/libnvk.a"

    runHook postInstall
  '';

  meta = {
    description = "Mesa NVK Vulkan driver for Nintendo Switch";
  };
}
