#!/usr/bin/env python3
"""Draws the documentation's diagrams into docs/images as SVG files.

    docs/make_diagrams.py

Needs only Python 3. The geometry is worked out here as the library does it
(include/sphorex/grid.hpp, ball_layout.hpp): the 48 base triangles of the
octahedron's octants, split by newest vertex bisection, the shells of a
deep ball, whose depth drops by one each time the radius shrinks by √2, and
the shapes of a cell (cell_shape.hpp), its prism with corners collapsed.
"""

import math
from pathlib import Path

OUT = Path(__file__).resolve().parent / "images"

# Colours: soft fills under dark lines, on white so that they read in dark mode.
INK = "#1f2933"
MUTED = "#52606d"
FILLS = ["#d9e8f5", "#c3d9ee", "#e3ecd9", "#cfe0c3", "#f3e3cf", "#ead2b8"]
FONT = "font-family='Helvetica, Arial, sans-serif'"


# --- vectors -----------------------------------------------------------------

def add(a, b): return (a[0] + b[0], a[1] + b[1], a[2] + b[2])
def scale(a, s): return (a[0] * s, a[1] * s, a[2] * s)
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def norm(a): return scale(a, 1.0 / math.sqrt(dot(a, a)))


def slerp(a, b, t):
    angle = math.acos(max(-1.0, min(1.0, dot(a, b))))
    if angle < 1e-12:
        return a
    s = math.sin(angle)
    return add(scale(a, math.sin((1 - t) * angle) / s), scale(b, math.sin(t * angle) / s))


def midpoint(a, b): return norm(slerp(a, b, 0.5))


# --- the grid ----------------------------------------------------------------

def base_triangles():
    """The 48 base triangles (a, b, c), a at the right angle, with their octant
    and their index t in it, as grid.hpp has them."""
    tris = []
    pairs = [(0, 1), (1, 0), (1, 2), (2, 1), (2, 0), (0, 2)]
    for octant in range(8):
        sign = [-1.0 if octant >> i & 1 else 1.0 for i in range(3)]
        axis = [tuple(sign[i] if j == i else 0.0 for j in range(3)) for i in range(3)]
        centre = norm(tuple(sign))
        for t, (major, middle) in enumerate(pairs):
            v = axis[major]
            m = midpoint(axis[major], axis[middle])
            tris.append(((m, v, centre), octant, t))
    return tris


def bisect(tri, depth):
    """Newest vertex bisection: (a, b, c) splits at the midpoint m of b–c into
    (m, a, b) and (m, c, a)."""
    if depth == 0:
        return [tri]
    a, b, c = tri
    m = midpoint(b, c)
    return bisect((m, a, b), depth - 1) + bisect((m, c, a), depth - 1)


def view_rotation(lat_deg, lon_deg):
    """Rotation to an eye over (lat, lon), with the north up."""
    lat, lon = math.radians(lat_deg), math.radians(lon_deg)
    forward = (math.cos(lat) * math.cos(lon), math.cos(lat) * math.sin(lon), math.sin(lat))
    east = (-math.sin(lon), math.cos(lon), 0.0)
    north = (-math.sin(lat) * math.cos(lon), -math.sin(lat) * math.sin(lon), math.cos(lat))
    return lambda p: (dot(p, east), dot(p, north), dot(p, forward))


def arc(a, b, steps):
    return [norm(slerp(a, b, i / steps)) for i in range(steps + 1)]


def sphere_panel(cx, cy, r, depth, rotate, title, subtitle):
    """One sphere in orthographic projection, its triangles of `depth`."""
    out = [f"<circle cx='{cx}' cy='{cy}' r='{r}' fill='#f7f9fb' stroke='{INK}' stroke-width='1.2'/>"]

    def project(p):
        x, y, z = rotate(p)
        if z < 0:  # behind the limb: onto it, so fills stop there
            k = 1.0 / math.hypot(x, y)
            x, y = x * k, y * k
        return (cx + r * x, cy - r * y)

    # The base triangles filled, and the edges of their bisection drawn over.
    fills, thin, base, octant_lines = [], [], [], []
    for (tri, octant, t) in base_triangles():
        a, b, c = tri
        ring = arc(a, b, 24)[:-1] + arc(b, c, 24)[:-1] + arc(c, a, 24)[:-1]
        if all(rotate(p)[2] <= 0 for p in ring):
            continue
        points = " ".join(f"{x:.1f},{y:.1f}" for x, y in map(project, ring))
        fills.append(f"<polygon points='{points}' fill='{FILLS[(t + octant) % len(FILLS)]}'/>")
        base.append((b, c))
        base.append((a, c))
        octant_lines.append((a, b))  # half an edge of the octant
        if depth > 0:
            for sub in bisect(tri, depth):
                thin.extend([(sub[0], sub[1]), (sub[1], sub[2]), (sub[2], sub[0])])

    def strokes(edges, width, colour):
        lines = []
        for p, q in edges:
            pts = arc(p, q, max(1, round(16 * math.acos(min(1.0, dot(p, q))))))
            seg = []
            for s in pts:
                if rotate(s)[2] > 0:
                    seg.append(project(s))
                else:
                    if len(seg) > 1:
                        lines.append(seg)
                    seg = []
            if len(seg) > 1:
                lines.append(seg)
        body = "".join(
            f"<polyline points='{' '.join(f'{x:.1f},{y:.1f}' for x, y in seg)}'/>" for seg in lines)
        return (f"<g fill='none' stroke='{colour}' stroke-width='{width}' stroke-linecap='round'>{body}</g>")

    out += fills
    out.append(strokes(thin, 0.35, MUTED))
    out.append(strokes(base, 0.9, INK))
    out.append(strokes(octant_lines, 1.8, INK))
    out.append(f"<text x='{cx}' y='{cy + r + 30}' {FONT} font-size='16' text-anchor='middle' fill='{INK}'>{title}</text>")
    out.append(f"<text x='{cx}' y='{cy + r + 50}' {FONT} font-size='13' text-anchor='middle' fill='{MUTED}'>{subtitle}</text>")
    return "".join(out)


def grid_triangles():
    rotate = view_rotation(28, 35)
    w, h, r = 900, 340, 125
    panels = [
        (0, "Depth 0", "48 base triangles, 6 per octant"),
        (2, "Depth 2", "192: each split twice"),
        (6, "Depth 6", "3 072: the climate's mesh"),
    ]
    body = "".join(sphere_panel(150 + 300 * i, 150, r, d, rotate, t, s) for i, (d, t, s) in enumerate(panels))
    return (f"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 {w} {h}' width='{w}' height='{h}'>"
            f"<rect width='{w}' height='{h}' fill='white'/>{body}</svg>")


# --- the deep ball -----------------------------------------------------------

def deep_ball():
    """A quarter of a ball cut through its centre: shells of one thickness,
    and in each the depth whose cells are about as wide as that, dropping
    by one each time the radius shrinks by √2 (in the cut, the cells twice
    as wide each time it halves)."""
    w, h = 900, 520
    ox, oy, R = 60, 470, 430
    shells = 20
    thickness = R / shells
    out = [f"<rect width='{w}' height='{h}' fill='white'/>"]
    # In a cut, a triangle's width halves every second depth: the angular
    # cells of a band are a power of two, the one nearest to square cells.
    for s in range(shells):
        r_in, r_out = s * thickness, (s + 1) * thickness
        r_mid = (r_in + r_out) / 2
        if s == 0:
            n = 1
        else:
            n = 2 ** max(0, round(math.log2((math.pi / 2) * r_mid / thickness)))
        fill = FILLS[int(math.log2(n)) % len(FILLS)]
        for k in range(n):
            a0, a1 = (math.pi / 2) * k / n, (math.pi / 2) * (k + 1) / n
            pts = []
            for j in range(9):
                a = a0 + (a1 - a0) * j / 8
                pts.append((ox + r_out * math.cos(a), oy - r_out * math.sin(a)))
            for j in range(9):
                a = a1 - (a1 - a0) * j / 8
                pts.append((ox + r_in * math.cos(a), oy - r_in * math.sin(a)))
            p = " ".join(f"{x:.2f},{y:.2f}" for x, y in pts)
            out.append(f"<polygon points='{p}' fill='{fill}' stroke='{INK}' stroke-width='0.6' stroke-linejoin='round'/>")
    out.append(f"<text x='{ox + R * 0.72}' y='{oy - R * 0.98}' {FONT} font-size='15' fill='{INK}'>surface: the finest depth</text>")
    out.append(f"<text x='{ox + 8}' y='{oy + 28}' {FONT} font-size='15' fill='{INK}'>centre: the core's pyramids, depth 0</text>")
    tx = ox + R + 40
    lines = [
        ("Shells of one thickness, from the centre to the surface.", INK),
        ("Each band of shells has one depth: its cells are", MUTED),
        ("about as wide as they are thick.", MUTED),
        ("The depth drops by one each time the radius", MUTED),
        ("shrinks by √2: in this cut through the ball, the", MUTED),
        ("cells are twice as wide each time it halves.", MUTED),
        ("", MUTED),
        ("At depth 45 the Earth has cells of 0.9 m and", MUTED),
        ("7.1 million shells; this cut has 20.", MUTED),
    ]
    for i, (text, colour) in enumerate(lines):
        out.append(f"<text x='{tx}' y='{90 + 24 * i}' {FONT} font-size='15' fill='{colour}'>{text}</text>")
    return f"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 {w} {h}' width='{w}' height='{h}'>{''.join(out)}</svg>"


# --- the shapes of cells -----------------------------------------------------

def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def shade(hex_colour, k):
    """A fill darkened to k of itself (k in [0, 1])."""
    rgb = [int(hex_colour[i:i + 2], 16) for i in (1, 3, 5)]
    return "#" + "".join(f"{round(c * k):02x}" for c in rgb)


def cell_panel(cx, cy, size, collapsed, top, title, subtitle):
    """One cell of a shape, as cell_shape.hpp has it: its prism over the
    triangle (a, b, c), with the corners `collapsed` (indices) of its top
    lowered onto its bottom, or of its bottom raised to its top. The prism is
    dashed around what the shape leaves, which is the shape of its rest."""
    corners = [(0.0, 0.0), (1.0, 0.0), (0.5, 0.866)]
    height = 0.8
    bottom = [height if (not top and k in collapsed) else 0.0 for k in range(3)]
    tops = [0.0 if (top and k in collapsed) else height for k in range(3)]
    lo = [(x, y, z) for (x, y), z in zip(corners, bottom)]
    hi = [(x, y, z) for (x, y), z in zip(corners, tops)]

    viewer = norm((0.2, -1.0, 1.15))
    right = norm(cross((0.0, 0.0, 1.0), viewer))
    up = cross(viewer, right)
    light = norm((-0.4, -0.6, 1.0))
    middle = (0.5, 0.289, height / 2)

    def project(p):
        q = sub(p, middle)
        return (cx + size * dot(q, right), cy - size * dot(q, up))

    def polygon(points):  # without corners repeated where an edge collapsed
        out = []
        for p in points:
            if not out or dot(sub(p, out[-1]), sub(p, out[-1])) > 1e-9:
                out.append(p)
        if len(out) > 1 and dot(sub(out[0], out[-1]), sub(out[0], out[-1])) < 1e-9:
            out.pop()
        return out

    def line(p, q, colour, width, dash):
        (x1, y1), (x2, y2) = project(p), project(q)
        return (f"<line x1='{x1:.1f}' y1='{y1:.1f}' x2='{x2:.1f}' y2='{y2:.1f}' stroke='{colour}' "
                f"stroke-width='{width}' stroke-dasharray='{dash}' stroke-linecap='round'/>")

    # The whole prism, faint and dashed: what the shape leaves of it.
    prism_lo = [(x, y, 0.0) for x, y in corners]
    prism_hi = [(x, y, height) for x, y in corners]
    out = [line(p, q, "#a8b2bd", 1, "3 3")
           for k in range(3)
           for p, q in [(prism_lo[k], prism_lo[(k + 1) % 3]), (prism_hi[k], prism_hi[(k + 1) % 3]),
                        (prism_lo[k], prism_hi[k])]]

    # The shape, a convex solid: its edges, dashed where hidden, under its
    # faces that look at the eye, shaded.
    faces = [polygon(lo[::-1]), polygon(hi)]
    for i in range(3):
        j = (i + 1) % 3
        faces.append(polygon([lo[i], lo[j], hi[j], hi[i]]))
    faces = [f for f in faces if len(f) >= 3]
    solid = polygon(lo + hi)
    centre = scale(tuple(map(sum, zip(*solid))), 1.0 / len(solid))
    for face in faces:
        out += [line(face[i], face[(i + 1) % len(face)], INK, 1, "4 3") for i in range(len(face))]
    for face in faces:
        n = cross(sub(face[1], face[0]), sub(face[2], face[0]))
        if dot(n, n) < 1e-12:
            continue
        n = norm(n)
        mid = scale(tuple(map(sum, zip(*face))), 1.0 / len(face))
        if dot(n, sub(mid, centre)) < 0:
            n = scale(n, -1.0)
        if dot(n, viewer) <= 1e-6:
            continue
        base = FILLS[3] if n[2] > 0.3 else FILLS[5] if n[2] < -0.3 else FILLS[1]
        colour = shade(base, 0.8 + 0.2 * max(0.0, dot(n, light)))
        pts = " ".join(f"{x:.1f},{y:.1f}" for x, y in map(project, face))
        out.append(f"<polygon points='{pts}' fill='{colour}' fill-opacity='0.82' stroke='{INK}' stroke-width='1.3' "
                   "stroke-linejoin='round'/>")

    # The corners: a and b at the bottom, in front; c at the top, behind.
    for name, p, (dx, dy) in [("a", prism_lo[0], (-12, 14)), ("b", prism_lo[1], (12, 14)),
                              ("c", prism_hi[2], (0, -9))]:
        x, y = project(p)
        out.append(f"<text x='{x + dx:.1f}' y='{y + dy:.1f}' {FONT} font-size='14' font-style='italic' "
                   f"text-anchor='middle' fill='{MUTED}'>{name}</text>")
    out.append(f"<text x='{cx}' y='{cy + 105}' {FONT} font-size='16' text-anchor='middle' fill='{INK}'>{title}</text>")
    for i, line in enumerate(subtitle):
        out.append(f"<text x='{cx}' y='{cy + 125 + 17 * i}' {FONT} font-size='13' text-anchor='middle' "
                   f"fill='{MUTED}'>{line}</text>")
    return "".join(out)


def cell_shapes():
    """The prism and one shape of each kind; the others are these turned."""
    w, h = 900, 300
    panels = [
        ([], True, "Normal", ["the prism"]),
        ([0], True, "TopA", ["a corner of the top", "lowered: ⅔, rest BottomBC"]),
        ([0, 1], True, "TopAB", ["an edge of the top", "lowered: ⅓, rest BottomC"]),
        ([0], False, "BottomA", ["a corner of the bottom", "raised: ⅔, rest TopBC"]),
        ([0, 1], False, "BottomAB", ["an edge of the bottom", "raised: ⅓, rest TopC"]),
    ]
    body = "".join(cell_panel(90 + 180 * i, 125, 120, c, t, title, s)
                   for i, (c, t, title, s) in enumerate(panels))
    return (f"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 {w} {h}' width='{w}' height='{h}'>"
            f"<rect width='{w}' height='{h}' fill='white'/>{body}</svg>")


# --- the planet's modules ----------------------------------------------------

def modules():
    """The libraries of the planets and what each takes from the others."""
    w, h = 900, 300
    box_w, box_h = 150, 74
    boxes = {
        "terrain": (30, 40, "sphorex::terrain", "plates, relief, sea"),
        "star": (30, 186, "sphorex::star", "orbit, spin, moon"),
        "climate": (225, 113, "sphorex::climate", "seasons, winds, rain"),
        "clouds": (420, 113, "sphorex::clouds", "clouds, and the", "climate under them"),
        "surface": (615, 40, "sphorex::surface", "ice ages, rivers,", "biomes"),
        "procgen": (615, 186, "sphorex::procgen", "the whole planet,", "and the deep one"),
    }
    out = [f"<rect width='{w}' height='{h}' fill='white'/>",
           "<defs><marker id='arrow' viewBox='0 0 10 10' refX='9' refY='5' markerWidth='7' markerHeight='7' "
           f"orient='auto-start-reverse'><path d='M0,0 L10,5 L0,10 z' fill='{MUTED}'/></marker></defs>"]

    def edge(a, b):
        ax, ay = boxes[a][0], boxes[a][1]
        bx, by = boxes[b][0], boxes[b][1]
        x1, y1 = ax + box_w, ay + box_h / 2
        x2, y2 = bx, by + box_h / 2
        if a == "surface":  # down, into procgen
            x1, y1, x2, y2 = ax + box_w / 2, ay + box_h, bx + box_w / 2, by
        mx = (x1 + x2) / 2
        path = f"M{x1},{y1} L{x2 - 2},{y2}" if a == "surface" else f"M{x1},{y1} C{mx},{y1} {mx},{y2} {x2 - 2},{y2}"
        out.append(f"<path d='{path}' fill='none' stroke='{MUTED}' stroke-width='1.6' marker-end='url(#arrow)'/>")

    for a, b in [("terrain", "climate"), ("star", "climate"), ("climate", "clouds"), ("clouds", "surface"),
                 ("surface", "procgen")]:
        edge(a, b)
    for i, (key, (x, y, name, *lines)) in enumerate(boxes.items()):
        fill = FILLS[i % len(FILLS)]
        out.append(f"<rect x='{x}' y='{y}' width='{box_w}' height='{box_h}' rx='8' fill='{fill}' stroke='{INK}' stroke-width='1.2'/>")
        out.append(f"<text x='{x + box_w / 2}' y='{y + 24}' {FONT} font-size='14' font-weight='bold' text-anchor='middle' fill='{INK}'>{name}</text>")
        for j, line in enumerate(lines):
            out.append(f"<text x='{x + box_w / 2}' y='{y + 44 + 17 * j}' {FONT} font-size='13' text-anchor='middle' fill='{MUTED}'>{line}</text>")
    out.append(f"<text x='{w - 30}' y='{h - 14}' {FONT} font-size='12' text-anchor='end' fill='{MUTED}'>"
               "each library builds on those its arrows come from; all of them on the core, sphorex::sphorex</text>")
    return f"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 {w} {h}' width='{w}' height='{h}'>{''.join(out)}</svg>"


def main():
    OUT.mkdir(exist_ok=True)
    for name, svg in [("grid-triangles", grid_triangles()), ("deep-ball", deep_ball()), ("cell-shapes", cell_shapes()),
                      ("modules", modules())]:
        (OUT / f"{name}.svg").write_text(svg + "\n")
        print(f"{name}.svg")


if __name__ == "__main__":
    main()
