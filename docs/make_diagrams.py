#!/usr/bin/env python3
"""Draws the documentation's diagrams into docs/images as SVG files.

    docs/make_diagrams.py

Needs only Python 3. The geometry is worked out here as the library does it
(include/sphorex/grid.hpp, ball_layout.hpp): the 48 base triangles of the
octahedron's octants, split by newest vertex bisection, two in each quad, the shells of a
deep ball, whose depth drops by one each time the radius shrinks by √2.
"""

import math
from pathlib import Path

OUT = Path(__file__).resolve().parent / "images"

# Colours: soft fills under dark lines, on white so that they read in dark mode.
INK = "#1f2933"
MUTED = "#52606d"
FILLS = ["#d9e8f5", "#c3d9ee", "#e3ecd9", "#cfe0c3", "#f3e3cf", "#ead2b8"]
QUAD_FILLS = ["#d9e8f5", "#f3e3cf", "#d5e6ca", "#e6d9ee", "#f5d9d9"]
MARK = "#c0392b"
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


def coloured_quads(depth):
    """The quads of a depth, each as its two triangles, and a colour that none
    of its neighbours has."""
    pairs = {}
    for tri, _, _ in base_triangles():
        for sub in bisect(tri, depth):  # the two of a quad share the edge (b, c)
            pairs.setdefault(tuple(round(x, 6) + 0.0 for x in midpoint(sub[1], sub[2])), []).append(sub)
    quads = list(pairs.values())
    around = {}
    for q, two in enumerate(quads):
        for a, b, c in two:
            for end in (b, c):
                around.setdefault(tuple(round(x, 6) + 0.0 for x in midpoint(a, end)), []).append(q)
    beside = [set() for _ in quads]
    for one, other in around.values():
        beside[one].add(other)
        beside[other].add(one)
    colours = [None] * len(quads)
    for q in range(len(quads)):
        taken = {colours[n] for n in beside[q]}
        colours[q] = next(k for k in range(len(QUAD_FILLS)) if k not in taken)
    return list(zip(quads, colours))


def sphere_panel(cx, cy, r, depth, rotate, title, subtitle):
    """One sphere in orthographic projection, its quads of `depth`, with the
    corners where only three meet marked. At 0 and 1 the quads are filled, each
    with the edge its two triangles share."""
    out = [f"<circle cx='{cx}' cy='{cy}' r='{r}' fill='#f7f9fb' stroke='{INK}' stroke-width='1.2'/>"]

    def project(p):
        x, y, z = rotate(p)
        if z < 0:  # behind the limb: onto it, so fills stop there
            k = 1.0 / math.hypot(x, y)
            x, y = x * k, y * k
        return (cx + r * x, cy - r * y)

    fills, shared, edges = [], [], []
    for two, colour in coloured_quads(depth):
        for a, b, c in two:
            edges += [(a, b), (a, c)]
            if depth > 1:
                continue
            ring = arc(a, b, 24)[:-1] + arc(b, c, 24)[:-1] + arc(c, a, 24)[:-1]
            if all(rotate(p)[2] <= 0 for p in ring):
                continue
            points = " ".join(f"{x:.1f},{y:.1f}" for x, y in map(project, ring))
            fill = QUAD_FILLS[colour]
            fills.append(f"<polygon points='{points}' fill='{fill}' stroke='{fill}' stroke-width='0.6'/>")
        if depth <= 1:
            shared.append((two[0][1], two[0][2]))

    def strokes(edges, width, colour, dash=""):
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
        return (f"<g fill='none' stroke='{colour}' stroke-width='{width}' stroke-linecap='round'{dash}>{body}</g>")

    out += fills
    out.append(strokes(shared, 0.7, MUTED, " stroke-dasharray='3 4'"))
    out.append(strokes(edges, 1.6 if depth <= 1 else 0.9 if depth <= 4 else 0.5, INK if depth <= 4 else MUTED))
    for k in range(8):  # the corners of the cube
        corner = norm(tuple(-1.0 if k >> i & 1 else 1.0 for i in range(3)))
        if rotate(corner)[2] > 0:
            x, y = project(corner)
            out.append(f"<circle cx='{x:.1f}' cy='{y:.1f}' r='4' fill='{MARK}' stroke='white' stroke-width='1'/>")
    out.append(f"<text x='{cx}' y='{cy + r + 30}' {FONT} font-size='16' text-anchor='middle' fill='{INK}'>{title}</text>")
    out.append(f"<text x='{cx}' y='{cy + r + 50}' {FONT} font-size='13' text-anchor='middle' fill='{MUTED}'>{subtitle}</text>")
    return "".join(out)


def grid_triangles():
    rotate = view_rotation(28, 35)
    w, h, r = 1200, 340, 125
    panels = [
        (0, "Depth 0", "24 quads: 4 on each face of a cube"),
        (1, "Depth 1", "48 quads: turned by 45°"),
        (4, "Depth 4", "384: depth 0 quartered twice"),
        (7, "Depth 7", "3 072: the climate's mesh"),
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
    for name, svg in [("grid-triangles", grid_triangles()), ("deep-ball", deep_ball()),
                      ("modules", modules())]:
        (OUT / f"{name}.svg").write_text(svg + "\n")
        print(f"{name}.svg")


if __name__ == "__main__":
    main()
