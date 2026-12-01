#!/usr/bin/env python3
"""make-icon.py — writes Power Depot's vector icon (HVIF) as an .rdef resource.

From the beos-app-platforms skill's scripts/make-hvif-icon.py: Haiku has no
host-side HVIF tool, so this encodes the flat icon format directly (Haiku's
src/libs/icon/flat_icon/FlatIconFormat.h). build() is Power Depot's design on a
64x64 grid: two stacked cardboard boxes in BeOS isometric (a depot) with
PowerUp's bold green arrow pointing down into them (install).

    python3 tools/make-icon.py res/icon.rdef [res/icon-preview.svg]

then replace the vector_icon resource at the end of PowerDepot.rdef with the
contents of res/icon.rdef.
"""
import math
import struct
import sys

STYLE_SOLID = 1
STYLE_GRADIENT = 2
GRADIENT_LINEAR = 0
GRADIENT_FLAG_TRANSFORM = 1 << 1
PATH_FLAG_CLOSED = 1 << 1
PATH_FLAG_NO_CURVES = 1 << 3
SHAPE_PATH_SOURCE = 10


def coord(value):
    if value == int(value) and -32 <= value <= 95:
        return bytes([int(value) + 32])
    fixed = int(round((value + 128.0) * 102.0))
    return bytes([0x80 | (fixed >> 8), fixed & 0xff])


def float24(value):
    if value == 0:
        return b"\0\0\0"
    bits = struct.unpack("<I", struct.pack("<f", value))[0]
    sign = bits >> 31
    exponent = ((bits >> 23) & 0xff) - 127 + 32
    mantissa = (bits & 0x7fffff) >> 6
    packed = (sign << 23) | (exponent << 17) | mantissa
    return bytes([packed >> 16, (packed >> 8) & 0xff, packed & 0xff])


def solid(r, g, b, a=255):
    return {"kind": "solid", "color": (r, g, b, a)}


def vertical_gradient(top, bottom, y0, y1):
    """A linear gradient from y0 (colour top) to y1 (colour bottom)."""
    return {"kind": "gradient", "stops": [(0, top), (255, bottom)],
            "y0": y0, "y1": y1}


def encode_style(style):
    if style["kind"] == "solid":
        return bytes([STYLE_SOLID]) + bytes(style["color"])
    # Gradient space runs from -64 to 64 along x; map it onto y0..y1.
    half = (style["y1"] - style["y0"]) / 128.0
    matrix = [0.0, half, -half, 0.0, 32.0, (style["y0"] + style["y1"]) / 2]
    out = bytes([STYLE_GRADIENT, GRADIENT_LINEAR, GRADIENT_FLAG_TRANSFORM,
                 len(style["stops"])])
    for value in matrix:
        out += float24(value)
    for offset, color in style["stops"]:
        out += bytes([offset]) + bytes(color)
    return out


def encode_path(points):
    assert 2 <= len(points) <= 255
    out = bytes([PATH_FLAG_CLOSED | PATH_FLAG_NO_CURVES, len(points)])
    for x, y in points:
        out += coord(round(x, 2)) + coord(round(y, 2))
    return out


def offset(points, d):
    """Grows a closed polygon by d (mitred corners), for outlines."""
    n = len(points)
    area = sum(points[i][0] * points[(i + 1) % n][1]
               - points[(i + 1) % n][0] * points[i][1] for i in range(n))
    sign = 1 if area > 0 else -1
    out = []
    for i in range(n):
        p0, p1, p2 = points[i - 1], points[i], points[(i + 1) % n]
        normals = []
        for a, b in ((p0, p1), (p1, p2)):
            dx, dy = b[0] - a[0], b[1] - a[1]
            length = math.hypot(dx, dy)
            normals.append((sign * dy / length, -sign * dx / length))
        (ax, ay), (bx, by) = normals
        k = d / (1 + ax * bx + ay * by)
        out.append((p1[0] + (ax + bx) * k, p1[1] + (ay + by) * k))
    return out


# BeOS isometric (floor edges at 2:1), seen from the front corner. A box is given
# by its front bottom corner, its half width a (each side) and its height h.
def box(fx, fy, a, h):
    top = {"front": (fx, fy - h), "left": (fx - a, fy - h - a / 2),
           "right": (fx + a, fy - h - a / 2), "back": (fx, fy - h - a)}
    bottom = {"front": (fx, fy), "left": (fx - a, fy - a / 2),
              "right": (fx + a, fy - a / 2)}
    return top, bottom


def box_shapes(fx, fy, a, h, lid):
    t, b = box(fx, fy, a, h)
    outline = [t["left"], t["back"], t["right"], b["right"], b["front"], b["left"]]
    return [
        (0, offset(outline, 1.4)),
        (lid, [t["left"], t["back"], t["right"], t["front"]]),
        (2, [t["left"], t["front"], b["front"], b["left"]]),
        (3, [t["front"], t["right"], b["right"], b["front"]]),
        # tape across the lid and down the front
        (8, [((t["left"][0] + t["front"][0]) / 2 - 1.5, (t["left"][1] + t["front"][1]) / 2 - 0.75),
             ((t["back"][0] + t["right"][0]) / 2 - 1.5, (t["back"][1] + t["right"][1]) / 2 - 0.75),
             ((t["back"][0] + t["right"][0]) / 2 + 1.5, (t["back"][1] + t["right"][1]) / 2 + 0.75),
             ((t["left"][0] + t["front"][0]) / 2 + 1.5, (t["left"][1] + t["front"][1]) / 2 + 0.75)]),
    ]


def arrow(cx, top, bottom, half):
    """A bold arrow pointing down, its tip at bottom."""
    head = bottom - half * 1.1
    stem = half * 0.42
    return [(cx - stem, top), (cx + stem, top), (cx + stem, head), (cx + half, head),
            (cx, bottom), (cx - half, head), (cx - stem, head)]


def build():
    styles = [
        solid(30, 20, 8),                                   # 0 outline
        solid(236, 196, 130),                               # 1 lid
        vertical_gradient((236, 190, 120, 255),
                          (200, 144, 74, 255), 20, 62),     # 2 left (front) face
        vertical_gradient((178, 118, 56, 255),
                          (138, 86, 36, 255), 20, 62),      # 3 right face, darkest
        solid(60, 30, 90, 70),                              # 4 shadow
        solid(10, 40, 6),                                   # 5 arrow outline
        vertical_gradient((168, 240, 84, 255),
                          (44, 158, 44, 255), 0, 30),       # 6 arrow
        solid(250, 214, 150),                               # 7 small lid
        solid(214, 170, 104, 220),                          # 8 tape
    ]
    shapes = []  # (style, points), painted in order
    shapes.append((4, [(56, 47), (62, 50), (62, 54), (32, 63), (30, 62)]))
    shapes += box_shapes(30, 61, 25, 17, 1)                 # the big box
    shapes += box_shapes(25, 41, 13, 11, 7)                 # a small one on it
    a = arrow(46, 1, 27, 10)
    shapes.append((5, offset(a, 1.6)))
    shapes.append((6, a))
    return styles, shapes


def encode(styles, shapes):
    out = b"ncif"
    out += bytes([len(styles)])
    for style in styles:
        out += encode_style(style)
    out += bytes([len(shapes)])
    for _, points in shapes:
        out += encode_path(points)
    out += bytes([len(shapes)])
    for index, (style, _) in enumerate(shapes):
        out += bytes([SHAPE_PATH_SOURCE, style, 1, index, 0])
    return out


def svg(styles, shapes):
    lines = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64" '
             'width="256" height="256">', '<defs>']
    for index, style in enumerate(styles):
        if style["kind"] == "gradient":
            (o0, c0), (o1, c1) = style["stops"]
            lines.append(
                f'<linearGradient id="g{index}" gradientUnits="userSpaceOnUse"'
                f' x1="0" y1="{style["y0"]}" x2="0" y2="{style["y1"]}">'
                f'<stop offset="0" stop-color="rgb{c0[:3]}"/>'
                f'<stop offset="1" stop-color="rgb{c1[:3]}"/>'
                '</linearGradient>')
    lines.append('</defs>')
    for style_index, points in shapes:
        style = styles[style_index]
        if style["kind"] == "gradient":
            fill = f'url(#g{style_index})'
            opacity = 1
        else:
            fill = f'rgb{style["color"][:3]}'
            opacity = style["color"][3] / 255
        path = " ".join(f"{x:.2f},{y:.2f}" for x, y in points)
        lines.append(f'<polygon points="{path}" fill="{fill}" '
                     f'fill-opacity="{opacity:.2f}"/>')
    lines.append('</svg>')
    return "\n".join(lines)


def main():
    styles, shapes = build()
    data = encode(styles, shapes)
    hex_data = data.hex().upper()
    rows = [hex_data[i:i + 64] for i in range(0, len(hex_data), 64)]
    with open(sys.argv[1], "w") as rdef:
        rdef.write("// Generated by tools/make-icon.py; don't edit.\n")
        rdef.write("resource vector_icon {\n")
        for row in rows:
            rdef.write(f'\t$"{row}"\n')
        rdef.write("};\n")
    if len(sys.argv) > 2:
        with open(sys.argv[2], "w") as preview:
            preview.write(svg(styles, shapes))
    print(f"{len(data)} bytes of HVIF")


if __name__ == "__main__":
    main()
