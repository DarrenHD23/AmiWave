#!/usr/bin/env python3
"""
AmiWave - full-colour icons

  extras/AmiWave-png.info   PNG icon (MorphOS, AmigaOS 4, AROS): the normal
                            image, an "icOn" chunk (tool, stack size), then
                            the selected image appended as a second PNG
  extras/AmiWave-glow.info  the classic icon with a GlowIcon (OS 3.5+ colour
                            icon, FORM ICON) after it: OS 3.2, Vampire, Emu68
  extras/drawer-png.info, extras/drawer-glow.info: the same for the drawer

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


def render_drawer(size, selected=False):
    """a drawer: a folder in the app's colours, with the equaliser on it"""
    surf = cairo.ImageSurface(cairo.FORMAT_ARGB32, size, size)
    cr = cairo.Context(surf)
    s = size / 64.0
    cr.scale(s, s)

    # shadow
    for i in range(4, 0, -1):
        rounded(cr, 4 + i * 0.3, 14 + i * 0.5, 56, 44, 6)
        cr.set_source_rgba(0, 0, 0, 0.07)
        cr.fill()

    # back panel with its tab
    cr.new_path()
    cr.move_to(6, 16)
    cr.line_to(6, 11)
    cr.curve_to(6, 9, 7, 8, 9, 8)
    cr.line_to(23, 8)
    cr.curve_to(25, 8, 26, 9, 27, 11)
    cr.line_to(28, 13)
    cr.line_to(55, 13)
    cr.curve_to(57, 13, 58, 14, 58, 16)
    cr.line_to(58, 52)
    cr.line_to(6, 52)
    cr.close_path()
    g = cairo.LinearGradient(0, 8, 0, 52)
    g.add_color_stop_rgb(0, 0.24, 0.20, 0.52)
    g.add_color_stop_rgb(1, 0.10, 0.06, 0.24)
    cr.set_source(g)
    cr.fill_preserve()
    cr.set_line_width(1.0)
    cr.set_source_rgba(1, 1, 1, 0.25)
    cr.stroke()

    # a sheet sticking out (lighter when opened)
    rounded(cr, 10, 15 if not selected else 11, 44, 14, 2)
    cr.set_source_rgba(0.92, 0.94, 1.0, 0.95)
    cr.fill()

    # front panel: slanted back a little when selected (an open drawer)
    off = 4 if selected else 0
    cr.new_path()
    cr.move_to(4 + off, 22)
    cr.line_to(60 - off * 0, 22)
    cr.line_to(58, 55)
    cr.line_to(6, 55)
    cr.close_path()
    g = cairo.LinearGradient(4, 22, 60, 55)
    g.add_color_stop_rgb(0.0, 0.16, 0.20, 0.50)
    g.add_color_stop_rgb(0.6, 0.06, 0.05, 0.16)
    g.add_color_stop_rgb(1.0, 0.36, 0.06, 0.16)
    cr.set_source(g)
    cr.fill_preserve()
    cr.set_line_width(1.1)
    cr.set_source_rgba(1, 1, 1, 0.28)
    cr.stroke()

    # the equaliser on the front
    hs = [0.45, 0.75, 1.0, 0.65, 0.85, 0.55, 0.70]
    n = len(hs)
    x0, x1, yb, yt = 15.0, 49.0, 50.0, 29.0
    pitch = (x1 - x0) / n
    bw = pitch * 0.7
    for i, h in enumerate(hs):
        bx = x0 + i * pitch + (pitch - bw) / 2
        top = yb - (yb - yt) * h
        y = yb
        while y - 2.6 >= top - 0.01:
            t = (yb - y) / (yb - yt)
            col = lerp(PINK, VIOLET, t * 2) if t < 0.5 else lerp(VIOLET, CYAN, (t - 0.5) * 2)
            if selected:
                col = tuple(min(1.0, c * 1.15 + 0.12) for c in col)
            rounded(cr, bx, y - 2.6, bw, 2.6, 0.6)
            cr.set_source_rgb(*col)
            cr.fill()
            y -= 3.4

    # gloss on the front
    cr.new_path()
    cr.move_to(5, 23)
    cr.line_to(59, 23)
    cr.line_to(58.5, 33)
    cr.line_to(5.5, 33)
    cr.close_path()
    gl = cairo.LinearGradient(0, 23, 0, 33)
    gl.add_color_stop_rgba(0, 1, 1, 1, 0.18)
    gl.add_color_stop_rgba(1, 1, 1, 1, 0.0)
    cr.set_source(gl)
    cr.fill()

    buf = io.BytesIO()
    surf.write_to_png(buf)
    return Image.open(io.BytesIO(buf.getvalue())).convert("RGBA")


def render_chip(size, label, selected=False):
    """DSP Monitor / ARM Monitor: a chip on the AmiWave tile, a load gauge under it"""
    surf = cairo.ImageSurface(cairo.FORMAT_ARGB32, size, size)
    cr = cairo.Context(surf)
    s = size / 64.0
    cr.scale(s, s)

    for i in range(4, 0, -1):
        rounded(cr, 4 + i * 0.3, 6 + i * 0.5, 56, 54, 12)
        cr.set_source_rgba(0, 0, 0, 0.07)
        cr.fill()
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

    # pins
    cr.set_source_rgb(0.80, 0.82, 0.86)
    for k in range(5):
        x = 19 + k * 6.5
        cr.rectangle(x, 8, 2.4, 4); cr.rectangle(x, 36, 2.4, 4)
    for k in range(3):
        y = 16 + k * 6.5
        cr.rectangle(11, y, 4, 2.4); cr.rectangle(49, y, 4, 2.4)
    cr.fill()

    # the chip
    rounded(cr, 14, 11, 36, 26, 3)
    g = cairo.LinearGradient(0, 11, 0, 37)
    g.add_color_stop_rgb(0, 0.22, 0.22, 0.26)
    g.add_color_stop_rgb(1, 0.08, 0.08, 0.10)
    cr.set_source(g)
    cr.fill_preserve()
    cr.set_line_width(1.0)
    cr.set_source_rgba(1, 1, 1, 0.35)
    cr.stroke()
    cr.arc(17.5, 14.5, 1.2, 0, 2 * math.pi)        # pin 1 dot
    cr.set_source_rgba(1, 1, 1, 0.5)
    cr.fill()

    # its name
    cr.select_font_face("DejaVu Sans", cairo.FONT_SLANT_NORMAL, cairo.FONT_WEIGHT_BOLD)
    cr.set_font_size(11.5 if len(label) < 4 else 9.5)
    xb, yb, tw, th = cr.text_extents(label)[:4]
    tx = 32 - tw / 2 - xb
    ty = 24 - th / 2 - yb
    tg = cairo.LinearGradient(0, 18, 0, 30)
    tg.add_color_stop_rgb(0, *CYAN)
    tg.add_color_stop_rgb(1, *PINK)
    cr.move_to(tx, ty)
    cr.text_path(label)
    cr.set_source(tg)
    cr.fill()

    # the gauge: segments filled to about 60 %
    n = 10
    for k in range(n):
        x = 11 + k * 4.3
        lit = k < (8 if selected else 6)
        t = k / (n - 1)
        col = lerp(PINK, VIOLET, t * 2) if t < 0.5 else lerp(VIOLET, CYAN, (t - 0.5) * 2)
        rounded(cr, x, 44, 3.4, 7, 0.8)
        if lit:
            cr.set_source_rgb(*col)
        else:
            cr.set_source_rgba(1, 1, 1, 0.12)
        cr.fill()

    rounded(cr, 5, 4, 54, 25, 11)
    gl = cairo.LinearGradient(0, 4, 0, 29)
    gl.add_color_stop_rgba(0, 1, 1, 1, 0.16)
    gl.add_color_stop_rgba(1, 1, 1, 1, 0.0)
    cr.set_source(gl)
    cr.fill()
    if selected:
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


def drawer_attrs():
    ATTR_DRAWERX, ATTR_DRAWERY = 0x80001001, 0x80001002
    ATTR_DRAWERWIDTH, ATTR_DRAWERHEIGHT = 0x80001003, 0x80001004
    ATTR_TYPE, ATTR_FRAMELESS = 0x8000100D, 0x8000100E
    return (struct.pack(">II", ATTR_TYPE, 2) +          # WBDRAWER
            struct.pack(">II", ATTR_DRAWERX, 50) + struct.pack(">II", ATTR_DRAWERY, 30) +
            struct.pack(">II", ATTR_DRAWERWIDTH, 420) + struct.pack(">II", ATTR_DRAWERHEIGHT, 200) +
            struct.pack(">II", ATTR_FRAMELESS, 1))


def write_png_icon(path, size=64, draw=render, attrs=icon_attrs):
    normal = draw(size)
    sel = draw(size, True)
    with open(path, "wb") as f:
        f.write(png_with_icon(normal, attrs()))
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


def write_glow(classic_path, out_path, size=48, draw=render):
    base = open(classic_path, "rb").read()
    face = struct.pack(">BBBBH", size - 1, size - 1, 1, 0x11, 256 * 3 - 1)   # frameless
    form = b"ICON" + iff(b"FACE", face) + imag(draw(size)) + imag(draw(size, True))
    with open(out_path, "wb") as f:
        f.write(base + b"FORM" + struct.pack(">I", len(form)) + form)


def render_fractal(size, selected=False, c=complex(-0.7269, 0.1889), stops=None, scale=3.0):
    """DSP Fractal: a Julia set filling the AmiWave tile"""
    n = size * 3
    stops = stops or ((0.0, (24, 10, 60)), (0.30, (112, 32, 160)), (0.52, (240, 64, 144)), (0.72, (255, 156, 28)), (0.9, (255, 244, 190)), (1.0, (120, 220, 255)))
    im = Image.new("RGB", (n, n))
    a = 0.5
    for y in range(n):
        for x in range(n):
            z = complex((x + 0.5) / n - 0.5, (y + 0.5) / n - 0.5) * scale * complex(math.cos(a), math.sin(a))
            k = 0
            while k < 60 and abs(z) < 8:
                z = z * z + c
                k += 1
            if k == 60:
                im.putpixel((x, y), (10, 4, 20))
                continue
            v = min(1.0, max(0.0, math.log2(1 + max(0, k + 1 - math.log2(math.log2(abs(z))))) / 5.2))
            for (p0, c0), (p1, c1) in zip(stops, stops[1:]):
                if v <= p1:
                    f = (v - p0) / (p1 - p0)
                    im.putpixel((x, y), tuple(int(c0[i] + (c1[i] - c0[i]) * f) for i in range(3)))
                    break
    im = im.resize((size, size), Image.LANCZOS)
    if selected:
        im = im.point(lambda v: min(255, int(v * 1.3) + 24))
    s = size / 64.0
    mask = Image.new("L", (size * 4, size * 4), 0)
    from PIL import ImageDraw
    ImageDraw.Draw(mask).rounded_rectangle([4 * 4 * s, 3 * 4 * s, 60 * 4 * s, 57 * 4 * s], 12 * 4 * s, fill=255)
    out = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    out.paste(im, (0, 0), mask.resize((size, size), Image.LANCZOS))
    return out


def render_galaxy(size, selected=False):
    """DSP Galaxy: a spiral of stars filling the AmiWave tile"""
    import random
    from PIL import ImageChops, ImageDraw, ImageFilter
    n = size * 4
    rnd = random.Random(7)
    im = Image.new("RGB", (n, n), (6, 6, 22))
    dr = ImageDraw.Draw(im)
    tilt, lean = 0.62, -0.45
    for i in range(1500):
        t = rnd.random() ** 0.7
        a = (i & 1) * math.pi + t * 5.2 + rnd.gauss(0, 0.20 + 0.10 * t)
        r = (0.05 + 0.50 * t) * n
        x, y = r * math.cos(a), r * math.sin(a) * tilt
        x, y = n * .5 + x * math.cos(lean) - y * math.sin(lean), n * .47 + x * math.sin(lean) + y * math.cos(lean)
        c = (255, 205, 130) if t < .22 else rnd.choice(((110, 170, 255), (110, 170, 255), (190, 215, 255), (255, 120, 180)))
        q = n / 64 * rnd.choice((.45, .6, .9))
        dr.ellipse([x - q, y - q, x + q, y + q], fill=c)
    glow = im.filter(ImageFilter.GaussianBlur(n / 26))
    im = ImageChops.add(im, glow)
    core = Image.new("RGB", (n, n))
    q = n * .085
    ImageDraw.Draw(core).ellipse([n * .5 - q, n * .47 - q, n * .5 + q, n * .47 + q], fill=(255, 240, 205))
    im = ImageChops.add(im, core.filter(ImageFilter.GaussianBlur(n / 32)))
    im = im.resize((size, size), Image.LANCZOS)
    if selected:
        im = im.point(lambda v: min(255, int(v * 1.3) + 24))
    s = size / 64.0
    mask = Image.new("L", (size * 4, size * 4), 0)
    ImageDraw.Draw(mask).rounded_rectangle([4 * 4 * s, 3 * 4 * s, 60 * 4 * s, 57 * 4 * s], 12 * 4 * s, fill=255)
    out = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    out.paste(im, (0, 0), mask.resize((size, size), Image.LANCZOS))
    return out


def render_load(size, selected=False):
    """ALoadColour: its graph, green to red, filling the AmiWave tile"""
    from PIL import ImageDraw
    n = size * 4
    im = Image.new("RGB", (n, n), (16, 20, 40))
    px = im.load()
    stops = ((48, 208, 64), (255, 224, 32), (255, 144, 16), (255, 40, 32))
    bars = (0.16, 0.24, 0.20, 0.40, 0.62, 0.80, 0.72, 0.88, 0.60, 0.46, 0.30, 0.38)
    x0, x1, y0, y1 = n * 6 // 64, n * 58 // 64, n * 7 // 64, n * 54 // 64
    for y in range(n):
        t = min(1.0, max(0.0, (y1 - y) / (y1 - y0))) * 3
        k = min(2, int(t))
        c = tuple(int(stops[k][i] + (stops[k + 1][i] - stops[k][i]) * (t - k)) for i in range(3))
        line = any(abs(y - (y1 - (y1 - y0) * q / 3)) < n / 128 for q in (1, 2))
        for x in range(n):
            b = (x - x0) * len(bars) / (x1 - x0)
            on = 0 <= b < len(bars) and b % 1 < 0.86 and y <= y1 and (y1 - y) < bars[int(b)] * (y1 - y0)
            if on:
                px[x, y] = c
            elif line:
                px[x, y] = (60, 76, 128)
    im = im.resize((size, size), Image.LANCZOS)
    if selected:
        im = im.point(lambda v: min(255, int(v * 1.3) + 24))
    s = size / 64.0
    mask = Image.new("L", (size * 4, size * 4), 0)
    ImageDraw.Draw(mask).rounded_rectangle([4 * 4 * s, 3 * 4 * s, 60 * 4 * s, 57 * 4 * s], 12 * 4 * s, fill=255)
    out = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    out.paste(im, (0, 0), mask.resize((size, size), Image.LANCZOS))
    return out


if __name__ == "__main__":
    n, s = write_png_icon("extras/AmiWave-png.info")
    write_glow("extras/AmiWave.info", "extras/AmiWave-glow.info")
    dn, ds = write_png_icon("extras/drawer-png.info", draw=render_drawer, attrs=drawer_attrs)
    write_glow("extras/drawer.info", "extras/drawer-glow.info", draw=render_drawer)
    dprev = Image.new("RGBA", (64 * 2 + 10 + 48 * 2 + 10, 64), (170, 170, 170, 255))
    dprev.alpha_composite(dn, (0, 0))
    dprev.alpha_composite(ds, (74, 0))
    dprev.alpha_composite(render_drawer(48), (148, 8))
    dprev.alpha_composite(render_drawer(48, True), (200, 8))
    dprev.save("extras/drawericons-preview.png")
    # the monitors ship with the classic builds only: GlowIcons
    for name, label in (("DSPMonitor", "DSP"), ("ARMMonitor", "ARM"), ("PPCMonitor", "PPC"),
                        ("FPGATempMonitor", "FPGA")):
        write_glow("extras/%s.info" % name, "extras/%s-glow.info" % name,
                   draw=lambda sz, sel=False, l=label: render_chip(sz, l, sel))
    write_glow("extras/ALoadColour.info", "extras/ALoadColour-glow.info", draw=render_load)
    write_glow("extras/DSPFractal.info", "extras/DSPFractal-glow.info", draw=render_fractal)
    write_glow("extras/DSPGalaxy.info", "extras/DSPGalaxy-glow.info", draw=render_galaxy)
    write_glow("extras/ARMFractal.info", "extras/ARMFractal-glow.info", draw=lambda sz, sel=False: render_fractal(
        sz, sel, complex(0.285, 0.013), ((0.0, (4, 32, 56)), (0.35, (0, 128, 120)), (0.55, (64, 216, 144)), (0.75, (240, 216, 80)),
                                         (1.0, (255, 250, 220))), 2.9))
    write_glow("extras/PPCFractal.info", "extras/PPCFractal-glow.info", draw=lambda sz, sel=False: render_fractal(
        sz, sel, complex(-0.835, -0.2321), ((0.0, (6, 8, 48)), (0.35, (32, 56, 190)), (0.55, (70, 150, 255)), (0.75, (190, 232, 255)),
                                            (1.0, (255, 255, 255))), 2.9))
    write_glow("extras/Fractal68k.info", "extras/Fractal68k-glow.info", draw=lambda sz, sel=False: render_fractal(
        sz, sel, complex(-0.123, 0.745), ((0.0, (32, 0, 0)), (0.35, (170, 20, 0)), (0.55, (240, 80, 0)), (0.75, (255, 176, 16)),
                                          (1.0, (255, 255, 190))), 2.8))
    mprev = Image.new("RGBA", (64 * 8 + 70, 64), (170, 170, 170, 255))
    for i, (l, sel) in enumerate((("DSP", False), ("DSP", True), ("ARM", False), ("ARM", True), ("PPC", False), ("PPC", True),
                                    ("FPGA", False), ("FPGA", True))):
        mprev.alpha_composite(render_chip(64, l, sel), (i * 74, 0))
    mprev.save("extras/monitoricons-preview.png")
    # a preview, for people
    prev = Image.new("RGBA", (64 * 2 + 30 + 48 * 2 + 10, 64), (170, 170, 170, 255))
    prev.alpha_composite(n, (0, 0))
    prev.alpha_composite(s, (74, 0))
    prev.alpha_composite(render(48), (158, 8))
    prev.alpha_composite(render(48, True), (210, 8))
    prev.save("extras/coloricons-preview.png")
