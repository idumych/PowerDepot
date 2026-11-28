#!/usr/bin/env python3
"""make-icon.py — writes PowerUp's vector icon (HVIF) as an .rdef resource.

From the beos-app-platforms skill's scripts/make-hvif-icon.py: Haiku has no
host-side HVIF tool, so this encodes the flat icon format directly (Haiku's
src/libs/icon/flat_icon/FlatIconFormat.h). build() is PowerUp's design on a
64x64 grid: an open cardboard box in BeOS isometric with a bold green arrow
rising out of it ("power up").

    python3 tools/make-icon.py res/icon.rdef [res/icon-preview.svg]

then replace the vector_icon resource at the end of PowerUp.rdef with the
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


# The box, BeOS isometric (floor edges at 2:1), seen from the front corner.
BACK, LEFT, FRONT, RIGHT = (30, 13), (6, 25), (30, 37), (54, 25)
H = 21
LEFT_B, FRONT_B, RIGHT_B = (6, 25 + H), (30, 37 + H), (54, 25 + H)


def arrow():
    cx = 30
    return [(cx, 1.5), (cx + 17, 19), (cx + 7, 19), (cx + 7, 40),
            (cx - 7, 40), (cx - 7, 19), (cx - 17, 19)]


def build():
    styles = [
        solid(30, 20, 8),                                   # 0 outline
        solid(112, 72, 34),                                 # 1 inside of the box
        vertical_gradient((236, 190, 120, 255),
                          (200, 144, 74, 255), 25, 58),     # 2 left (front) face
        vertical_gradient((178, 118, 56, 255),
                          (138, 86, 36, 255), 25, 58),      # 3 right face, darkest
        solid(60, 30, 90, 70),                              # 4 shadow
        solid(10, 40, 6),                                   # 5 arrow outline
        vertical_gradient((168, 240, 84, 255),
                          (44, 158, 44, 255), 2, 40),       # 6 arrow
        solid(255, 236, 196, 200),                          # 7 rim highlight
    ]
    box = [LEFT, BACK, RIGHT, RIGHT_B, FRONT_B, LEFT_B]
    shapes = []  # (style, points), painted in order
    # Shadow falls straight to the right of the box.
    shapes.append((4, [RIGHT, (60, 28), (60, 49), (36, 61), FRONT_B, RIGHT_B]))
    shapes.append((0, offset(box, 1.6)))
    shapes.append((1, [LEFT, BACK, RIGHT, FRONT]))
    # The arrow rises out of the open box; the faces cover its foot.
    shapes.append((5, offset(arrow(), 1.6)))
    shapes.append((6, arrow()))
    shapes.append((0, offset([LEFT, FRONT, RIGHT, RIGHT_B, FRONT_B, LEFT_B],
                             0.8)))
    shapes.append((2, [LEFT, FRONT, FRONT_B, LEFT_B]))
    shapes.append((3, [FRONT, RIGHT, RIGHT_B, FRONT_B]))
    shapes.append((7, [LEFT, FRONT, (30, 38.6), (6, 26.6)]))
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
