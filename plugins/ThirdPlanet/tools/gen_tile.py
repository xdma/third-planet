#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Draws Third Planet's Sounds mode tile and Track Edit icon (deps/mpc-plugin-sdk/docs/plugin-images.md):

    plugins/ThirdPlanet/browser_images/soundsmode.png   270 x 110, rounded corners (4 px)
    plugins/ThirdPlanet/browser_images/trackedit.png     64 x 64, a circle with the white arrow

    python3 plugins/ThirdPlanet/tools/gen_tile.py [--preview grid.png] [--out dir]

The SKY page's motif on a night sky: the chord's disc with its ring of dots, an orbit, a red planet; the name
THIRD PLANET big and centred, in cream with a soft dark glow. Colours come from layout.py. The SDK build copies
browser_images/ into Plugin Skins/browser_images/. A build-time tool: needs Pillow (gen_art.py does not).
"""
import argparse
import math
import os
import random
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
SDK_TOOLS = os.path.join(PROJECT, "..", "..", "deps", "mpc-plugin-sdk", "tools")
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.abspath(SDK_TOOLS))
import layout as L  # noqa: E402
import make_tile  # noqa: E402  (round_corners, make_preview)
import skin_art  # noqa: E402  (track_edit_icon)

FONTS = os.path.join(os.path.abspath(SDK_TOOLS), "fonts")
TITLE_FONT = os.path.join(FONTS, "TitilliumWeb-Black.ttf")
PREVIEW_FONT = os.path.join(FONTS, "TitilliumWeb-Regular.ttf")

TW, TH = make_tile.TILE_W, make_tile.TILE_H
S = 4                                    # supersampling
NAME = ("THIRD", "PLANET")
NAME_MAX_W, NAME_MAX_H = 0.74, 0.70      # of the tile (guideline: 60-80 % of the width)
LEADING = 0.20                           # gap between the two lines, as a fraction of the cap height

SKY_TOP = (12, 18, 46)                   # the night sky: deep blue-black
SKY_BOTTOM = (3, 4, 14)
NEBULA = (40, 62, 150)                   # a blue haze behind the planet
WARM = (120, 34, 30)                     # a faint red haze, from the accent
CREAM = L.CREAM[:3]
ACCENT = L.ACCENT[:3]


def rgba(c, a=255):
    return tuple(int(v) for v in c[:3]) + (int(a),)


def gradient(w, h, top, bottom):
    col = Image.new("RGBA", (1, h))
    for y in range(h):
        t = y / max(1, h - 1)
        col.putpixel((0, y), rgba([top[i] + (bottom[i] - top[i]) * t for i in range(3)]))
    return col.resize((w, h))


def haze(img, cx, cy, rx, ry, colour, strength):
    """A soft elliptical glow of colour, added over img."""
    w, h = img.size
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).ellipse((cx - rx, cy - ry, cx + rx, cy + ry), fill=int(255 * strength))
    m = m.filter(ImageFilter.GaussianBlur(max(rx, ry) * 0.45))
    layer = Image.new("RGBA", (w, h), rgba(colour, 0))
    layer.putalpha(m)
    img.alpha_composite(layer)


def dot(d, x, y, r, colour):
    d.ellipse((x - r, y - r, x + r, y + r), fill=colour)


def stars(img, rng, n, keep_out, scale):
    """Small field stars, none inside the keep_out boxes (l, t, r, b) or near the edges."""
    w, h = img.size
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    placed = 0
    while placed < n:
        x, y = rng.uniform(6 * scale, w - 6 * scale), rng.uniform(6 * scale, h - 6 * scale)
        if any(k[0] < x < k[2] and k[1] < y < k[3] for k in keep_out):
            continue
        b = rng.random()
        r = (0.45 + 0.55 * b) * scale
        dot(d, x, y, r, rgba(CREAM, 70 + 150 * b * b))
        placed += 1
    img.alpha_composite(layer)


def planet_motif(img, cx, cy, disc_r, ring_r, dots, scale, alpha=1.0, lit=0.75, start=-90.0):
    """The SKY page's chord disc: a cream circle, its ring of dots (the first `lit` fraction bright, the rest dim,
    as the ring fills over a phrase)."""
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    # A faint glow behind the dots, like the dots' halo on the MPC.
    glow = Image.new("RGBA", img.size, (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow)
    for i in range(dots):
        if i / dots < lit:
            a = math.radians(start + 360.0 * i / dots)
            dot(gd, cx + ring_r * math.cos(a), cy + ring_r * math.sin(a), 3.2 * scale, rgba(CREAM, 120 * alpha))
    img.alpha_composite(glow.filter(ImageFilter.GaussianBlur(2.2 * scale)))
    for i in range(dots):
        a = math.radians(start + 360.0 * i / dots)
        on = i / dots < lit
        r = (1.55 if on else 0.95) * scale
        dot(d, cx + ring_r * math.cos(a), cy + ring_r * math.sin(a), r, rgba(CREAM, (235 if on else 90) * alpha))
    w = 1.6 * scale
    d.ellipse((cx - disc_r, cy - disc_r, cx + disc_r, cy + disc_r), outline=rgba(CREAM, 225 * alpha), width=int(w))
    img.alpha_composite(layer)


def orbit(img, cx, cy, rx, ry, scale, alpha, tilt=0.0):
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    pts = []
    for i in range(361):
        a = math.radians(i)
        x, y = rx * math.cos(a), ry * math.sin(a)
        ct, st = math.cos(tilt), math.sin(tilt)
        pts.append((cx + x * ct - y * st, cy + x * st + y * ct))
    d.line(pts, fill=rgba(CREAM, alpha), width=max(1, int(0.9 * scale)))
    img.alpha_composite(layer)
    return pts


def red_planet(img, x, y, r, scale):
    """The red accent: a small planet with a soft glow (the SKY page's red puck)."""
    glow = Image.new("RGBA", img.size, (0, 0, 0, 0))
    dot(ImageDraw.Draw(glow), x, y, r * 2.2, rgba(ACCENT, 150))
    img.alpha_composite(glow.filter(ImageFilter.GaussianBlur(r * 1.1)))
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    dot(d, x, y, r, rgba(ACCENT))
    img.alpha_composite(layer.filter(ImageFilter.GaussianBlur(0.4 * scale)))


# ---------------------------------------------------------------------------------------------
# The name
# ---------------------------------------------------------------------------------------------
def fit_title(max_w, max_h):
    """The largest font for the two lines, measured by their ink (caps: no descenders), centred."""
    size = 200 * S
    while size > 10 * S:
        f = ImageFont.truetype(TITLE_FONT, size)
        boxes = [f.getbbox(t, anchor="ls") for t in NAME]
        cap = max(-b[1] for b in boxes)
        width = max(b[2] - b[0] for b in boxes)
        height = cap * len(NAME) + cap * LEADING * (len(NAME) - 1)
        if width <= max_w and height <= max_h:
            return f, cap, width, height
        size -= S
    raise SystemExit("gen_tile: the name does not fit")


def title_mask(size, font, cap, height):
    w, h = size
    mask = Image.new("L", size, 0)
    d = ImageDraw.Draw(mask)
    top = (h - height) / 2.0
    for i, t in enumerate(NAME):
        l, _, r, _ = font.getbbox(t, anchor="ls")
        base = top + cap + i * cap * (1 + LEADING)
        d.text(((w - (r - l)) / 2.0 - l, base), t, font=font, fill=255, anchor="ls")
    return mask


def draw_title(img):
    w, h = img.size
    font, cap, width, height = fit_title(w * NAME_MAX_W, h * NAME_MAX_H)
    mask = title_mask(img.size, font, cap, height)
    # The soft dark glow: a widened, blurred black copy, twice.
    halo = mask.filter(ImageFilter.MaxFilter(2 * S + 1)).filter(ImageFilter.GaussianBlur(4 * S))
    halo = halo.point(lambda v: int(v * 0.75))
    shadow = Image.new("RGBA", img.size, (0, 0, 0, 0))
    shadow.putalpha(halo)
    img.alpha_composite(shadow)
    img.alpha_composite(shadow)
    fill = Image.new("RGBA", img.size, rgba(CREAM, 0))
    fill.putalpha(mask)
    img.alpha_composite(fill)
    return width / w, height / h, mask.getbbox()


# ---------------------------------------------------------------------------------------------
# The pictures
# ---------------------------------------------------------------------------------------------
def tile_background():
    """The tile's picture without the name, at S x."""
    w, h = TW * S, TH * S
    img = gradient(w, h, SKY_TOP, SKY_BOTTOM)
    cx, cy = 236 * S, 58 * S                 # the planet: right, half out of the tile
    haze(img, cx, cy, 70 * S, 60 * S, NEBULA, 0.55)
    haze(img, 30 * S, 96 * S, 60 * S, 34 * S, WARM, 0.35)
    rng = random.Random(1977)
    disc = (cx - 30 * S, cy - 30 * S, cx + 30 * S, cy + 30 * S)
    stars(img, rng, 34, [(40 * S, 14 * S, 230 * S, 96 * S), disc], S)
    stars(img, rng, 10, [disc], S * 0.8)
    # The outer orbit sweeps round the planet, across the tile behind the name; the red planet rides it.
    pts = orbit(img, cx, cy, 214 * S, 62 * S, S, 55, tilt=math.radians(-8))
    planet_motif(img, cx, cy, 24 * S, 33 * S, 24, S, alpha=0.95, lit=0.7, start=100)
    px, py = pts[188]
    red_planet(img, px, py, 4.2 * S, S)
    return img


def icon_picture():
    """A close-up of the planet for the Track Edit icon, 256 x 256: the disc round the arrow, the ring of dots,
    a blue haze to the rim so the icon stands out on the grey Main panel, the red planet on its orbit."""
    n = 256
    img = gradient(n, n, (26, 40, 104), (10, 16, 52))
    haze(img, n / 2, n / 2, 150, 150, (52, 82, 190), 0.55)
    # Dark round the arrow, so the white reads.
    core = Image.new("L", (n, n), 0)
    ImageDraw.Draw(core).ellipse((n / 2 - 66, n / 2 - 66, n / 2 + 66, n / 2 + 66), fill=200)
    core = core.filter(ImageFilter.GaussianBlur(20))
    dark = Image.new("RGBA", (n, n), rgba(SKY_BOTTOM, 0))
    dark.putalpha(core)
    img.alpha_composite(dark)
    rng = random.Random(64)
    stars(img, rng, 14, [(40, 40, 216, 216)], 2.0)
    planet_motif(img, n / 2, n / 2, 64, 88, 20, 3.0, alpha=1.0, lit=0.75, start=110)
    pts = orbit(img, n / 2, n / 2, 113, 113, 2.4, 0)        # (invisible) the planet's path
    x, y = pts[318]
    red_planet(img, x, y, 12, 3.0)
    return img


def generate(out_dir, preview=None):
    os.makedirs(out_dir, exist_ok=True)
    big = tile_background()
    cov_w, cov_h, box = draw_title(big)
    tile = make_tile.round_corners(big.resize((TW, TH), Image.LANCZOS), make_tile.CORNER)
    tile_path = os.path.join(out_dir, "soundsmode.png")
    tile.save(tile_path, optimize=True)
    icon_path = os.path.join(out_dir, "trackedit.png")
    icon, info = skin_art.track_edit_icon(icon_picture(), icon_path)
    for path, size in ((tile_path, (TW, TH)), (icon_path, (64, 64))):
        im = Image.open(path)
        assert im.size == size and im.mode == "RGBA", (path, im.size, im.mode)
        kb = os.path.getsize(path) / 1024.0
        assert kb < 100, (path, kb)
        print("gen_tile: %s %dx%d %.1f KB" % (path, size[0], size[1], kb))
    print("gen_tile: name covers %.0f %% of the width, %.0f %% of the height (box %s at 1x)"
          % (cov_w * 100, cov_h * 100, tuple(v // S for v in box)))
    print("gen_tile: icon rim chroma %.0f (>= %d), contrast %.2f, arrow glow %s"
          % (info["edge_chroma"], skin_art.ICON_MIN_CHROMA, info["edge_contrast"], info["glow"]))
    if not info["edge_ok"]:
        raise SystemExit("gen_tile: the icon's rim is too grey for the Main mode panel")
    if preview:
        make_tile.make_preview(tile, preview, PREVIEW_FONT)
        print("gen_tile: preview %s" % preview)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=os.path.join(PROJECT, "browser_images"))
    ap.add_argument("--preview", metavar="PNG", help="also write a mock Sounds mode grid with the tile in it")
    a = ap.parse_args()
    generate(a.out, a.preview)


if __name__ == "__main__":
    main()
