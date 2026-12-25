#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage the Horizon on-device Everest installer payload for NRO RomFS embedding."""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
from pathlib import Path
import sys
import tempfile

REPO_ROOT = Path(__file__).resolve().parents[2]
TOOLS_DIR = REPO_ROOT / "tools"


def _load_tool(name: str, filename: str):
    spec = importlib.util.spec_from_file_location(name, TOOLS_DIR / filename)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"failed to load {TOOLS_DIR / filename}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


_SKIP_SUFFIXES = {".pdb", ".xml", ".mdb"}
_SKIP_NAMES = {
    ".everest-version",
    "monomod.patcher",
    "monomod.runtimedetour.hookgen",
}
_MINST_FILES = (
    "MiniInstaller.dll",
    "MiniInstaller.deps.json",
    "MiniInstaller.runtimeconfig.json",
    "Microsoft.NET.HostModel.dll",
)


def _load_normalized_bytes(src: Path, pe_mod) -> tuple[bytes, bool]:
    if src.suffix.lower() != ".dll":
        return src.read_bytes(), False
    with tempfile.NamedTemporaryFile(suffix=".dll", delete=False) as tf:
        tmp_path = Path(tf.name)
    try:
        patched = pe_mod.patch_pe_arm64_ilonly(src, tmp_path)
        return tmp_path.read_bytes(), patched
    except ValueError:
        return src.read_bytes(), False
    finally:
        tmp_path.unlink(missing_ok=True)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--publish-dir", required=True, type=Path)
    ap.add_argument("--miniinstaller-dir", required=True, type=Path)
    ap.add_argument("--props", required=True, type=Path)
    ap.add_argument("--out-dir", required=True, type=Path)
    ap.add_argument("--manifest", required=True, type=Path)
    args = ap.parse_args()

    romfs_mod = _load_tool("yatsu_romfs", "romfs.py")
    pe_mod = _load_tool("yatsu_pe_arm64", "pe-arm64-ilonly.py")

    core_bcl = {name.lower() for name in romfs_mod.parse_netcoreapp_props(args.props)}

    if not args.publish_dir.is_dir():
        sys.exit(f"error: publish directory not found: {args.publish_dir}")

    sources: dict[str, Path] = {}
    for entry in sorted(args.publish_dir.iterdir()):
        if not entry.is_file():
            continue
        lower_name = entry.name.lower()
        if lower_name in core_bcl or lower_name in _SKIP_NAMES:
            continue
        if entry.suffix.lower() in _SKIP_SUFFIXES:
            continue
        sources[entry.name] = entry

    everest_lib_src = args.publish_dir / "everest-lib"
    required_libs = [
        ("everest-lib/FNA.dll", everest_lib_src / "FNA.dll"),
        ("everest-lib/gamecontrollerdb.txt", everest_lib_src / "gamecontrollerdb.txt"),
        (
            "everest-lib/Steamworks.NET.dll",
            everest_lib_src / "lib64-linux" / "Steamworks.NET.dll",
        ),
    ]
    for rel, src in required_libs:
        if not src.is_file():
            sys.exit(f"error: missing expected Everest payload file: {src}")
        sources[rel] = src

    for name in _MINST_FILES:
        src = args.miniinstaller_dir / name
        if src.is_file():
            sources[name] = src
        elif name != "Microsoft.NET.HostModel.dll":
            sys.exit(f"error: missing MiniInstaller output: {src}")

    everest_dir = args.out_dir / "everest"
    everest_dir.mkdir(parents=True, exist_ok=True)

    manifest_lines: list[str] = []
    desired_paths: set[Path] = set()
    updated = 0
    patched = 0

    for rel in sorted(sources):
        data, was_patched = _load_normalized_bytes(sources[rel], pe_mod)
        if was_patched:
            patched += 1
        digest = hashlib.sha256(data).hexdigest()
        manifest_lines.append(f"everest/{rel}\t{len(data)}\t{digest}\n")

        dst = everest_dir / rel
        desired_paths.add(dst)
        dst.parent.mkdir(parents=True, exist_ok=True)
        need_write = True
        if dst.is_file() and dst.stat().st_size == len(data):
            if hashlib.sha256(dst.read_bytes()).hexdigest() == digest:
                need_write = False
        if need_write:
            tmp = dst.with_suffix(dst.suffix + ".tmp")
            tmp.write_bytes(data)
            tmp.replace(dst)
            updated += 1

    removed = 0
    for existing in sorted(everest_dir.rglob("*"), reverse=True):
        if existing.is_file() or existing.is_symlink():
            if existing not in desired_paths:
                existing.unlink()
                removed += 1
        elif existing.is_dir():
            try:
                existing.rmdir()
            except OSError:
                pass

    manifest_text = "".join(manifest_lines)
    manifest_changed = True
    if args.manifest.is_file():
        if args.manifest.read_text(encoding="utf-8") == manifest_text:
            manifest_changed = False

    if manifest_changed or updated > 0 or removed > 0:
        args.manifest.parent.mkdir(parents=True, exist_ok=True)
        tmp = args.manifest.with_suffix(args.manifest.suffix + ".tmp")
        tmp.write_text(manifest_text, encoding="utf-8")
        tmp.replace(args.manifest)
        print(
            f"yatsu+everest-installer: staged {len(sources)} files "
            f"({updated} updated, {removed} removed, {patched} PE normalized)"
        )
    else:
        print(f"yatsu+everest-installer: payload up-to-date ({len(sources)} files)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
