#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage the Webleste loader artwork as C headers for the native startup splash.

The startup splash draws before FNA/SDL initializes, so the pre-composited
Webleste loader background (celeste-wasm frontend/src/game/loading.tsx) and
1bpp console font are compiled directly into plugins/splash/.

Two headers are produced (both are checked in; this script only reproduces them):

  startup_splash_bg.h    background, pre-composited exactly as the browser paints it.
  startup_splash_font.h  16x16 1bpp console font (libnx default font).

Background compositing (frontend/src/styles.css + loading.tsx):

  .loader            background-color: var(--loader-bg)              (default #AC9CD1)
  .bg                background-color: color-mix(in srgb, var(--loader-bg), white 1%)
                     background-image:   url(loader_gradient.webp)
                     background-blend-mode: overlay
                     background-size: cover
                     opacity: 0.4
  cog / text         painted above .bg

so for base = var(--loader-bg), the static result is

  elem  = 0.99*base + 0.01*white
  cr    = (1-a)*elem + a*overlay(elem, gradient.rgb)     (a = gradient alpha/255)
  final = 0.4*cr + 0.6*base

The 1280x720 composite is then box-downsampled to 64x36 RGB888 and bilinearly
upscaled again by the renderer.

Usage:
  gen_splash_assets.py \
      --font     <libnx>/nx/data/default_font.bin \
      [--gradient plugins/splash/tools/loader_gradient.webp] \
      [--out      plugins/splash]
"""

import argparse
import math
import os
from pathlib import Path
import shutil
import subprocess

try:
    from PIL import Image
except ImportError:
    Image = None

LOADER_BG = (0xAC, 0x9C, 0xD1)
SCREEN_W, SCREEN_H = 1280, 720
THUMB_W, THUMB_H = 64, 36


def overlay(cb, cs):
    """W3C overlay() blend of one 0..1 channel."""
    return 2 * cb * cs if cb <= 0.5 else 1 - 2 * (1 - cb) * (1 - cs)


def _decode_webp_rgba(gradient_path):
    dwebp = shutil.which("dwebp")
    if not dwebp:
        raise SystemExit("Pillow is not installed and dwebp was not found in PATH")
    pam = subprocess.check_output([dwebp, str(gradient_path), "-pam", "-o", "-"], stderr=subprocess.DEVNULL)
    hdr_end = pam.index(b"ENDHDR\n")
    w = h = depth = 0
    for line in pam[:hdr_end].decode("ascii").splitlines():
        parts = line.split()
        if len(parts) == 2:
            if parts[0] == "WIDTH":
                w = int(parts[1])
            elif parts[0] == "HEIGHT":
                h = int(parts[1])
            elif parts[0] == "DEPTH":
                depth = int(parts[1])
    raw = pam[hdr_end + len(b"ENDHDR\n"):]
    if depth == 3:
        rgba = bytearray(w * h * 4)
        for i in range(w * h):
            rgba[i * 4:i * 4 + 3] = raw[i * 3:i * 3 + 3]
            rgba[i * 4 + 3] = 255
        return w, h, bytes(rgba)
    if depth != 4:
        raise SystemExit(f"unexpected PAM depth {depth}")
    return w, h, raw


def _compose_background_fallback(gradient_path, base_rgb, preview_path=None):
    src_w, src_h, raw = _decode_webp_rgba(gradient_path)
    scale = max(SCREEN_W / src_w, SCREEN_H / src_h)
    scaled_w = round(src_w * scale)
    scaled_h = round(src_h * scale)
    ox = (scaled_w - SCREEN_W) // 2
    oy = (scaled_h - SCREEN_H) // 2

    elem = tuple(round(0.99 * c + 0.01 * 255) for c in base_rgb)
    full = bytearray(SCREEN_W * SCREEN_H * 3)

    # Precompute source X coordinates and weights for bilinear cover resize.
    x_map = []
    for x in range(SCREEN_W):
        u = ((x + ox) + 0.5) * src_w / scaled_w - 0.5
        u0 = max(0, min(src_w - 1, math.floor(u)))
        u1 = max(0, min(src_w - 1, u0 + 1))
        fu = max(0.0, min(1.0, u - math.floor(u)))
        x_map.append((u0 * 4, u1 * 4, fu))

    idx = 0
    for y in range(SCREEN_H):
        v = ((y + oy) + 0.5) * src_h / scaled_h - 0.5
        v0 = max(0, min(src_h - 1, math.floor(v)))
        v1 = max(0, min(src_h - 1, v0 + 1))
        fv = max(0.0, min(1.0, v - math.floor(v)))
        row0 = v0 * src_w * 4
        row1 = v1 * src_w * 4
        inv_fv = 1.0 - fv
        for u0_off, u1_off, fu in x_map:
            inv_fu = 1.0 - fu
            p00 = row0 + u0_off
            p10 = row0 + u1_off
            p01 = row1 + u0_off
            p11 = row1 + u1_off
            a = (
                (raw[p00 + 3] * inv_fu + raw[p10 + 3] * fu) * inv_fv
                + (raw[p01 + 3] * inv_fu + raw[p11 + 3] * fu) * fv
            ) / 255.0
            if a <= 0.0:
                for c in range(3):
                    full[idx] = min(255, max(0, round(0.4 * elem[c] + 0.6 * base_rgb[c])))
                    idx += 1
            else:
                inv_a = 1.0 - a
                for c in range(3):
                    s_ch = (
                        (raw[p00 + c] * inv_fu + raw[p10 + c] * fu) * inv_fv
                        + (raw[p01 + c] * inv_fu + raw[p11 + c] * fu) * fv
                    )
                    cr = inv_a * elem[c] + a * overlay(elem[c] / 255.0, s_ch / 255.0) * 255.0
                    full[idx] = min(255, max(0, round(0.4 * cr + 0.6 * base_rgb[c])))
                    idx += 1

    if preview_path:
        with open(preview_path, "wb") as pf:
            pf.write(f"P6\n{SCREEN_W} {SCREEN_H}\n255\n".encode("ascii"))
            pf.write(full)

    # Exact 20x20 box downsample from 1280x720 to 64x36.
    bw = SCREEN_W // THUMB_W
    bh = SCREEN_H // THUMB_H
    area = bw * bh
    thumb = bytearray(THUMB_W * THUMB_H * 3)
    t_idx = 0
    for ty in range(THUMB_H):
        y0 = ty * bh
        for tx in range(THUMB_W):
            x0 = tx * bw
            sr = sg = sb = 0
            for y in range(y0, y0 + bh):
                base_off = (y * SCREEN_W + x0) * 3
                for x in range(bw):
                    off = base_off + x * 3
                    sr += full[off]
                    sg += full[off + 1]
                    sb += full[off + 2]
            thumb[t_idx] = round(sr / area)
            thumb[t_idx + 1] = round(sg / area)
            thumb[t_idx + 2] = round(sb / area)
            t_idx += 3
    return bytes(thumb)


def compose_background(gradient_path, base_rgb, preview_path=None):
    if Image is None:
        return _compose_background_fallback(gradient_path, base_rgb, preview_path)

    src = Image.open(gradient_path).convert("RGBA")

    # background-size: cover
    scale = max(SCREEN_W / src.width, SCREEN_H / src.height)
    scaled = src.resize((round(src.width * scale), round(src.height * scale)), Image.BILINEAR)
    ox = (scaled.width - SCREEN_W) // 2
    oy = (scaled.height - SCREEN_H) // 2
    img = scaled.crop((ox, oy, ox + SCREEN_W, oy + SCREEN_H))

    elem = tuple(round(0.99 * c + 0.01 * 255) for c in base_rgb)
    out = bytearray(SCREEN_W * SCREEN_H * 3)
    px = img.load()
    i = 0
    for y in range(SCREEN_H):
        for x in range(SCREEN_W):
            r, g, b, a = px[x, y]
            alpha = a / 255.0
            if alpha == 0.0:
                cr = elem
            else:
                cr = tuple(
                    (1 - alpha) * elem[c] + alpha * overlay(elem[c] / 255.0, (r, g, b)[c] / 255.0) * 255.0
                    for c in range(3)
                )
            for c in range(3):
                out[i] = min(255, max(0, round(0.4 * cr[c] + 0.6 * base_rgb[c])))
                i += 1

    full = Image.frombytes("RGB", (SCREEN_W, SCREEN_H), bytes(out))
    if preview_path:
        full.save(preview_path)
    return full.resize((THUMB_W, THUMB_H), Image.BOX).tobytes()


def write_array(f, prefix, per_line, fmt, values):
    for i in range(0, len(values), per_line):
        row = values[i:i + per_line]
        f.write(prefix + "".join(fmt % v for v in row).rstrip())
        f.write("\n")


def emit_bg(data, path, base_rgb):
    base_hex = "#%02x%02x%02x" % base_rgb
    with open(path, "w") as f:
        f.write(
            "/* Generated by plugins/splash/tools/gen_splash_assets.py - do not edit.\n"
            " *\n"
            " * Webleste loader background (celeste-wasm):\n"
            " *   frontend/public/loader_gradient.webp\n"
            " * composited over --loader-bg %s as loading.tsx/styles.css\n"
            " * paint it, then box-downsampled to %dx%d RGB888.\n"
            " *\n"
            " * Upstream: Webleste (https://github.com/MercuryWorkshop/celeste-wasm), frontend/public/.\n"
            " */\n" % (base_hex, THUMB_W, THUMB_H)
        )
        f.write("#pragma once\n\n")
        f.write("#define SPLASH_BG_W %d\n#define SPLASH_BG_H %d\n\n" % (THUMB_W, THUMB_H))
        f.write("static const unsigned char splash_bg_rgb[SPLASH_BG_W * SPLASH_BG_H * 3] = {\n")
        write_array(f, "    ", 16, "0x%02x, ", list(data))
        f.write("};\n")
    return len(data)


def emit_font(font_bytes, path):
    glyphs = len(font_bytes) // 32
    words = []
    for g in range(glyphs):
        for row in range(16):
            o = g * 32 + row * 2
            words.append(font_bytes[o] | (font_bytes[o + 1] << 8))
    with open(path, "w") as f:
        f.write(
            "/* Generated by plugins/splash/tools/gen_splash_assets.py - do not edit.\n"
            " *\n"
            " * 16x16 1bpp console font, %d glyphs (ASCII/byte value = index).\n"
            " * Row = one little-endian u16, bit 15 = leftmost pixel.\n"
            " *\n"
            " * Source: libnx nx/data/default_font.bin (ISC License).\n"
            " */\n" % glyphs
        )
        f.write("#pragma once\n\n")
        f.write("#define SPLASH_FONT_GLYPHS %d\n\n" % glyphs)
        f.write("static const unsigned short splash_font16x16[SPLASH_FONT_GLYPHS * 16] = {\n")
        write_array(f, "    ", 8, "0x%04x, ", words)
        f.write("};\n")
    return len(words) * 2


def main():
    script_dir = Path(__file__).resolve().parent
    ap = argparse.ArgumentParser()
    ap.add_argument("--gradient", default=str(script_dir / "loader_gradient.webp"),
                    help="loader_gradient.webp path")
    ap.add_argument("--font", required=True, help="libnx nx/data/default_font.bin")
    ap.add_argument("--out", default=str(script_dir.parent),
                    help="output directory")
    ap.add_argument("--base-color", default="#%02X%02X%02X" % LOADER_BG,
                    help="--loader-bg base colour (#rrggbb)")
    ap.add_argument("--preview", help="also write the full 1280x720 composite here")
    args = ap.parse_args()

    base_hex = args.base_color.lstrip("#")
    if len(base_hex) != 6:
        raise SystemExit("--base-color wants #rrggbb")
    base_rgb = tuple(int(base_hex[i:i + 2], 16) for i in (0, 2, 4))

    with open(args.font, "rb") as f:
        font_bytes = f.read()
    if len(font_bytes) % 32 != 0 or len(font_bytes) // 32 != 256:
        raise SystemExit("unexpected font size %d (want 256 glyphs x 32 bytes)" % len(font_bytes))

    thumb = compose_background(args.gradient, base_rgb, args.preview)
    bg_bytes = emit_bg(thumb, os.path.join(args.out, "startup_splash_bg.h"), base_rgb)
    font_size = emit_font(font_bytes, os.path.join(args.out, "startup_splash_font.h"))
    print("splash_bg_rgb:   %d bytes (%dx%d)" % (bg_bytes, THUMB_W, THUMB_H))
    print("splash_font16x16: %d bytes (256 glyphs)" % font_size)


if __name__ == "__main__":
    main()
