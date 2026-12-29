#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Pure-Python Horizon OS RomFS image builder and NRO ASET RomFS injector.

Implements the RomFS binary layout consumed by libnx/libounce romfs_dev.c and
Horizon's NRO ASET trailer format (switch/nro.h).

Usage:
  romfs.py build <src-dir> <out.romfs>
  romfs.py embed-nro <in.nro> <in.romfs> <out.nro>
  romfs.py runtime --clr <dir> --corelib <dll> --icu <dat> --props <props> (--out <romfs> | --out-dir <dir>)
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass, field
import os
from pathlib import Path
import shutil
import struct
import sys
import xml.etree.ElementTree as ET

ROMFS_NONE = 0xFFFFFFFF
ROMFS_HEADER_SIZE = 0x50
NRO_MAGIC = b"NRO0"
ASET_MAGIC = b"ASET"
ASET_HEADER_SIZE = 0x38


def _align_up(val: int, align: int) -> int:
    return (val + align - 1) & ~(align - 1)


def _calc_hash(parent_off: int, name: bytes, mod: int) -> int:
    h = (parent_off ^ 123456789) & 0xFFFFFFFF
    for b in name:
        h = (((h >> 5) | (h << 27)) & 0xFFFFFFFF) ^ b
    return h % mod


def _hash_table_count(num_entries: int) -> int:
    if num_entries < 3:
        return 3
    if num_entries < 19:
        return num_entries | 1
    count = num_entries
    while (
        count % 2 == 0
        or count % 3 == 0
        or count % 5 == 0
        or count % 7 == 0
        or count % 11 == 0
        or count % 13 == 0
        or count % 17 == 0
    ):
        count += 1
    return count


@dataclass
class _DirNode:
    name: bytes
    parent: _DirNode | None = None
    subdirs: dict[str, _DirNode] = field(default_factory=dict)
    files: dict[str, _FileNode] = field(default_factory=dict)
    offset: int = 0
    sibling_off: int = ROMFS_NONE
    child_dir_off: int = ROMFS_NONE
    child_file_off: int = ROMFS_NONE
    next_hash_off: int = ROMFS_NONE


@dataclass
class _FileNode:
    name: bytes
    parent: _DirNode
    source: Path | bytes
    size: int
    offset: int = 0
    data_off: int = 0
    sibling_off: int = ROMFS_NONE
    next_hash_off: int = ROMFS_NONE


def write_romfs(out_path: Path, entries: dict[str, Path | bytes]) -> None:
    """Write a Horizon RomFS image from a mapping of POSIX relative paths -> Path|bytes."""
    root = _DirNode(name=b"")
    for raw_rel, src in sorted(entries.items()):
        parts = [p for p in raw_rel.strip("/").split("/") if p]
        if not parts:
            raise ValueError(f"romfs: invalid empty path '{raw_rel}'")
        cur = root
        for part in parts[:-1]:
            if part not in cur.subdirs:
                cur.subdirs[part] = _DirNode(name=part.encode("utf-8"), parent=cur)
            cur = cur.subdirs[part]
        fname = parts[-1]
        if fname in cur.files or fname in cur.subdirs:
            raise ValueError(f"romfs: duplicate entry '{raw_rel}'")
        size = len(src) if isinstance(src, bytes) else src.stat().st_size
        cur.files[fname] = _FileNode(
            name=fname.encode("utf-8"),
            parent=cur,
            source=src,
            size=size,
        )

    all_dirs: list[_DirNode] = []
    all_files: list[_FileNode] = []
    dir_off = 0
    file_off = 0
    data_off = 0

    def visit(d: _DirNode) -> None:
        nonlocal dir_off, file_off, data_off
        d.offset = dir_off
        dir_off += _align_up(24 + len(d.name), 4)
        all_dirs.append(d)

        child_dirs = [d.subdirs[k] for k in sorted(d.subdirs)]
        for cd in child_dirs:
            visit(cd)
        for i, cd in enumerate(child_dirs):
            if i + 1 < len(child_dirs):
                cd.sibling_off = child_dirs[i + 1].offset
        if child_dirs:
            d.child_dir_off = child_dirs[0].offset

        child_files = [d.files[k] for k in sorted(d.files)]
        for cf in child_files:
            cf.offset = file_off
            file_off += _align_up(32 + len(cf.name), 4)
            cf.data_off = data_off
            data_off = _align_up(data_off + cf.size, 16)
            all_files.append(cf)
        for i, cf in enumerate(child_files):
            if i + 1 < len(child_files):
                cf.sibling_off = child_files[i + 1].offset
        if child_files:
            d.child_file_off = child_files[0].offset

    visit(root)

    dir_hash_cnt = _hash_table_count(len(all_dirs))
    file_hash_cnt = _hash_table_count(len(all_files))
    dir_hash = [ROMFS_NONE] * dir_hash_cnt
    file_hash = [ROMFS_NONE] * file_hash_cnt

    for d in all_dirs:
        parent_off = d.parent.offset if d.parent is not None else 0
        bucket = _calc_hash(parent_off, d.name, dir_hash_cnt)
        d.next_hash_off = dir_hash[bucket]
        dir_hash[bucket] = d.offset

    for f in all_files:
        bucket = _calc_hash(f.parent.offset, f.name, file_hash_cnt)
        f.next_hash_off = file_hash[bucket]
        file_hash[bucket] = f.offset

    dir_hash_bytes = struct.pack(f"<{dir_hash_cnt}I", *dir_hash)
    dir_table_chunks = bytearray()
    for d in all_dirs:
        parent_off = d.parent.offset if d.parent is not None else 0
        dir_table_chunks += struct.pack(
            "<6I",
            parent_off,
            d.sibling_off,
            d.child_dir_off,
            d.child_file_off,
            d.next_hash_off,
            len(d.name),
        )
        dir_table_chunks += d.name
        pad = _align_up(len(d.name), 4) - len(d.name)
        if pad:
            dir_table_chunks += b"\x00" * pad

    file_hash_bytes = struct.pack(f"<{file_hash_cnt}I", *file_hash)
    file_table_chunks = bytearray()
    for f in all_files:
        file_table_chunks += struct.pack(
            "<IIQQII",
            f.parent.offset,
            f.sibling_off,
            f.data_off,
            f.size,
            f.next_hash_off,
            len(f.name),
        )
        file_table_chunks += f.name
        pad = _align_up(len(f.name), 4) - len(f.name)
        if pad:
            file_table_chunks += b"\x00" * pad

    dir_hash_off = ROMFS_HEADER_SIZE
    dir_table_off = dir_hash_off + len(dir_hash_bytes)
    file_hash_off = dir_table_off + len(dir_table_chunks)
    file_table_off = file_hash_off + len(file_hash_bytes)
    tables_end = file_table_off + len(file_table_chunks)
    file_data_off = max(0x200, _align_up(tables_end, 0x200))

    header = struct.pack(
        "<10Q",
        ROMFS_HEADER_SIZE,
        dir_hash_off,
        len(dir_hash_bytes),
        dir_table_off,
        len(dir_table_chunks),
        file_hash_off,
        len(file_hash_bytes),
        file_table_off,
        len(file_table_chunks),
        file_data_off,
    )

    out_path.parent.mkdir(parents=True, exist_ok=True)
    tmp = out_path.with_suffix(out_path.suffix + ".tmp")
    with tmp.open("wb") as out:
        out.write(header)
        out.write(dir_hash_bytes)
        out.write(dir_table_chunks)
        out.write(file_hash_bytes)
        out.write(file_table_chunks)
        if file_data_off > tables_end:
            out.write(b"\x00" * (file_data_off - tables_end))
        written = 0
        for f in all_files:
            if f.data_off > written:
                out.write(b"\x00" * (f.data_off - written))
                written = f.data_off
            if isinstance(f.source, bytes):
                out.write(f.source)
                written += len(f.source)
            else:
                with f.source.open("rb") as src_f:
                    while True:
                        chunk = src_f.read(1 << 20)
                        if not chunk:
                            break
                        out.write(chunk)
                        written += len(chunk)
        end_pad = data_off - written
        if end_pad > 0:
            out.write(b"\x00" * end_pad)
    tmp.replace(out_path)


def embed_romfs_in_nro(src_nro: Path, romfs_path: Path, dst_nro: Path) -> None:
    """Attach a RomFS image to an NRO's ASET trailer, preserving existing icon & NACP."""
    raw = src_nro.read_bytes()
    if len(raw) < 0x80 or raw[0x10:0x14] != NRO_MAGIC:
        raise ValueError(f"not a valid NRO file: {src_nro}")
    nro_size = struct.unpack_from("<I", raw, 0x18)[0]
    if nro_size > len(raw):
        raise ValueError(f"truncated NRO file ({len(raw)} < {nro_size}): {src_nro}")

    icon_bytes = b""
    nacp_bytes = b""
    if len(raw) >= nro_size + ASET_HEADER_SIZE and raw[nro_size : nro_size + 4] == ASET_MAGIC:
        _, version, icon_off, icon_sz, nacp_off, nacp_sz, _, _ = struct.unpack_from(
            "<IIQQQQQQ", raw, nro_size
        )
        if version != 0:
            raise ValueError(f"unsupported ASET version {version} in {src_nro}")
        if icon_sz:
            icon_bytes = raw[nro_size + icon_off : nro_size + icon_off + icon_sz]
        if nacp_sz:
            nacp_bytes = raw[nro_size + nacp_off : nro_size + nacp_off + nacp_sz]

    off = ASET_HEADER_SIZE
    icon_off = off if icon_bytes else 0
    off += len(icon_bytes)
    nacp_off = off if nacp_bytes else 0
    off += len(nacp_bytes)
    romfs_off = _align_up(off, 16)
    pad_len = romfs_off - off
    romfs_sz = romfs_path.stat().st_size

    aset_hdr = struct.pack(
        "<4sIQQQQQQ",
        ASET_MAGIC,
        0,
        icon_off,
        len(icon_bytes),
        nacp_off,
        len(nacp_bytes),
        romfs_off,
        romfs_sz,
    )

    dst_nro.parent.mkdir(parents=True, exist_ok=True)
    tmp = dst_nro.with_suffix(dst_nro.suffix + ".tmp")
    with tmp.open("wb") as out:
        out.write(raw[:nro_size])
        out.write(aset_hdr)
        if icon_bytes:
            out.write(icon_bytes)
        if nacp_bytes:
            out.write(nacp_bytes)
        if pad_len:
            out.write(b"\x00" * pad_len)
        with romfs_path.open("rb") as rf:
            while True:
                chunk = rf.read(1 << 20)
                if not chunk:
                    break
                out.write(chunk)
    tmp.replace(dst_nro)


def parse_netcoreapp_props(props_path: Path) -> set[str]:
    """Return the exact Microsoft.NETCore.App shared-framework DLL names from NetCoreAppLibrary.props."""
    if not props_path.is_file():
        sys.exit(f"error: missing NetCoreAppLibrary.props: {props_path}")
    root = ET.parse(props_path).getroot()
    props: dict[str, list[str]] = {}
    for pg in root.findall("PropertyGroup"):
        for el in pg:
            raw = el.text or ""
            for key, vals in props.items():
                raw = raw.replace(f"$({key})", ";".join(vals))
            props[el.tag] = [item.strip() for item in raw.replace("\n", ";").split(";") if item.strip()]
    libs = props.get("NetCoreAppLibrary")
    if not libs:
        sys.exit(f"error: NetCoreAppLibrary property not found in {props_path}")
    return {f"{name}.dll" for name in libs}


def resolve_core_bcl(
    clr_root: Path,
    *,
    tfm: str,
    config: str,
    variant: str,
    corelib: Path,
    props_path: Path,
) -> dict[str, Path]:
    """Resolve the paired Microsoft.NETCore.App BCL assemblies for a Horizon runtime."""
    if not corelib.is_file():
        sys.exit(f"error: missing System.Private.CoreLib.dll: {corelib}")

    candidates = [
        clr_root / "framework",
        clr_root / f"artifacts/bin/runtime/{tfm}-horiz-{variant}-{config}-arm64",
        clr_root / f"artifacts/bin/runtime/{tfm}-horiz-{config}-arm64",
    ]
    bcl_dir: Path | None = None
    for cand in candidates:
        if cand.is_dir() and any(cand.glob("*.dll")):
            bcl_dir = cand
            break
    if bcl_dir is None:
        sys.exit(f"error: missing runtime BCL directory under {clr_root}")

    wanted = parse_netcoreapp_props(props_path)
    entries: dict[str, Path] = {}
    missing: list[str] = []
    for name in sorted(wanted):
        if name == "System.Private.CoreLib.dll":
            entries[name] = corelib
            continue
        dll = bcl_dir / name
        if not dll.is_file():
            missing.append(name)
            continue
        entries[name] = dll
    if missing:
        sys.exit(f"error: missing {len(missing)} Microsoft.NETCore.App assemblies in {bcl_dir}: {missing[:8]}")
    return entries


def _stage_runtime_dir(out_dir: Path, entries: dict[str, Path], stamp_path: Path | None) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    expected: set[str] = set()
    stamp_lines: list[str] = []

    for rel, src in sorted(entries.items()):
        dst = out_dir / rel
        expected.add(os.path.abspath(dst))
        dst.parent.mkdir(parents=True, exist_ok=True)
        target = str(src.resolve())
        if dst.is_symlink():
            if os.readlink(dst) != target:
                dst.unlink()
                dst.symlink_to(target)
        else:
            if dst.exists():
                if dst.is_dir():
                    shutil.rmtree(dst)
                else:
                    dst.unlink()
            dst.symlink_to(target)
        stamp_lines.append(f"{rel}={target}")

    stamp_abs = os.path.abspath(stamp_path) if stamp_path else None
    for dirpath, dirnames, filenames in os.walk(out_dir, topdown=False):
        base = Path(dirpath)
        for fname in filenames:
            p = base / fname
            p_abs = os.path.abspath(p)
            if p_abs == stamp_abs:
                continue
            if p_abs not in expected:
                p.unlink()
        for dname in dirnames:
            d = base / dname
            if d.is_symlink():
                if os.path.abspath(d) not in expected:
                    d.unlink()
            elif not any(d.iterdir()):
                d.rmdir()

    if stamp_path is not None:
        content = ("\n".join(stamp_lines) + "\n").encode("utf-8")
        if not (stamp_path.is_file() and stamp_path.read_bytes() == content):
            stamp_path.parent.mkdir(parents=True, exist_ok=True)
            tmp = stamp_path.with_suffix(stamp_path.suffix + ".tmp")
            tmp.write_bytes(content)
            tmp.replace(stamp_path)


def _escape_dep(path: Path) -> str:
    s = str(path.resolve())
    return s.replace("\\", "\\\\").replace(" ", "\\ ").replace("#", "\\#")


def _write_depfile(depfile: Path, target: Path, deps: list[Path]) -> None:
    seen: dict[str, Path] = {}
    for d in deps:
        resolved = d.resolve()
        seen[str(resolved)] = resolved
    depfile.parent.mkdir(parents=True, exist_ok=True)
    parts = [_escape_dep(p) for _, p in sorted(seen.items())]
    target_str = _escape_dep(target)
    depfile.write_text(f"{target_str}: {' '.join(parts)}\n", encoding="utf-8")


def _cmd_runtime(args: argparse.Namespace) -> int:
    if args.no_icu and args.icu:
        sys.exit("error: specify either --icu or --no-icu")
    if not args.no_icu and not args.icu:
        sys.exit("error: runtime requires --icu <path> or --no-icu")

    icu: Path | None = None
    if not args.no_icu:
        icu = Path(args.icu)
        if not icu.is_file():
            sys.exit(f"error: missing ICU data file: {icu}")

    entries = resolve_core_bcl(
        Path(args.clr),
        tfm=args.tfm,
        config=args.config,
        variant=args.variant,
        corelib=Path(args.corelib),
        props_path=Path(args.props),
    )
    if icu is not None:
        entries[icu.name] = icu

    dep_inputs: list[Path] = [Path(args.props), Path(args.corelib)]
    if icu is not None:
        dep_inputs.append(icu)

    for raw_dir in args.overlay_dir:
        ov_dir = Path(raw_dir)
        if not ov_dir.is_dir():
            sys.exit(f"error: missing overlay directory: {ov_dir}")
        dep_inputs.append(ov_dir)
        for p in sorted(ov_dir.rglob("*")):
            if p.is_dir():
                dep_inputs.append(p)
            elif p.is_file():
                entries[p.relative_to(ov_dir).as_posix()] = p

    for spec in args.overlay_file:
        if "=" not in spec:
            sys.exit(f"error: invalid --overlay-file (expected DEST=SRC): {spec}")
        dest_rel, src_s = spec.split("=", 1)
        dest_clean = dest_rel.strip().lstrip("/")
        src_p = Path(src_s.strip())
        if not dest_clean or not src_p.is_file():
            sys.exit(f"error: invalid or missing --overlay-file source: {spec}")
        entries[dest_clean] = src_p

    for src in entries.values():
        if isinstance(src, Path):
            dep_inputs.append(src)

    if args.out:
        out_path = Path(args.out)
        write_romfs(out_path, entries)
        if args.depfile:
            _write_depfile(Path(args.depfile), out_path, dep_inputs)
        print(f"romfs: wrote {out_path} ({len(entries)} files, {out_path.stat().st_size / 1048576:.1f} MiB)")
    else:
        out_dir = Path(args.out_dir)
        stamp = Path(args.stamp) if args.stamp else None
        _stage_runtime_dir(out_dir, entries, stamp)
        if args.depfile and stamp is not None:
            _write_depfile(Path(args.depfile), stamp, dep_inputs)
        print(f"romfs: staged {out_dir} ({len(entries)} files)")
    return 0


def _cmd_build(args: argparse.Namespace) -> int:
    entries: dict[str, Path | bytes] = {}
    dep_inputs: list[Path] = []

    overlay_dirs: list[Path] = []
    out_s = args.out_opt
    if len(args.pos) == 2:
        if out_s:
            sys.exit("error: specify either positional 'out' or --out, not both")
        overlay_dirs.append(Path(args.pos[0]))
        out_s = args.pos[1]
    elif len(args.pos) == 1:
        if out_s:
            overlay_dirs.append(Path(args.pos[0]))
        else:
            out_s = args.pos[0]
    elif len(args.pos) > 2:
        sys.exit("error: too many positional arguments to romfs build")

    if not out_s:
        sys.exit("error: romfs build requires an output path (--out or positional 'out')")

    for raw_dir in args.overlay_dir:
        overlay_dirs.append(Path(raw_dir))

    for ov_dir in overlay_dirs:
        if not ov_dir.is_dir():
            sys.exit(f"error: missing source directory: {ov_dir}")
        dep_inputs.append(ov_dir)
        for p in sorted(ov_dir.rglob("*")):
            if p.is_dir():
                dep_inputs.append(p)
            elif p.is_file():
                entries[p.relative_to(ov_dir).as_posix()] = p

    for spec in args.overlay_file:
        if "=" not in spec:
            sys.exit(f"error: invalid --overlay-file (expected DEST=SRC): {spec}")
        dest_rel, src_s = spec.split("=", 1)
        dest_clean = dest_rel.strip().lstrip("/")
        src_p = Path(src_s.strip())
        if not dest_clean or not src_p.is_file():
            sys.exit(f"error: invalid or missing --overlay-file source: {spec}")
        entries[dest_clean] = src_p

    if not entries:
        sys.exit("error: romfs build requires at least one input directory or --overlay-file")

    for src in entries.values():
        if isinstance(src, Path):
            dep_inputs.append(src)

    out_path = Path(out_s)
    write_romfs(out_path, entries)
    if args.depfile:
        _write_depfile(Path(args.depfile), out_path, dep_inputs)
    print(f"romfs: wrote {out_path} ({len(entries)} files, {out_path.stat().st_size / 1048576:.1f} MiB)")
    return 0


def _cmd_embed_nro(args: argparse.Namespace) -> int:
    src_nro = Path(args.src_nro)
    romfs_path = Path(args.romfs)
    dst_nro = Path(args.dst_nro)
    embed_romfs_in_nro(src_nro, romfs_path, dst_nro)
    print(f"romfs: embedded {romfs_path.name} into {dst_nro} ({dst_nro.stat().st_size / 1048576:.1f} MiB)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    p_build = sub.add_parser("build", help="Build a Horizon RomFS image from directories and/or overlay files")
    p_build.add_argument("--depfile", help="Write Ninja/Make dependency file")
    p_build.add_argument("--overlay-dir", action="append", default=[])
    p_build.add_argument("--overlay-file", action="append", default=[])
    p_build.add_argument("--out", dest="out_opt", help="Output RomFS image path")
    p_build.add_argument("pos", nargs="*", help="[src_dir] out")
    p_build.set_defaults(func=_cmd_build)

    p_embed = sub.add_parser("embed-nro", help="Embed a RomFS image into an NRO ASET trailer")
    p_embed.add_argument("src_nro")
    p_embed.add_argument("romfs")
    p_embed.add_argument("dst_nro")
    p_embed.set_defaults(func=_cmd_embed_nro)

    p_rt = sub.add_parser("runtime", help="Pack or stage Microsoft.NETCore.App BCL + ICU runtime")
    p_rt.add_argument("--clr", required=True)
    p_rt.add_argument("--tfm", default="net10.0")
    p_rt.add_argument("--config", default="Release")
    p_rt.add_argument("--variant", default="nx")
    p_rt.add_argument("--corelib", required=True)
    p_rt.add_argument("--icu", help="Path to icudt*.dat")
    p_rt.add_argument("--no-icu", action="store_true", help="Omit ICU data. Use with DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1")
    p_rt.add_argument("--props", required=True)
    p_rt.add_argument("--overlay-dir", action="append", default=[])
    p_rt.add_argument("--overlay-file", action="append", default=[])
    out_group = p_rt.add_mutually_exclusive_group(required=True)
    out_group.add_argument("--out", help="Write a Horizon RomFS image")
    out_group.add_argument("--out-dir", help="Populate a runtime directory with symlinks")
    p_rt.add_argument("--stamp", help="Optional stamp file written with --out-dir")
    p_rt.add_argument("--depfile", help="Write Ninja/Make dependency file")
    p_rt.set_defaults(func=_cmd_runtime)

    args = ap.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
