# SPDX-License-Identifier: MIT
{
  pkgs,
  devkit,
  variant ? "nx",
}:

let
  isOunce = variant == "ounce";
  libSubdir = if isOunce then "libounce" else "libnx";
  archFlags =
    if isOunce then
      "-mcpu=cortex-a78c+crypto -mtp=soft -fPIE -D__SWITCH__ -D__SWITCH2__"
    else
      "-mcpu=cortex-a57+crc+crypto -mtp=soft -fPIE -D__SWITCH__";
in
pkgs.stdenv.mkDerivation {
  pname = "yatsu-icu-${variant}";
  version = pkgs.icu77.version;

  src = pkgs.icu77.src;

  nativeBuildInputs = [
    pkgs.gnumake
    pkgs.python3
  ];

  dontConfigure = true;
  dontStrip = true;
  dontFixup = true;

  postPatch = ''
    python3 - source/common/unicode/ptypes.h <<'PY'
import sys

p = sys.argv[1]
with open(p, "r", encoding="utf-8") as f:
    txt = f.read()

needle = "#include <stdint.h>\n"
patch = "#include <stdint.h>\n\n#ifdef __SWITCH__\n#undef U_HAVE_CHAR16_T\n#endif\n"
if "#undef U_HAVE_CHAR16_T" not in txt:
    assert needle in txt, f"needle not found in {p}"
    txt = txt.replace(needle, patch, 1)
    with open(p, "w", encoding="utf-8") as f:
        f.write(txt)
PY
  '';

  buildPhase = ''
    runHook preBuild

    SRC_DIR="$(pwd)"

    # Stage 1: build host ICU tools (pkgdata, icupkg, etc.) with host toolchain.
    mkdir -p "$TMPDIR/host_build"
    (
      cd "$TMPDIR/host_build"
      "$SRC_DIR/source/configure"
      make -j"$NIX_BUILD_CORES"
    )

    # Stage 2: cross-build static ICU for Horizon OS.
    mkdir -p "$TMPDIR/target_build"
    (
      cd "$TMPDIR/target_build"
      export DEVKITPRO="${devkit}/opt/devkitpro"
      export CC="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-gcc"
      export CXX="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-g++"
      export AR="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-ar"
      export RANLIB="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-ranlib"

      export ARCHFLAGS="${archFlags}"
      export CFLAGS="$ARCHFLAGS -g -O2 -ffunction-sections -fdata-sections -isystem $DEVKITPRO/${libSubdir}/include"
      export CXXFLAGS="$CFLAGS -fno-exceptions"
      export LDFLAGS="-specs=$DEVKITPRO/${libSubdir}/switch.specs -g $ARCHFLAGS -L$DEVKITPRO/${libSubdir}/lib"

      "$SRC_DIR/source/configure" \
        --disable-renaming \
        --disable-shared \
        --enable-static \
        --disable-dyload \
        --with-data-packaging=archive \
        --with-cross-build="$TMPDIR/host_build" \
        --host=aarch64-pc-linux-gnu \
        --disable-icuio \
        --disable-extras \
        --disable-tests \
        --disable-samples \
        --disable-tools \
        --prefix="$out"

      make -j"$NIX_BUILD_CORES"
    )

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    make -C "$TMPDIR/target_build" install

    for f in "$out/lib/libicui18n.a" "$out/lib/libicuuc.a" "$out/lib/libicudata.a"; do
      test -f "$f"
    done
    test -f "$out/share/icu/77.1/icudt77l.dat"

    runHook postInstall
  '';

  meta = {
    description = "ICU for Horizon OS (${variant})";
  };
}
