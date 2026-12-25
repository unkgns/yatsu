#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Normalize an x64-tagged IL-only .NET PE32+ assembly for ARM64 CoreCLR.

Some desktop .NET libraries (e.g. Steamworks.NET.dll shipped with Everest) are
compiled as managed IL-only assemblies (CORFLAGS_ILONLY) but stamped with
PE Machine = 0x8664 (AMD64) and PE32+ (0x020b), which ARM64 CoreCLR rejects.
Patching Machine to 0xaa64 (ARM64), clearing 32-bit COR flags, and zeroing the
optional-header checksum makes the assembly load on ARM64 CoreCLR.

Usage:
  pe-arm64-ilonly.py <input.dll> [output.dll]
"""
from pathlib import Path
import struct
import sys

IMAGE_FILE_MACHINE_I386 = 0x014C
IMAGE_FILE_MACHINE_AMD64 = 0x8664
IMAGE_FILE_MACHINE_ARM64 = 0xAA64
PE32_PLUS_MAGIC = 0x020B
COMIMAGE_FLAGS_ILONLY = 0x00000001
COMIMAGE_FLAGS_32BIT_MASK = 0x00020002  # 32BITREQUIRED | 32BITPREFERRED


def patch_pe_arm64_ilonly(src: Path, dst: Path) -> bool:
    data = bytearray(src.read_bytes())
    if len(data) < 0x40 or data[0:2] != b"MZ":
        raise ValueError(f"{src}: not a PE image (missing MZ signature)")

    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    if pe_off + 24 > len(data) or data[pe_off : pe_off + 4] != b"PE\x00\x00":
        raise ValueError(f"{src}: invalid PE header at 0x{pe_off:x}")

    machine, nsec, _, _, _, opt_size, _ = struct.unpack_from("<HHIIIHH", data, pe_off + 4)
    opt_off = pe_off + 24
    if opt_off + opt_size > len(data):
        raise ValueError(f"{src}: truncated optional header")

    magic = struct.unpack_from("<H", data, opt_off)[0]
    dd_off = opt_off + (112 if magic == PE32_PLUS_MAGIC else 96)
    if dd_off + 15 * 8 > opt_off + opt_size:
        raise ValueError(f"{src}: missing CLI header data directory")

    cli_rva, cli_size = struct.unpack_from("<II", data, dd_off + 14 * 8)
    if cli_rva == 0 or cli_size < 20:
        raise ValueError(f"{src}: not a managed CLI assembly (cli_rva=0x{cli_rva:x})")

    sec_off = opt_off + opt_size
    cli_file_off = None
    for i in range(nsec):
        va, vsz, raw, rsz = struct.unpack_from("<IIII", data, sec_off + i * 40 + 12)
        if va <= cli_rva < va + max(vsz, rsz):
            cli_file_off = raw + (cli_rva - va)
            break
    if cli_file_off is None or cli_file_off + 20 > len(data):
        raise ValueError(f"{src}: cannot map CLI header RVA 0x{cli_rva:x}")

    cor_flags = struct.unpack_from("<I", data, cli_file_off + 16)[0]
    if (cor_flags & COMIMAGE_FLAGS_ILONLY) == 0:
        raise ValueError(f"{src}: not an IL-only assembly (cor_flags=0x{cor_flags:x})")

    changed = False
    if machine == IMAGE_FILE_MACHINE_AMD64 and magic == PE32_PLUS_MAGIC:
        struct.pack_into("<H", data, pe_off + 4, IMAGE_FILE_MACHINE_ARM64)
        new_flags = cor_flags & ~COMIMAGE_FLAGS_32BIT_MASK
        struct.pack_into("<I", data, cli_file_off + 16, new_flags)
        struct.pack_into("<I", data, opt_off + 64, 0)  # zero PE CheckSum
        changed = True
    elif machine not in (IMAGE_FILE_MACHINE_I386, IMAGE_FILE_MACHINE_ARM64):
        raise ValueError(f"{src}: unsupported PE machine 0x{machine:04x}")

    if changed or src.resolve() != dst.resolve():
        tmp = dst.with_suffix(dst.suffix + ".tmp")
        tmp.write_bytes(data)
        tmp.replace(dst)
    return changed


def main() -> int:
    if len(sys.argv) not in (2, 3):
        sys.stderr.write("usage: pe-arm64-ilonly.py <input.dll> [output.dll]\n")
        return 2
    src = Path(sys.argv[1])
    dst = Path(sys.argv[2]) if len(sys.argv) == 3 else src
    changed = patch_pe_arm64_ilonly(src, dst)
    if changed:
        print(f"pe-arm64-ilonly: patched AMD64->ARM64 {src} -> {dst}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
