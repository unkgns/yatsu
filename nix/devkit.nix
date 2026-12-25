# SPDX-License-Identifier: MIT
{
  pkgs,
  newlibSrc,
  libnxSrc,
  libounceSrc,
}:

let
  inherit (pkgs) lib;
  system = pkgs.stdenv.hostPlatform.system;

  # Official multi-arch devkitpro/devkita64:latest OCI layer digests (from
  # arm64 manifest sha256:645416b7... and amd64 manifest sha256:82575ea7...).
  # Fetches compressed OCI layer blobs directly by content-addressed SHA-256
  # on both aarch64-linux and x86_64-linux.
  layerDigests =
    if system == "aarch64-linux" then
      [
        "sha256:b3407f3b5b5beb45007b2980ccef71785b08dae5a2dcbdd91272f35c4c5e784f"
        "sha256:821153548aef3505d23a28277f856f08c08e6232f925189f470252bb7a2a6bc9"
        "sha256:0135d32bed34d8c041fb726b74b7a28445bf88713a4172a3080081a2e555e0d8"
        "sha256:b2f3045807c45c9d139a20198447fec2b501ccf05f057ff97561d56a80621b8d"
      ]
    else if system == "x86_64-linux" then
      [
        "sha256:59e22667830bf04fb35e15ed9c70023e9d121719bb87f0db7f3159ee7c7e0b8d"
        "sha256:74701f26999d7854982cfa51dafd83beeaf644031b943c4cbd0a245139a742a4"
        "sha256:ea5d3216df1fb580c54c016ee13ff58eb965c0a0b0ef08afd8dfd5a1c03e95a8"
        "sha256:da5be4661c9ac4e389f9e5f939e58bff7d32bc60569fa7c14e849d5246881691"
      ]
    else
      throw "Unsupported host system for yatsu devkit: ${system}";

  fetchDockerBlob =
    digest:
    let
      hex = lib.removePrefix "sha256:" digest;
      short = builtins.substring 0 12 hex;
    in
    pkgs.stdenvNoCC.mkDerivation {
      name = "devkita64-layer-${short}.tar.gz";
      outputHashMode = "flat";
      outputHashAlgo = "sha256";
      outputHash = hex;
      SSL_CERT_FILE = "${pkgs.cacert}/etc/ssl/certs/ca-bundle.crt";
      buildCommand = ''
        token="$(${pkgs.curl}/bin/curl -fsSL \
          'https://auth.docker.io/token?service=registry.docker.io&scope=repository:devkitpro/devkita64:pull' \
          | ${pkgs.jq}/bin/jq -r .token)"
        ${pkgs.curl}/bin/curl -fL --retry 5 --retry-delay 2 \
          --speed-limit 10240 --speed-time 20 \
          -H "Authorization: Bearer $token" \
          "https://registry-1.docker.io/v2/devkitpro/devkita64/blobs/${digest}" \
          -o "$out"
      '';
    };

  layerBlobs = map fetchDockerBlob layerDigests;

  # Switch 2 (ouncebrew) packages fetched directly from https://pkg.ouncebrew.org/.
  ouncePkgs = [
    (pkgs.fetchurl {
      url = "https://pkg.ouncebrew.org/libounce-20261127-1-any.pkg.tar.zst";
      sha256 = "5801b39badad7aa0444af3249dc43f84679c4ac61e9da9dcc9abffaad5b35d81";
    })
    (pkgs.fetchurl {
      url = "https://pkg.ouncebrew.org/libkaihen-20261201.1-1-any.pkg.tar.zst";
      sha256 = "6daf0e3d1930119f7e5d72a5de664e0fdee90d5267bc9feebcc47f8e41147552";
    })
  ];
in
pkgs.stdenv.mkDerivation {
  pname = "yatsu-horiz-devkit";
  version = "2026.12";

  dontUnpack = true;
  dontConfigure = true;
  dontBuild = true;
  dontStrip = true;
  dontFixup = true;
  dontAutoPatchelf = true;

  nativeBuildInputs = [
    pkgs.autoPatchelfHook
    pkgs.gnumake
    pkgs.gnutar
    pkgs.python3
    pkgs.zstd
  ];

  # Runtime libraries needed by devkitA64 GCC/binutils/switch-tools ELF binaries.
  buildInputs = [
    pkgs.stdenv.cc.cc.lib
    pkgs.bzip2
    pkgs.expat
    pkgs.gmp
    pkgs.libmpc
    pkgs.mpfr
    pkgs.ncurses
    pkgs.xz
    pkgs.zlib
    pkgs.zstd
  ];

  # Unused optional tools like gdb-py may link distro-specific libpython; allow
  # autoPatchelf to keep moving on those while patching all compilers/linkers.
  autoPatchelfIgnoreMissingDeps = [
    "libpython*"
    "libncursesw.so.5"
    "libtinfo.so.5"
  ];

  installPhase = ''
    runHook preInstall

    mkdir -p "$out/opt"

    # Stream compressed OCI layers in exact manifest order directly into $out
    # (filtering to opt/devkitpro/** and applying OCI whiteout markers), using
    # zero temporary disk space in /tmp.
    python3 - "$out" ${lib.escapeShellArgs layerBlobs} <<'PY'
import os
import shutil
import sys
import tarfile

out_root = sys.argv[1]
layers = sys.argv[2:]

for layer_path in layers:
    with tarfile.open(layer_path, "r:gz") as tf:
        filtered = []
        for m in tf.getmembers():
            norm = os.path.normpath(m.name).lstrip("/")
            if norm == "opt" or norm == "opt/devkitpro" or norm.startswith("opt/devkitpro/"):
                filtered.append((norm, m))

        if not filtered:
            continue

        # Apply whiteouts before extracting files from this layer.
        for norm, m in filtered:
            base = os.path.basename(norm)
            parent = os.path.join(out_root, os.path.dirname(norm))
            if base == ".wh..wh..opq":
                if os.path.isdir(parent):
                    for entry in os.listdir(parent):
                        p = os.path.join(parent, entry)
                        if os.path.isdir(p) and not os.path.islink(p):
                            shutil.rmtree(p)
                        else:
                            os.unlink(p)
            elif base.startswith(".wh."):
                target = os.path.join(parent, base[4:])
                if os.path.lexists(target):
                    if os.path.isdir(target) and not os.path.islink(target):
                        shutil.rmtree(target)
                    else:
                        os.unlink(target)

        # Extract regular entries directly under $out/opt/devkitpro.
        for norm, m in filtered:
            base = os.path.basename(norm)
            if base.startswith(".wh."):
                continue
            dest = os.path.join(out_root, norm)
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            if m.isdir():
                os.makedirs(dest, exist_ok=True)
            elif m.issym():
                if os.path.lexists(dest):
                    if os.path.isdir(dest) and not os.path.islink(dest):
                        shutil.rmtree(dest)
                    else:
                        os.unlink(dest)
                os.symlink(m.linkname, dest)
            elif m.islnk():
                link_target = os.path.join(out_root, os.path.normpath(m.linkname).lstrip("/"))
                if os.path.lexists(dest):
                    os.unlink(dest)
                os.link(link_target, dest)
            elif m.isfile():
                if os.path.lexists(dest):
                    os.unlink(dest)
                src_f = tf.extractfile(m)
                with open(dest, "wb") as out_f:
                    shutil.copyfileobj(src_f, out_f)
                os.chmod(dest, m.mode & 0o7777)
PY

    chmod -R u+w "$out/opt/devkitpro"

    # Remove container-only pacman directory (contains dangling /usr/share/pacman symlink).
    rm -rf "$out/opt/devkitpro/pacman"

    # Overlay Switch 2 ouncebrew packages (libounce, libkaihen).
    for pkg in ${lib.escapeShellArgs ouncePkgs}; do
      tar --zstd -xf "$pkg" -C "$out" opt/devkitpro
    done
    chmod -R u+w "$out/opt/devkitpro"

    # Switch2.cmake expects portlibs/switch2/bin/aarch64-none-elf-pkg-config.
    mkdir -p "$out/opt/devkitpro/portlibs/switch2/bin" "$out/opt/devkitpro/portlibs/switch2/lib/pkgconfig"
    cat > "$out/opt/devkitpro/portlibs/switch2/bin/aarch64-none-elf-pkg-config" <<'EOF'
#!/usr/bin/env bash
command -v pkg-config >/dev/null 2>&1 || {
    echo >&2 "pkg-config is necessary. Install it first."
    exit 1
}
export PKG_CONFIG_DIR=
export PKG_CONFIG_PATH=
export PKG_CONFIG_SYSROOT_DIR=
export PKG_CONFIG_LIBDIR="''${DEVKITPRO}/portlibs/switch2/lib/pkgconfig:''${DEVKITPRO}/portlibs/switch/lib/pkgconfig"
if [[ -n "''${OUNCE_SHARED:-}" ]]; then
    PKG_CONFIG_LIBDIR="''${DEVKITPRO}/portlibs/switch2/lib/shared/pkgconfig:''${PKG_CONFIG_LIBDIR}"
fi
[[ "$1" == '--version' ]] && exec pkg-config --version
exec pkg-config --static "$@"
EOF
    chmod +x "$out/opt/devkitpro/portlibs/switch2/bin/aarch64-none-elf-pkg-config"

    # Patch ELF interpreters/rpaths on HOST tool directories only (never touch
    # target Horizon OS shared libraries under libounce/lib/shared or portlibs),
    # and patch script shebangs so devkitA64 GCC and switch tools can execute
    # inside the Nix sandbox to build patched libraries.
    autoPatchelf \
      "$out/opt/devkitpro/devkitA64/bin" \
      "$out/opt/devkitpro/devkitA64/libexec" \
      "$out/opt/devkitpro/devkitA64/aarch64-none-elf/bin" \
      "$out/opt/devkitpro/tools"
    patchShebangs "$out/opt/devkitpro"

    # Rewrite hardcoded /opt/devkitpro paths in text metadata (.pc, .la, .cmake,
    # rules, shell wrappers) so sandboxed CMake/Meson/pkg-config builds resolve
    # everything under $out/opt/devkitpro.
    python3 - "$out/opt/devkitpro" <<'PY'
import os
import sys

dkp = sys.argv[1]
old = b"/opt/devkitpro"
new = dkp.encode("utf-8")

scan_dirs = [
    os.path.join(dkp, "portlibs"),
    os.path.join(dkp, "cmake"),
    os.path.join(dkp, "libnx"),
    os.path.join(dkp, "libounce"),
    os.path.join(dkp, "tools", "bin"),
]

for root_dir in scan_dirs:
    if not os.path.isdir(root_dir):
        continue
    for dirpath, _, filenames in os.walk(root_dir):
        for fn in filenames:
            path = os.path.join(dirpath, fn)
            if os.path.islink(path):
                continue
            try:
                with open(path, "rb") as f:
                    data = f.read()
            except OSError:
                continue
            if b"\x00" in data or old not in data:
                continue
            with open(path, "wb") as f:
                f.write(data.replace(old, new))
PY

    export DEVKITPRO="$out/opt/devkitpro"
    export PATH="$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
    TOOLS="$DEVKITPRO/devkitA64/bin/aarch64-none-elf"

    # 1) Patch libsysbase.a in place (pthread detach + devoptab pread/pwrite).
    cp "${newlibSrc}/newlib/libc/include/sys/iosupport.h" "$DEVKITPRO/devkitA64/aarch64-none-elf/include/sys/iosupport.h"
    cp "${newlibSrc}/newlib/libc/include/reent.h" "$DEVKITPRO/devkitA64/aarch64-none-elf/include/reent.h"
    mkdir -p "$TMPDIR/sysbase/pic" "$TMPDIR/sysbase/nonpic"
    PIC_SYSBASE="$DEVKITPRO/devkitA64/aarch64-none-elf/lib/pic/libsysbase.a"
    NONPIC_SYSBASE="$DEVKITPRO/devkitA64/aarch64-none-elf/lib/libsysbase.a"
    for stem in pthread iosupport pread pwrite; do
      MEMBER="libsysbase_libsysbase_a-''${stem}.o"
      "$TOOLS-gcc" -fPIC -O2 -ffunction-sections -fdata-sections -D_BUILDING_LIBSYSBASE \
        -c "${newlibSrc}/libgloss/libsysbase/''${stem}.c" -o "$TMPDIR/sysbase/pic/$MEMBER"
      if [ -f "$NONPIC_SYSBASE" ]; then
        "$TOOLS-gcc" -O2 -ffunction-sections -fdata-sections -D_BUILDING_LIBSYSBASE \
          -c "${newlibSrc}/libgloss/libsysbase/''${stem}.c" -o "$TMPDIR/sysbase/nonpic/$MEMBER"
      fi
    done
    "$TOOLS-ar" rs "$PIC_SYSBASE" "$TMPDIR"/sysbase/pic/*.o
    if [ -f "$NONPIC_SYSBASE" ]; then
      "$TOOLS-ar" rs "$NONPIC_SYSBASE" "$TMPDIR"/sysbase/nonpic/*.o
    fi

    # 2) Build and install patched libnx-yatsu (mimalloc, pthread detach, POSIX fsdev/romfs).
    cp -r "${libnxSrc}/nx" "$TMPDIR/libnx-nx"
    chmod -R u+w "$TMPDIR/libnx-nx"
    make -C "$TMPDIR/libnx-nx" clean
    make -C "$TMPDIR/libnx-nx" -j"$NIX_BUILD_CORES" lib/libnx.a
    cp -a "$TMPDIR/libnx-nx/include/." "$DEVKITPRO/libnx/include/"
    cp "$TMPDIR/libnx-nx/lib/libnx.a" \
       "$TMPDIR/libnx-nx/lib/libnx_core.a" \
       "$TMPDIR/libnx-nx/lib/libnx_malloc.a" \
       "$DEVKITPRO/libnx/lib/"

    # 3) Build and install patched libounce-yatsu (Switch 2 pthread detach).
    cp -r "${libounceSrc}/nx" "$TMPDIR/libounce-nx"
    chmod -R u+w "$TMPDIR/libounce-nx"
    make -C "$TMPDIR/libounce-nx" clean
    make -C "$TMPDIR/libounce-nx" -j"$NIX_BUILD_CORES" SWITCH2=1 lib/libounce.a
    cp "$TMPDIR/libounce-nx/switch2_rules" "$TMPDIR/libounce-nx/switch2_cpu.mk" "$DEVKITPRO/libounce/"
    cp -a "$TMPDIR/libounce-nx/include/." "$DEVKITPRO/libounce/include/"
    cp -a "$TMPDIR/libounce-nx/external" "$DEVKITPRO/libounce/"
    cat > "$DEVKITPRO/libounce/include/switch/target.h" <<'EOF'
/**
 * @file target.h
 * @brief The platform that these headers are installed for: Switch 2.
 */
#pragma once

#ifndef __SWITCH2__
#define __SWITCH2__ 1
#endif
EOF
    cp "$TMPDIR/libounce-nx/lib/libounce.a" \
       "$TMPDIR/libounce-nx/lib/libounce_core.a" \
       "$TMPDIR/libounce-nx/lib/libounce_malloc.a" \
       "$DEVKITPRO/libounce/lib/"
    echo 'INPUT(libounce.a)' > "$DEVKITPRO/libounce/lib/libnx.a"

    # Re-rewrite /opt/devkitpro in newly copied switch2_rules just in case.
    sed -i "s|/opt/devkitpro|$DEVKITPRO|g" "$DEVKITPRO/libounce/switch2_rules"

    runHook postInstall
  '';

  meta = {
    description = "Patched multi-arch devkitA64 + libnx + libounce + portlibs toolchain for Yatsu";
    platforms = [
      "aarch64-linux"
      "x86_64-linux"
    ];
  };
}
