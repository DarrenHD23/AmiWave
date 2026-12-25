#!/usr/bin/env python3
"""
AmiWave - full-colour icons

  extras/AmiWave-png.info   PNG icon (MorphOS, AmigaOS 4, AROS): the normal
                            image, an "icOn" chunk (tool, stack size), then
                            the selected image appended as a second PNG
  extras/AmiWave-glow.info  the classic icon with a GlowIcon (OS 3.5+ colour
                            icon, FORM ICON) after it: OS 3.2, Vampire, Emu68

Needs: pip install cairocffi pillow. Run from the repository's top drawer
after tools/makeicon.py (the GlowIcon goes after its classic icon).
"""
import io, math, struct, zlib
import cairocffi as cairo
from PIL import Image

PINK = (1.00, 0.27, 0.62)
VIOLET = (0.55, 0.36, 1.00)
CYAN = (0.25, 0.80, 1.00)
HEIGHTS = [0.42, 0.66, 0.88, 0.74, 0.96, 0.58, 0.80, 0.50, 0.68]


def lerp(a, b, t):
    return tuple(a[i] + (b[i] - a[i]) * t for i in range(3))


def rounded(cr, x, y, w, h, r):
    cr.new_sub_path()
    cr.arc(x + w - r, y + r, r, -math.pi / 2, 0)
    cr.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    cr.arc(x + r, y + h - r, r, math.pi / 2, math.pi)
    cr.arc(x + r, y + r, r, math.pi, 3 * math.pi / 2)
    cr.close_path()


def render(size, selected=False):
    """the icon as an RGBA Pillow image"""
    surf = cairo.ImageSurface(cairo.FORMAT_ARGB32, size, size)
    cr = cairo.Context(surf)
    s = size / 64.0
    cr.scale(s, s)

    # shadow under the tile
    for i in range(4, 0, -1):
        rounded(cr, 4 + i * 0.3, 6 + i * 0.5, 56, 54, 12)
        cr.set_source_rgba(0, 0, 0, 0.07)
        cr.fill()

    # the tile: deep blue to near black, a touch of the app's red on the right
    rounded(cr, 4, 3, 56, 54, 12)
    g = cairo.LinearGradient(4, 3, 60, 57)
    g.add_color_stop_rgb(0.0, 0.10, 0.12, 0.32)
    g.add_color_stop_rgb(0.55, 0.04, 0.03, 0.10)
    g.add_color_stop_rgb(1.0, 0.30, 0.04, 0.10)
    cr.set_source(g)
    cr.fill_preserve()
    cr.set_line_width(1.2)
    cr.set_source_rgba(1, 1, 1, 0.22)
    cr.stroke()

    # equaliser: LED-style segments, pink at the bottom to cyan at the top
    n = len(HEIGHTS)
    x0, x1, y_base, y_top = 10.5, 53.5, 49.0, 12.0
    pitch = (x1 - x0) / n
    bw = pitch * 0.72
    seg = 3.2
    gap = 1.0
    for i, h in enumerate(HEIGHTS):
        bx = x0 + i * pitch + (pitch - bw) / 2
        top = y_base - (y_base - y_top) * h
        y = y_base
        while y - seg >= top - 0.01:
            t = (y_base - y) / (y_base - y_top)
            col = lerp(PINK, VIOLET, t * 2) if t < 0.5 else lerp(VIOLET, CYAN, (t - 0.5) * 2)
            if selected:
                col = tuple(min(1.0, c * 1.15 + 0.12) for c in col)
            rounded(cr, bx, y - seg, bw, seg, 0.8)
            cr.set_source_rgb(*col)
            cr.fill()
            y -= seg + gap
        # the peak cap, a little above
        cr.set_source_rgba(1, 1, 1, 0.95)
        rounded(cr, bx, top - 3.6, bw, 1.6, 0.6)
        cr.fill()

    # a wave across the bars
    cr.set_line_width(1.6)
    cr.set_source_rgba(1, 1, 1, 0.85 if selected else 0.7)
    cr.move_to(8, 31)
    for k in range(0, 49):
        x = 8 + k
        cr.line_to(x, 31 - 6.5 * math.sin(k / 48 * math.pi * 3) * math.sin(k / 48 * math.pi))
    cr.stroke()

    # glossy top half
    rounded(cr, 5, 4, 54, 25, 11)
    gl = cairo.LinearGradient(0, 4, 0, 29)
    gl.add_color_stop_rgba(0, 1, 1, 1, 0.20)
    gl.add_color_stop_rgba(1, 1, 1, 1, 0.0)
    cr.set_source(gl)
    cr.fill()

    if selected:   # a soft glow around the tile
        rounded(cr, 3, 2, 58, 56, 13)
        cr.set_line_width(1.5)
        cr.set_source_rgba(*CYAN, 0.9)
        cr.stroke()

    buf = io.BytesIO()
    surf.write_to_png(buf)
    return Image.open(io.BytesIO(buf.getvalue())).convert("RGBA")


# ---- PNG icon ----

def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)


def png_with_icon(img, extra=b""):
    raw = io.BytesIO()
    img.save(raw, "PNG")
    data = raw.getvalue()
    if not extra:
        return data
    # the icOn chunk goes right after IHDR
    ihdr_end = 8 + 4 + 4 + 13 + 4
    return data[:ihdr_end] + chunk(b"icOn", extra) + data[ihdr_end:]


def icon_attrs():
    # tags as icon.library reads them from a PNG icon
    ATTR_STACKSIZE = 0x80001007
    ATTR_TYPE = 0x8000100D
    ATTR_FRAMELESS = 0x8000100E
    return (struct.pack(">II", ATTR_TYPE, 3) +          # WBTOOL
            struct.pack(">II", ATTR_STACKSIZE, 65536) +
            struct.pack(">II", ATTR_FRAMELESS, 1))


def write_png_icon(path, size=64):
    normal = render(size)
    sel = render(size, True)
    with open(path, "wb") as f:
        f.write(png_with_icon(normal, icon_attrs()))
        f.write(png_with_icon(sel))
    return normal, sel


# ---- GlowIcon (FORM ICON) ----

def iff(kind, data):
    if len(data) & 1:
        data += b"\0"
    return kind + struct.pack(">I", len(data)) + data


def quantize(img):
    """255 colours plus 0 for transparent"""
    a = img.split()[3]
    rgb = Image.new("RGB", img.size, (0, 0, 0))
    rgb.paste(img.convert("RGB"), mask=a)
    q = rgb.quantize(255, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal = q.getpalette()[:255 * 3]
    idx = bytes(0 if a.getpixel((x, y)) < 96 else q.getpixel((x, y)) + 1
                for y in range(img.size[1]) for x in range(img.size[0]))
    pal = bytes(3) + bytes(pal) + bytes(255 * 3 - len(pal))
    return idx, pal


def imag(img):
    idx, pal = quantize(img)
    head = struct.pack(">BBBBBBHH",
                       0,                    # transparent colour
                       255,                  # 256 colours (minus 1)
                       0x03,                 # has transparency, has palette
                       0,                    # image: uncompressed
                       0,                    # palette: uncompressed
                       8,                    # depth
                       len(idx) - 1,
                       len(pal) - 1)
    return iff(b"IMAG", head + idx + pal)


def write_glow(classic_path, out_path, size=48):
    base = open(classic_path, "rb").read()
    face = struct.pack(">BBBBH", size - 1, size - 1, 1, 0x11, 256 * 3 - 1)   # frameless
    form = b"ICON" + iff(b"FACE", face) + imag(render(size)) + imag(render(size, True))
    with open(out_path, "wb") as f:
        f.write(base + b"FORM" + struct.pack(">I", len(form)) + form)


if __name__ == "__main__":
    n, s = write_png_icon("extras/AmiWave-png.info")
    write_glow("extras/AmiWave.info", "extras/AmiWave-glow.info")
    # a preview, for people
    prev = Image.new("RGBA", (64 * 2 + 30 + 48 * 2 + 10, 64), (170, 170, 170, 255))
    prev.alpha_composite(n, (0, 0))
    prev.alpha_composite(s, (74, 0))
    prev.alpha_composite(render(48), (158, 8))
    prev.alpha_composite(render(48, True), (210, 8))
    prev.save("extras/coloricons-preview.png")
