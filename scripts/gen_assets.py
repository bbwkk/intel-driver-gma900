#!/usr/bin/env python3
"""Generate the raster / Windows branding assets from the bbwk SVG logo.

Pure Python + Pillow (no external SVG renderer): the few SVG paths of the
logo (cubic bezier outlines) are flattened and scanline-filled with the
nonzero / evenodd rules, the 'k' swoosh is coloured with its radial gradient.

Run from anywhere:  python3 scripts/gen_assets.py
Outputs (assets/):
  bbwk.ico              16/24/32/48/256 px RGBA, logo on a dark rounded plaque
  social-preview.png    1280x640 GitHub social preview card
  installer-sidebar.bmp 164x314 24-bit NSIS welcome/finish bitmap
  installer-header.bmp  150x57  24-bit NSIS header bitmap
"""
import math
import re
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets"
DARK_SVG = ASSETS / "bbwk-logo-dark.svg"

BG = (11, 16, 32)          # #0B1020
TEXT = (226, 232, 240)     # #E2E8F0

NUMBER = r"-?\d*\.?\d+(?:[eE][-+]?\d+)?"
TOKEN_RE = re.compile(r"([MmLlCcZzHhVvSsQqTtAa])|(" + NUMBER + r")")
PATH_RE = re.compile(r"<path\b([^>]*?)/?>")
ATTR_RE = re.compile(r'([\w-]+)="([^"]*)"')


def parse_svg(path):
    text = Path(path).read_text()
    paths = []
    for m in PATH_RE.finditer(text):
        attrs = dict(ATTR_RE.findall(m.group(1)))
        paths.append((attrs.get("d", ""), attrs.get("fill", "#000000"),
                      attrs.get("fill-rule", "nonzero")))
    grad = {"cx": 762.0, "cy": 488.0, "r": 680.0, "stops": []}
    m = re.search(r"<radialGradient\b([^>]*)>(.*?)</radialGradient>", text, re.S)
    if m:
        ga = dict(ATTR_RE.findall(m.group(1)))
        grad["cx"] = float(ga.get("cx", grad["cx"]))
        grad["cy"] = float(ga.get("cy", grad["cy"]))
        grad["r"] = float(ga.get("r", grad["r"]))
        for sm in re.finditer(r"<stop\b([^>]*?)/?>", m.group(2)):
            sa = dict(ATTR_RE.findall(sm.group(1)))
            off = sa.get("offset", "0")
            off = float(off[:-1]) / 100.0 if off.endswith("%") else float(off)
            col = sa.get("stop-color", "#000000").lstrip("#")
            grad["stops"].append((off, (int(col[0:2], 16), int(col[2:4], 16),
                                        int(col[4:6], 16))))
        grad["stops"].sort()
    return paths, grad


def _hex(c):
    c = c.lstrip("#")
    return (int(c[0:2], 16), int(c[2:4], 16), int(c[4:6], 16))


def flatten_path(d, steps=14):
    """Flatten an SVG path (M/L/C/Z/H/V) into subpaths of (x, y) points."""
    toks = [(m.group(1), m.group(2)) for m in TOKEN_RE.finditer(d)]
    subpaths = []
    cur = [0.0, 0.0]
    start = [0.0, 0.0]
    pts = []
    i = 0
    cmd = None
    while i < len(toks):
        c, num = toks[i]
        if c:
            cmd = c
            i += 1
            if cmd in "Zz":
                if pts:
                    subpaths.append(pts)
                    pts = []
                cur = start[:]
                continue
            continue
        # numeric argument(s) for the current command
        def nxt():
            nonlocal i
            v = float(toks[i][1])
            i += 1
            return v
        if cmd in "Mm":
            x = nxt(); y = nxt()
            if cmd == "m":
                x += cur[0]; y += cur[1]
            if pts:
                subpaths.append(pts)
            pts = [(x, y)]
            cur = [x, y]; start = [x, y]
            cmd = "l" if cmd == "m" else "L"
        elif cmd in "Ll":
            x = nxt(); y = nxt()
            if cmd == "l":
                x += cur[0]; y += cur[1]
            pts.append((x, y)); cur = [x, y]
        elif cmd in "Hh":
            x = nxt()
            if cmd == "h":
                x += cur[0]
            pts.append((x, cur[1])); cur = [x, cur[1]]
        elif cmd in "Vv":
            y = nxt()
            if cmd == "v":
                y += cur[1]
            pts.append((cur[0], y)); cur = [cur[0], y]
        elif cmd in "Cc":
            x1 = nxt(); y1 = nxt(); x2 = nxt(); y2 = nxt(); x = nxt(); y = nxt()
            if cmd == "c":
                x1 += cur[0]; y1 += cur[1]; x2 += cur[0]; y2 += cur[1]
                x += cur[0]; y += cur[1]
            x0, y0 = cur
            for k in range(1, steps + 1):
                t = k / steps
                mt = 1.0 - t
                px = (mt**3 * x0 + 3 * mt**2 * t * x1 + 3 * mt * t * t * x2
                      + t**3 * x)
                py = (mt**3 * y0 + 3 * mt**2 * t * y1 + 3 * mt * t * t * y2
                      + t**3 * y)
                pts.append((px, py))
            cur = [x, y]
        else:
            sys.stderr.write("gen_assets: unsupported path command %r\n" % cmd)
            i += 1
    if pts:
        subpaths.append(pts)
    return subpaths


def fill_mask(subpaths, size, evenodd):
    """Scanline fill the subpaths (1000x1000 user units) into a size x size mask."""
    scale = size / 1000.0
    mask = Image.new("L", (size, size), 0)
    px = mask.load()
    edges = []
    for sp in subpaths:
        n = len(sp)
        for k in range(n):
            x1, y1 = sp[k]
            x2, y2 = sp[(k + 1) % n]
            if y1 == y2:
                continue
            edges.append((x1, y1, x2, y2))
    if not edges:
        return mask
    ymin = min(min(e[1], e[3]) for e in edges)
    ymax = max(max(e[1], e[3]) for e in edges)
    r0 = max(0, int(ymin * scale))
    r1 = min(size - 1, int(ymax * scale) + 1)
    for y in range(r0, r1 + 1):
        yc = (y + 0.5) / scale
        xs = []
        for (x1, y1, x2, y2) in edges:
            if (y1 <= yc < y2) or (y2 <= yc < y1):
                t = (yc - y1) / (y2 - y1)
                xs.append((x1 + t * (x2 - x1), 1 if y2 > y1 else -1))
        if not xs:
            continue
        xs.sort()
        spans = []
        if evenodd:
            for k in range(0, len(xs) - 1, 2):
                spans.append((xs[k][0], xs[k + 1][0]))
        else:
            wind = 0
            for k in range(len(xs) - 1):
                wind += xs[k][1]
                if wind != 0:
                    spans.append((xs[k][0], xs[k + 1][0]))
        for (xa, xb) in spans:
            p0 = max(0, int(math.ceil(xa * scale - 0.5)))
            p1 = min(size - 1, int(math.floor(xb * scale - 0.5)))
            for x in range(p0, p1 + 1):
                px[x, y] = 255
    return mask


def grad_color(grad, x_user, y_user):
    dx = x_user - grad["cx"]
    dy = y_user - grad["cy"]
    t = math.hypot(dx, dy) / grad["r"]
    stops = grad["stops"]
    if t <= stops[0][0]:
        return stops[0][1]
    for k in range(1, len(stops)):
        t0, c0 = stops[k - 1]
        t1, c1 = stops[k]
        if t <= t1:
            f = (t - t0) / (t1 - t0) if t1 > t0 else 0.0
            return tuple(int(c0[i] + (c1[i] - c0[i]) * f + 0.5) for i in range(3))
    return stops[-1][1]


def render_logo(svg_path, size=1024):
    """Rasterize the logo onto a transparent size x size RGBA image."""
    paths, grad = parse_svg(svg_path)
    scale = size / 1000.0
    out = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    for d, fill, rule in paths:
        if not d:
            continue
        mask = fill_mask(flatten_path(d), size, rule == "evenodd")
        if fill.startswith("url("):
            layer = Image.new("RGBA", (size, size), (0, 0, 0, 0))
            lp = layer.load()
            mp = mask.load()
            for y in range(size):
                y_user = (y + 0.5) / scale
                for x in range(size):
                    if mp[x, y]:
                        r, g, b = grad_color(grad, (x + 0.5) / scale, y_user)
                        lp[x, y] = (r, g, b, 255)
            out = Image.alpha_composite(out, layer)
        elif fill.startswith("#"):
            col = _hex(fill) + (255,)
            layer = Image.new("RGBA", (size, size), col)
            layer.putalpha(mask)
            out = Image.alpha_composite(out, layer)
    return out


def rounded_plaque(size, margin_frac=0.10, radius_frac=0.22):
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    m = int(round(size * margin_frac))
    r = int(round(size * radius_frac))
    d.rounded_rectangle([m, m, size - m - 1, size - m - 1], radius=r, fill=BG + (255,))
    return img


def make_icon(master, path):
    sizes = [16, 24, 32, 48, 256]
    base = rounded_plaque(256)
    logo = master.resize((int(256 * 0.62), int(256 * 0.62)), Image.LANCZOS)
    off = (256 - logo.width) // 2
    base.alpha_composite(logo, (off, off))
    base.save(path, format="ICO", sizes=[(s, s) for s in sizes])
    return base


def load_font(size):
    try:
        return ImageFont.load_default(size=size)
    except TypeError:
        return ImageFont.load_default()


def make_social_preview(master, path):
    W, H = 1280, 640
    img = Image.new("RGB", (W, H), BG)
    logo = master.resize((420, 420), Image.LANCZOS)
    img.paste(logo, ((W - 420) // 2, 40), logo)
    d = ImageDraw.Draw(img)
    f1 = load_font(34)
    tx = "Intel GMA 900  \u00b7  WDDM 1.1 & Windows 7 Aero Driver"
    w1 = d.textlength(tx, font=f1)
    d.text(((W - w1) / 2, 478), tx, fill=TEXT, font=f1)
    f2 = load_font(22)
    t2 = "bbwk  \u00b7  Apache-2.0  \u00b7  Windows 7 x86"
    w2 = d.textlength(t2, font=f2)
    d.text(((W - w2) / 2, 536), t2, fill=(148, 163, 184), font=f2)
    img.save(path)


def make_installer_bitmaps(master, sidebar_path, header_path):
    # 164x314 sidebar (NSIS welcome/finish)
    W, H = 164, 314
    img = Image.new("RGB", (W, H), BG)
    logo = master.resize((130, 130), Image.LANCZOS)
    img.paste(logo, ((W - 130) // 2, 26), logo)
    d = ImageDraw.Draw(img)
    f1 = load_font(17)
    for i, line in enumerate(("Intel GMA 900", "WDDM 1.1", "Windows 7 Aero")):
        w = d.textlength(line, font=f1)
        d.text(((W - w) / 2, 196 + i * 26), line, fill=TEXT, font=f1)
    f2 = load_font(14)
    w = d.textlength("bbwk", font=f2)
    d.text(((W - w) / 2, 282), "bbwk", fill=(255, 48, 139), font=f2)
    img.save(sidebar_path, format="BMP")

    # 150x57 header bitmap
    W, H = 150, 57
    img = Image.new("RGB", (W, H), BG)
    logo = master.resize((44, 44), Image.LANCZOS)
    img.paste(logo, (W - 50, 6), logo)
    d = ImageDraw.Draw(img)
    f = load_font(13)
    d.text((6, 8), "GMA 900", fill=TEXT, font=f)
    d.text((6, 26), "WDDM 1.1", fill=(148, 163, 184), font=f)
    img.save(header_path, format="BMP")


def main():
    if not DARK_SVG.exists():
        sys.stderr.write("missing %s\n" % DARK_SVG)
        return 1
    master = render_logo(DARK_SVG, 1024)
    make_icon(master, ASSETS / "bbwk.ico")
    make_social_preview(master, ASSETS / "social-preview.png")
    make_installer_bitmaps(master, ASSETS / "installer-sidebar.bmp",
                           ASSETS / "installer-header.bmp")
    print("assets: bbwk.ico social-preview.png installer-sidebar.bmp "
          "installer-header.bmp")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
