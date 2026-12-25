#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build patched libsysbase, libnx, and libounce into build/dkp-overlay.
#
# Patches live on branch gns/horiz across three repos cut from the installed
# devkitPro versions:
#
#   NEWLIB_SRC   (~/src/newlib-yatsu,   branch gns/horiz, from devkitPro c7dbfcd15)
#     newlib/libc/include/sys/iosupport.h, reent.h: devoptab_t pread_r/pwrite_r
#     hooks and _pread_r/_pwrite_r declarations.
#     libgloss/libsysbase/{pthread,iosupport,pread,pwrite}.c: detached pthread
#     creation, pread/pwrite devoptab dispatch with locked fallback.
#   LIBNX_SRC    (~/src/libnx-yatsu,    branch gns/horiz, from v4.12.0)
#   LIBOUNCE_SRC (~/src/libounce-yatsu, branch gns/horiz, from 20261127)
#     nx/source/runtime/newlib.c: detach state machine and atomic exit handoff.
#     nx/source/runtime/devices/{fs_dev,romfs_dev}.c: stateless pread/pwrite,
#     POSIX rename overwrite, rmdir ENOTEMPTY/ENOTDIR, expanded FS errno map.
#
# Output:
#   build/dkp-overlay/sysbase/  patched pic/libsysbase.a plus sys/iosupport.h
#                               and reent.h
#   build/dkp-overlay/libnx/    copy of $DEVKITPRO/libnx with patched libnx.a
#   build/dkp-overlay/libounce/ copy of $DEVKITPRO/libounce with patched libounce.a
# Use: cmake/horiz-nx.cmake and cmake/horiz-ounce.cmake auto-detect build/dkp-overlay.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
LIBNX_SRC=${LIBNX_SRC:-$HOME/src/libnx-yatsu}
LIBOUNCE_SRC=${LIBOUNCE_SRC:-$HOME/src/libounce-yatsu}
NEWLIB_SRC=${NEWLIB_SRC:-$HOME/src/newlib-yatsu}
OUT=${OUT:-$ROOT/build/dkp-overlay}
TOOLS=$DEVKITPRO/devkitA64/bin/aarch64-none-elf
STOCK_SYSBASE=$("$TOOLS-gcc" -fPIC -print-file-name=libsysbase.a)
PTHREAD_MEMBER=libsysbase_libsysbase_a-pthread.o
SYSBASE_STEMS=(pthread iosupport pread pwrite)

export DEVKITPRO
for var in LIBNX_SRC LIBOUNCE_SRC NEWLIB_SRC; do
    dir=${!var}
    if [ ! -d "$dir" ]; then
        echo "missing $var directory: $dir (set $var=/path/to/checkout)" >&2
        exit 1
    fi
done

echo "== libsysbase ($NEWLIB_SRC)"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
flags=(-fPIC -O2 -ffunction-sections -fdata-sections -D_BUILDING_LIBSYSBASE)
# The flags must still reproduce the installed member from unpatched source,
# or the replaced member would differ in more than the patch.
if git -C "$NEWLIB_SRC" rev-parse --verify -q devkitpro/devkitPro >/dev/null; then
    (cd "$work" && ar x "$STOCK_SYSBASE" "$PTHREAD_MEMBER")
    git -C "$NEWLIB_SRC" show "$(git -C "$NEWLIB_SRC" merge-base HEAD devkitpro/devkitPro)":libgloss/libsysbase/pthread.c \
        > "$work/pthread-stock.c"
    "$TOOLS-gcc" "${flags[@]}" -c "$work/pthread-stock.c" -o "$work/stock.o"
    dis() { "$TOOLS-objdump" -d --no-show-raw-insn "$1" | grep -v -E 'file format|^$' | sed -E 's/^ *[0-9a-f]+:\s*//'; }
    syms() { "$TOOLS-nm" -P --no-sort "$1" | awk 'NF >= 2 {print $1, $2}' | sort; }
    secs() { "$TOOLS-objdump" -h "$1" | awk '$2 ~ /^\.(text|data|bss|rodata)/ {print $2}' | sort; }
    if ! diff -q <(dis "$work/$PTHREAD_MEMBER") <(dis "$work/stock.o") >/dev/null; then
        # devkita64-gcc may be upgraded ahead of the packaged devkita64-newlib archive
        # (e.g. GCC 16.1 compiler vs GCC 15.2-built libsysbase.a), changing instruction
        # scheduling while keeping identical ABI, symbol table, and function sections.
        if ! diff -u <(syms "$work/$PTHREAD_MEMBER") <(syms "$work/stock.o") >&2 || \
           ! diff -u <(secs "$work/$PTHREAD_MEMBER") <(secs "$work/stock.o") >&2; then
            echo "build flags no longer reproduce the installed $PTHREAD_MEMBER; refusing" >&2
            exit 1
        fi
        echo "note: $PTHREAD_MEMBER instruction scheduling differs (toolchain GCC update); symbol and section layout match"
    fi
fi
mkdir -p "$OUT/sysbase/include/sys"
cp "$NEWLIB_SRC/newlib/libc/include/sys/iosupport.h" "$OUT/sysbase/include/sys/iosupport.h"
cp "$NEWLIB_SRC/newlib/libc/include/reent.h" "$OUT/sysbase/include/reent.h"
cp "$STOCK_SYSBASE" "$OUT/sysbase/libsysbase.a"
objs=()
for stem in "${SYSBASE_STEMS[@]}"; do
    obj="$work/libsysbase_libsysbase_a-${stem}.o"
    "$TOOLS-gcc" "${flags[@]}" -I"$OUT/sysbase/include" -c "$NEWLIB_SRC/libgloss/libsysbase/${stem}.c" -o "$obj"
    objs+=("$obj")
done
"$TOOLS-ar" rs "$OUT/sysbase/libsysbase.a" "${objs[@]}"

echo "== libnx ($LIBNX_SRC)"
make -C "$LIBNX_SRC/nx" clean
make -C "$LIBNX_SRC/nx" -j"$(nproc)" LIBDIRS="$OUT/sysbase" lib/libnx.a
rm -rf "$OUT/libnx"
mkdir -p "$OUT"
cp -a "$DEVKITPRO/libnx" "$OUT/libnx"
cp -a "$LIBNX_SRC/nx/include/." "$OUT/libnx/include/"
cp "$LIBNX_SRC/nx/lib/libnx.a" "$LIBNX_SRC/nx/lib/libnx_core.a" "$LIBNX_SRC/nx/lib/libnx_malloc.a" "$OUT/libnx/lib/"

echo "== libounce ($LIBOUNCE_SRC)"
make -C "$LIBOUNCE_SRC/nx" clean
make -C "$LIBOUNCE_SRC/nx" -j"$(nproc)" SWITCH2=1 LIBDIRS="$OUT/sysbase" lib/libounce.a
rm -rf "$OUT/libounce"
cp -a "$DEVKITPRO/libounce" "$OUT/libounce"
cp "$LIBOUNCE_SRC/nx/switch2_rules" "$LIBOUNCE_SRC/nx/switch2_cpu.mk" "$OUT/libounce/"
cp -a "$LIBOUNCE_SRC/nx/include/." "$OUT/libounce/include/"
printf '%s\n' '/**' ' * @file target.h' ' * @brief The platform that these headers are installed for: Switch 2.' \
    ' * @note Installed by dkp-overlay: a program that includes these headers' \
    ' * is built for Switch 2 whatever its compiler flags.' ' */' '#pragma once' '' \
    '#ifndef __SWITCH2__' '#define __SWITCH2__ 1' '#endif' > "$OUT/libounce/include/switch/target.h"
cp "$LIBOUNCE_SRC/nx/lib/libounce.a" "$LIBOUNCE_SRC/nx/lib/libounce_core.a" "$LIBOUNCE_SRC/nx/lib/libounce_malloc.a" "$OUT/libounce/lib/"
echo 'INPUT(libounce.a)' > "$OUT/libounce/lib/libnx.a"

{
    echo "libnx    $(git -C "$LIBNX_SRC" rev-parse --abbrev-ref HEAD) $(git -C "$LIBNX_SRC" rev-parse --short HEAD)$(git -C "$LIBNX_SRC" diff --quiet || echo +dirty)"
    echo "libounce $(git -C "$LIBOUNCE_SRC" rev-parse --abbrev-ref HEAD) $(git -C "$LIBOUNCE_SRC" rev-parse --short HEAD)$(git -C "$LIBOUNCE_SRC" diff --quiet || echo +dirty)"
    echo "newlib   $(git -C "$NEWLIB_SRC" rev-parse --abbrev-ref HEAD) $(git -C "$NEWLIB_SRC" rev-parse --short HEAD)$(git -C "$NEWLIB_SRC" diff --quiet || echo +dirty)"
    sha256sum "$OUT/libnx/lib/libnx.a" "$OUT/libounce/lib/libounce.a" "$OUT/sysbase/libsysbase.a"
} > "$OUT/MANIFEST"
cat "$OUT/MANIFEST"
