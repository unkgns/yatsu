#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build static ICU 77.1 for Horizon OS (nx, ounce) or Linux aarch64 mirror.
# Installs into build/icu-horiz, build/icu-ounce, or build/icu-mirror (or $OUT).
#
# Usage: tools/build-icu.sh [--variant nx|ounce|mirror] [--out DIR] [--tarball PATH]
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
VARIANT=nx
OUT=
TARBALL=${ICU_TARBALL:-$ROOT/artifacts/dist/src/icu4c-77_1-src.tgz}

while [ $# -gt 0 ]; do
    case "$1" in
        --variant) VARIANT=${2:?missing variant}; shift 2 ;;
        --out)     OUT=${2:?missing out dir}; shift 2 ;;
        --tarball) TARBALL=${2:?missing tarball}; shift 2 ;;
        -h|--help)
            sed -n '2,6p' "$0" | sed 's/^# \?//'
            exit 0
            ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done

case "$VARIANT" in
    nx)
        OUT=${OUT:-$ROOT/build/icu-horiz}
        ARCHFLAGS="-mcpu=cortex-a57+crc+crypto -mtp=soft -fPIE -D__SWITCH__"
        SPECS_REL="libnx/switch.specs"
        ;;
    ounce)
        OUT=${OUT:-$ROOT/build/icu-ounce}
        ARCHFLAGS="-mcpu=cortex-a78c+crypto -mtp=soft -fPIE -D__SWITCH__ -D__SWITCH2__"
        SPECS_REL="libounce/switch.specs"
        ;;
    mirror)
        OUT=${OUT:-$ROOT/build/icu-mirror}
        ;;
    *)
        echo "unsupported variant '$VARIANT' (expected nx, ounce, or mirror)" >&2
        exit 2
        ;;
esac

if [ "$VARIANT" != "mirror" ] && [ -z "${DEVKITPRO:-}" ]; then
    echo "DEVKITPRO must be set (e.g. export DEVKITPRO=/opt/devkitpro)" >&2
    exit 1
fi
[ -f "$TARBALL" ] || { echo "missing ICU source tarball: $TARBALL" >&2; exit 1; }

WORK=$(mktemp -d "${TMPDIR:-/tmp}/yatsu-icu-build.XXXXXX")
trap 'rm -rf "$WORK"' EXIT

echo "== Extracting $(basename "$TARBALL") into $WORK"
tar -xzf "$TARBALL" -C "$WORK"

echo "== Patching icu/source/common/unicode/ptypes.h for Horizon"
python3 - "$WORK/icu/source/common/unicode/ptypes.h" <<'PY'
import pathlib, sys
p = pathlib.Path(sys.argv[1])
text = p.read_text(encoding="utf-8")
needle = "#include <stdint.h>\n"
patch = "#include <stdint.h>\n\n#ifdef __SWITCH__\n#undef U_HAVE_CHAR16_T\n#endif\n"
if "#undef U_HAVE_CHAR16_T" not in text:
    if needle not in text:
        sys.exit(f"failed to locate patch anchor in {p}")
    p.write_text(text.replace(needle, patch, 1), encoding="utf-8")
PY

NPROC=$(nproc)

if [ "$VARIANT" = "mirror" ]; then
    echo "== Building native Linux static ICU 77.1 (mirror) -> $OUT"
    mkdir -p "$WORK/target_build" "$OUT"
    (
        cd "$WORK/target_build"
        export CFLAGS="-g -O2 -fPIC -ffunction-sections -fdata-sections"
        export CXXFLAGS="$CFLAGS -fno-exceptions"
        "$WORK/icu/source/configure" \
            --disable-renaming \
            --disable-shared \
            --enable-static \
            --disable-dyload \
            --with-data-packaging=archive \
            --disable-icuio \
            --disable-extras \
            --disable-tests \
            --disable-samples \
            --prefix="$OUT"
        make -j"$NPROC"
        make install
    )
    echo "== Installed static ICU (mirror) to $OUT"
    ls -lh "$OUT/lib"/libicu*.a "$OUT/share/icu/77.1/icudt77l.dat"
    exit 0
fi

echo "== Building host ICU tools"
mkdir -p "$WORK/host_build"
(
    cd "$WORK/host_build"
    "$WORK/icu/source/configure"
    make -j"$NPROC"
)

echo "== Cross-compiling static ICU 77.1 for Horizon ($VARIANT) -> $OUT"
mkdir -p "$WORK/target_build" "$OUT"
(
    cd "$WORK/target_build"
    export CC="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-gcc"
    export CXX="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-g++"
    export CFLAGS="$ARCHFLAGS -g -O2 -ffunction-sections -fdata-sections"
    export CXXFLAGS="$CFLAGS -fno-exceptions"
    export LDFLAGS="-specs=$DEVKITPRO/$SPECS_REL -g $ARCHFLAGS"
    "$WORK/icu/source/configure" \
        --disable-renaming \
        --disable-shared \
        --enable-static \
        --disable-dyload \
        --with-data-packaging=archive \
        --with-cross-build="$WORK/host_build" \
        --host=aarch64-pc-linux-gnu \
        --disable-icuio \
        --disable-extras \
        --disable-tests \
        --disable-samples \
        --disable-tools \
        --prefix="$OUT"
    make -j"$NPROC"
    make install
)

echo "== Installed static ICU ($VARIANT) to $OUT"
ls -lh "$OUT/lib"/libicu*.a "$OUT/share/icu/77.1/icudt77l.dat"
