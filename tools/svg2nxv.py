#!/usr/bin/env python3
"""svg2nxv.py — compile a small SVG subset into NeXS31 .nxv vector assets.

Supported SVG features (host-side build tool, Python 3 stdlib only):
  * <rect>, <circle>, <ellipse>, <polygon>, <polyline>, <path> (filled only)
  * <g> groups, transform: translate/scale/matrix/rotate
  * fill colors (#rgb, #rrggbb, rgb(), a few names), fill-opacity, opacity,
    simple style="fill:...;opacity:..." attributes
  * path commands M/L/H/V/C/S/Q/T/Z in absolute and relative forms
    (cubics/quadratics are flattened to line segments; arcs are rejected)
  * strokes, gradients, text, images and CSS are not supported (ignored)

Output .nxv (UTF-8 text, one command per line, integer coordinates):
  canvas W H
  rect x y w h r g b a
  poly N x1 y1 ... xN yN r g b a

Usage:
  svg2nxv.py --batch assets/svg assets/nxv     # *.svg -> *.nxv + manifest.txt
  svg2nxv.py icon.svg -o icon.nxv
"""
import argparse
import math
import os
import re
import sys
import xml.etree.ElementTree as ET

NAMED = {
    "black": (0, 0, 0), "white": (255, 255, 255), "red": (255, 0, 0),
    "green": (0, 128, 0), "blue": (0, 0, 255), "yellow": (255, 255, 0),
    "orange": (255, 165, 0), "gray": (128, 128, 128), "grey": (128, 128, 128),
    "silver": (192, 192, 192), "teal": (0, 128, 128), "navy": (0, 0, 128),
    "purple": (128, 0, 128), "maroon": (128, 0, 0), "lime": (0, 255, 0),
    "aqua": (0, 255, 255), "cyan": (0, 255, 255), "transparent": (0, 0, 0, 0),
}

IDENTITY = (1.0, 0.0, 0.0, 1.0, 0.0, 0.0)


def mat_mul(p, l):
    """Compose parent matrix p with local matrix l (apply l first, then p)."""
    pa, pb, pc, pd, pe, pf = p
    la, lb, lc, ld, le, lf = l
    return (
        pa * la + pc * lb,
        pb * la + pd * lb,
        pa * lc + pc * ld,
        pb * lc + pd * ld,
        pa * le + pc * lf + pe,
        pb * le + pd * lf + pf,
    )


def apply(m, x, y):
    a, b, c, d, e, f = m
    return (a * x + c * y + e, b * x + d * y + f)


def parse_transform(text):
    m = IDENTITY
    if not text:
        return m
    for name, args in re.findall(r"([a-zA-Z]+)\s*\(([^)]*)\)", text):
        vals = [float(v) for v in re.findall(r"[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?", args)]
        if name == "translate":
            tx = vals[0] if vals else 0.0
            ty = vals[1] if len(vals) > 1 else 0.0
            t = (1.0, 0.0, 0.0, 1.0, tx, ty)
        elif name == "scale":
            sx = vals[0] if vals else 1.0
            sy = vals[1] if len(vals) > 1 else sx
            t = (sx, 0.0, 0.0, sy, 0.0, 0.0)
        elif name == "matrix" and len(vals) >= 6:
            t = tuple(vals[:6])
        elif name == "rotate":
            ang = math.radians(vals[0] if vals else 0.0)
            cx = vals[1] if len(vals) > 2 else 0.0
            cy = vals[2] if len(vals) > 2 else 0.0
            co, si = math.cos(ang), math.sin(ang)
            t = (co, si, -si, co, cx - co * cx + si * cy, cy - si * cx - co * cy)
        else:
            continue
        m = mat_mul(m, t)
    return m


def parse_color(text, opacity):
    text = text.strip()
    if text in NAMED:
        rgb = NAMED[text]
        r, g, b = rgb[0], rgb[1], rgb[2]
    elif text.startswith("#"):
        h = text[1:]
        if len(h) == 3:
            h = "".join(ch * 2 for ch in h)
        if len(h) != 6:
            raise ValueError("bad color: " + text)
        r, g, b = int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16)
    elif text.startswith("rgb("):
        nums = [int(float(v)) for v in text[4:-1].split(",")]
        r, g, b = nums[0], nums[1], nums[2]
    else:
        raise ValueError("unsupported color: " + text)
    a = int(round(max(0.0, min(1.0, opacity)) * 255.0))
    return (max(0, min(255, r)), max(0, min(255, g)), max(0, min(255, b)), a)


def elem_style(elem):
    attrs = dict(elem.attrib)
    style = attrs.get("style", "")
    for part in style.split(";"):
        if ":" in part:
            k, v = part.split(":", 1)
            attrs[k.strip()] = v.strip()
    fill = attrs.get("fill", "#000000").strip()
    if fill == "none" or fill.startswith("url("):
        return None
    try:
        fo = float(attrs.get("fill-opacity", "1"))
        op = float(attrs.get("opacity", "1"))
        return parse_color(fill, fo * op)
    except ValueError:
        return None


def fnum(attrs, name, default=0.0):
    value = attrs.get(name)
    if value is None:
        return default
    return float(re.findall(r"[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?", value)[0])


PATH_TOKEN = re.compile(r"[MmLlHhVvCcSsQqTtZzAa]|[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?")


def flatten_cubic(p0, p1, p2, p3, steps=10):
    pts = []
    for i in range(1, steps + 1):
        t = i / float(steps)
        u = 1.0 - t
        x = (u * u * u) * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t * t * t * p3[0]
        y = (u * u * u) * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t * t * t * p3[1]
        pts.append((x, y))
    return pts


def flatten_quad(p0, p1, p2, steps=8):
    pts = []
    for i in range(1, steps + 1):
        t = i / float(steps)
        u = 1.0 - t
        x = u * u * p0[0] + 2 * u * t * p1[0] + t * t * p2[0]
        y = u * u * p0[1] + 2 * u * t * p1[1] + t * t * p2[1]
        pts.append((x, y))
    return pts


def parse_path(d):
    """Return a list of polygons (lists of (x, y) floats)."""
    tokens = PATH_TOKEN.findall(d or "")
    polygons = []
    sub = []
    cx = cy = sx = sy = 0.0
    last_ctrl = None
    last_cmd = None
    i = 0
    cmd = None

    def flush():
        nonlocal sub
        if len(sub) >= 2:
            polygons.append(sub)
        sub = []

    def take(n):
        nonlocal i
        vals = []
        for _ in range(n):
            if i >= len(tokens):
                raise ValueError("truncated path data")
            vals.append(float(tokens[i]))
            i += 1
        return vals

    while i < len(tokens):
        tok = tokens[i]
        if re.match(r"[A-Za-z]", tok):
            cmd = tok
            i += 1
            if cmd in "Zz":
                flush()
                cx, cy = sx, sy
                last_ctrl = None
                last_cmd = cmd
                cmd = None
                continue
        elif cmd is None:
            raise ValueError("path data without command")
        rel = cmd.islower()
        up = cmd.upper()
        if up == "M":
            x, y = take(2)
            if rel:
                x, y = cx + x, cy + y
            flush()
            cx, cy = x, y
            sx, sy = x, y
            sub = [(cx, cy)]
            last_ctrl = None
            cmd = "l" if rel else "L"
            last_cmd = "M"
            continue
        if up == "L":
            x, y = take(2)
            if rel:
                x, y = cx + x, cy + y
            cx, cy = x, y
            sub.append((cx, cy))
            last_ctrl = None
        elif up == "H":
            (x,) = take(1)
            cx = cx + x if rel else x
            sub.append((cx, cy))
            last_ctrl = None
        elif up == "V":
            (y,) = take(1)
            cy = cy + y if rel else y
            sub.append((cx, cy))
            last_ctrl = None
        elif up == "C":
            x1, y1, x2, y2, x, y = take(6)
            if rel:
                x1, y1, x2, y2, x, y = cx + x1, cy + y1, cx + x2, cy + y2, cx + x, cy + y
            sub.extend(flatten_cubic((cx, cy), (x1, y1), (x2, y2), (x, y)))
            last_ctrl = (x2, y2)
            cx, cy = x, y
        elif up == "S":
            x2, y2, x, y = take(4)
            if rel:
                x2, y2, x, y = cx + x2, cy + y2, cx + x, cy + y
            if last_ctrl is not None and last_cmd is not None and last_cmd.upper() in "CS":
                x1, y1 = 2 * cx - last_ctrl[0], 2 * cy - last_ctrl[1]
            else:
                x1, y1 = cx, cy
            sub.extend(flatten_cubic((cx, cy), (x1, y1), (x2, y2), (x, y)))
            last_ctrl = (x2, y2)
            cx, cy = x, y
        elif up == "Q":
            x1, y1, x, y = take(4)
            if rel:
                x1, y1, x, y = cx + x1, cy + y1, cx + x, cy + y
            sub.extend(flatten_quad((cx, cy), (x1, y1), (x, y)))
            last_ctrl = (x1, y1)
            cx, cy = x, y
        elif up == "T":
            x, y = take(2)
            if rel:
                x, y = cx + x, cy + y
            if last_ctrl is not None and last_cmd is not None and last_cmd.upper() in "QT":
                x1, y1 = 2 * cx - last_ctrl[0], 2 * cy - last_ctrl[1]
            else:
                x1, y1 = cx, cy
            sub.extend(flatten_quad((cx, cy), (x1, y1), (x, y)))
            last_ctrl = (x1, y1)
            cx, cy = x, y
        elif up == "A":
            raise ValueError("SVG arc commands are not supported by svg2nxv")
        else:
            raise ValueError("unsupported path command: " + cmd)
        last_cmd = cmd
    flush()
    return polygons


def round_point(p):
    return (int(math.floor(p[0] + 0.5)), int(math.floor(p[1] + 0.5)))


def clean_polygon(points):
    out = []
    for p in points:
        q = round_point(p)
        if not out or out[-1] != q:
            out.append(q)
    if len(out) > 2 and out[0] == out[-1]:
        out.pop()
    return out


def emit_poly(points, color, lines):
    pts = clean_polygon(points)
    if len(pts) < 3:
        return
    parts = ["poly", str(len(pts))]
    for x, y in pts:
        parts.append(str(x))
        parts.append(str(y))
    parts.extend(str(c) for c in color)
    lines.append(" ".join(parts))


def walk(elem, matrix, lines):
    tag = elem.tag.split("}")[-1]
    local = parse_transform(elem.attrib.get("transform", ""))
    m = mat_mul(matrix, local)
    if tag in ("svg", "g"):
        for child in list(elem):
            walk(child, m, lines)
        return
    color = elem_style(elem)
    if color is None:
        return
    attrs = elem.attrib
    if tag == "rect":
        x = fnum(attrs, "x")
        y = fnum(attrs, "y")
        w = fnum(attrs, "width")
        h = fnum(attrs, "height")
        if w <= 0 or h <= 0:
            return
        if m == IDENTITY:
            rx, ry = round_point((x, y))
            rw, rh = round_point((w, h))
            parts = ["rect", str(rx), str(ry), str(rw), str(rh)]
            parts.extend(str(c) for c in color)
            lines.append(" ".join(parts))
        else:
            pts = [apply(m, x, y), apply(m, x + w, y), apply(m, x + w, y + h), apply(m, x, y + h)]
            emit_poly(pts, color, lines)
    elif tag in ("circle", "ellipse"):
        cx = fnum(attrs, "cx")
        cy = fnum(attrs, "cy")
        if tag == "circle":
            rx = ry = fnum(attrs, "r")
        else:
            rx = fnum(attrs, "rx")
            ry = fnum(attrs, "ry")
        if rx <= 0 or ry <= 0:
            return
        pts = []
        steps = 24
        for k in range(steps):
            ang = 2.0 * math.pi * k / steps
            pts.append(apply(m, cx + rx * math.cos(ang), cy + ry * math.sin(ang)))
        emit_poly(pts, color, lines)
    elif tag in ("polygon", "polyline"):
        nums = [float(v) for v in re.findall(r"[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?", attrs.get("points", ""))]
        pts = [(nums[k], nums[k + 1]) for k in range(0, len(nums) - 1, 2)]
        pts = [apply(m, x, y) for x, y in pts]
        emit_poly(pts, color, lines)
    elif tag == "path":
        for sub in parse_path(attrs.get("d", "")):
            emit_poly([apply(m, x, y) for x, y in sub], color, lines)
    # other tags (text, image, line, ...) are ignored


def convert_file(src):
    tree = ET.parse(src)
    root = tree.getroot()
    w = fnum(root.attrib, "width", 0.0)
    h = fnum(root.attrib, "height", 0.0)
    vb = root.attrib.get("viewBox")
    if vb:
        nums = [float(v) for v in re.findall(r"[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?", vb)]
        if len(nums) == 4:
            w, h = nums[2], nums[3]
            # viewBox min-x/min-y offset
            if nums[0] != 0.0 or nums[1] != 0.0:
                root_m = (-1.0, 0.0, 0.0, -1.0, -nums[0], -nums[1])
            else:
                root_m = IDENTITY
        else:
            root_m = IDENTITY
    else:
        root_m = IDENTITY
    if w <= 0 or h <= 0:
        raise ValueError("SVG missing positive width/height or viewBox: " + src)
    lines = ["canvas %d %d" % (int(round(w)), int(round(h)))]
    for child in list(root):
        walk(child, root_m, lines)
    return "\n".join(lines) + "\n"


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("input", nargs="?", help="input .svg (single mode)")
    ap.add_argument("-o", "--output", help="output .nxv (single mode)")
    ap.add_argument("--batch", nargs=2, metavar=("SRC_DIR", "OUT_DIR"),
                    help="convert every *.svg in SRC_DIR to OUT_DIR/*.nxv + manifest.txt")
    args = ap.parse_args(argv)
    if args.batch:
        src_dir, out_dir = args.batch
        os.makedirs(out_dir, exist_ok=True)
        names = sorted(f[:-4] for f in os.listdir(src_dir) if f.endswith(".svg"))
        if not names:
            raise SystemExit("no .svg in " + src_dir)
        manifest = []
        for idx, name in enumerate(names):
            text = convert_file(os.path.join(src_dir, name + ".svg"))
            with open(os.path.join(out_dir, name + ".nxv"), "w", encoding="utf-8") as fh:
                fh.write(text)
            manifest.append("%d %s" % (idx, name))
            print("%2d %-12s %d shapes" % (idx, name, len(text.splitlines()) - 1))
        with open(os.path.join(out_dir, "manifest.txt"), "w", encoding="utf-8") as fh:
            fh.write("\n".join(manifest) + "\n")
        return 0
    if not args.input:
        ap.error("provide input.svg or --batch")
    text = convert_file(args.input)
    if args.output:
        with open(args.output, "w", encoding="utf-8") as fh:
            fh.write(text)
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
