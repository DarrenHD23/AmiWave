#!/usr/bin/env python3
"""
AmiWave - makes the built-in Winamp 2.x skins (skins/*.wsz).

Every picture is drawn here from shapes and a palette, so the skins are
original work: Modern (brushed silver and steel blue), Classic Amiga
(the Workbench 1.3 colours), Dark, LCD and Neon.

    python3 tools/mkskins.py [outdir] [--png previewdir]

Needs cairocffi, numpy and Pillow.
"""
import io
import math
import os
import random
import sys
import zipfile

import cairocffi as cairo
import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pixfont  # noqa: E402


def hexc(s):
    s = s.lstrip('#')
    return tuple(int(s[i:i + 2], 16) / 255.0 for i in (0, 2, 4))


def mixc(a, b, t):
    return tuple(a[i] + (b[i] - a[i]) * t for i in range(3))


def lighten(c, t):
    return mixc(c, (1, 1, 1), t)


def darken(c, t):
    return mixc(c, (0, 0, 0), t)


# ---------------------------------------------------------------------
# a picture to draw on

class Canvas:
    def __init__(self, w, h, bg=(0, 0, 0)):
        self.w, self.h = w, h
        self.s = cairo.ImageSurface(cairo.FORMAT_ARGB32, w, h)
        self.c = cairo.Context(self.s)
        self.rect(0, 0, w, h, bg)

    # plain shapes, on whole pixels
    def rect(self, x, y, w, h, col, a=1.0):
        c = self.c
        c.set_source_rgba(*col, a)
        c.rectangle(x, y, w, h)
        c.fill()

    def px(self, x, y, col, a=1.0):
        self.rect(x, y, 1, 1, col, a)

    def hline(self, x, y, w, col, a=1.0):
        self.rect(x, y, w, 1, col, a)

    def vline(self, x, y, h, col, a=1.0):
        self.rect(x, y, 1, h, col, a)

    def vgrad(self, x, y, w, h, c0, c1, stops=None):
        g = cairo.LinearGradient(0, y, 0, y + h)
        if stops:
            for t, col in stops:
                g.add_color_stop_rgb(t, *col)
        else:
            g.add_color_stop_rgb(0, *c0)
            g.add_color_stop_rgb(1, *c1)
        self.c.set_source(g)
        self.c.rectangle(x, y, w, h)
        self.c.fill()

    def hgrad(self, x, y, w, h, c0, c1):
        g = cairo.LinearGradient(x, 0, x + w, 0)
        g.add_color_stop_rgb(0, *c0)
        g.add_color_stop_rgb(1, *c1)
        self.c.set_source(g)
        self.c.rectangle(x, y, w, h)
        self.c.fill()

    def bevel(self, x, y, w, h, hl, sh, inset=False, width=1):
        a, b = (sh, hl) if inset else (hl, sh)
        for i in range(width):
            self.hline(x + i, y + i, w - 2 * i, a)
            self.vline(x + i, y + i, h - 2 * i, a)
            self.hline(x + i, y + h - 1 - i, w - 2 * i, b)
            self.vline(x + w - 1 - i, y + i, h - 2 * i, b)

    def frame(self, x, y, w, h, col):
        self.bevel(x, y, w, h, col, col)

    def rrect_path(self, x, y, w, h, r):
        c = self.c
        c.new_sub_path()
        c.arc(x + w - r, y + r, r, -math.pi / 2, 0)
        c.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
        c.arc(x + r, y + h - r, r, math.pi / 2, math.pi)
        c.arc(x + r, y + r, r, math.pi, 3 * math.pi / 2)
        c.close_path()

    def rrect(self, x, y, w, h, r, col, a=1.0):
        self.rrect_path(x, y, w, h, r)
        self.c.set_source_rgba(*col, a)
        self.c.fill()

    def rrect_grad(self, x, y, w, h, r, c0, c1):
        g = cairo.LinearGradient(0, y, 0, y + h)
        g.add_color_stop_rgb(0, *c0)
        g.add_color_stop_rgb(1, *c1)
        self.rrect_path(x, y, w, h, r)
        self.c.set_source(g)
        self.c.fill()

    def rrect_line(self, x, y, w, h, r, col, lw=1.0, a=1.0):
        self.rrect_path(x + lw / 2, y + lw / 2, w - lw, h - lw, r)
        self.c.set_source_rgba(*col, a)
        self.c.set_line_width(lw)
        self.c.stroke()

    def poly(self, pts, col, a=1.0):
        c = self.c
        c.move_to(*pts[0])
        for p in pts[1:]:
            c.line_to(*p)
        c.close_path()
        c.set_source_rgba(*col, a)
        c.fill()

    def line(self, x0, y0, x1, y1, col, lw=1.0, a=1.0):
        c = self.c
        c.move_to(x0, y0)
        c.line_to(x1, y1)
        c.set_line_width(lw)
        c.set_line_cap(cairo.LINE_CAP_ROUND)
        c.set_source_rgba(*col, a)
        c.stroke()

    def text(self, x, y, s, col, a=1.0, scale=1):
        pixfont.draw(lambda px, py: self.rect(px, py, 1, 1, col, a), x, y, s, scale)

    def text_c(self, cx, y, s, col, a=1.0):
        self.text(cx - pixfont.width(s) // 2, y, s, col, a)

    # numpy access, for textures
    def array(self):
        self.s.flush()
        buf = self.s.get_data()
        a = np.frombuffer(buf, np.uint8).reshape(self.h, self.s.get_stride() // 4, 4)[:, :self.w]
        return a

    def paste_array(self, x, y, rgb):
        """rgb: h x w x 3 float 0..1"""
        h, w = rgb.shape[:2]
        a = self.array()
        x0, y0, x1, y1 = max(0, x), max(0, y), min(self.w, x + w), min(self.h, y + h)
        if x1 <= x0 or y1 <= y0:
            return
        sub = np.clip(rgb[y0 - y:y1 - y, x0 - x:x1 - x] * 255 + 0.5, 0, 255).astype(np.uint8)
        a[y0:y1, x0:x1, 2] = sub[..., 0]
        a[y0:y1, x0:x1, 1] = sub[..., 1]
        a[y0:y1, x0:x1, 0] = sub[..., 2]
        a[y0:y1, x0:x1, 3] = 255
        self.s.mark_dirty()

    def copy(self, sx, sy, w, h, dx, dy, src=None):
        src = src or self
        img = src.image().crop((sx, sy, sx + w, sy + h))
        a = np.asarray(img).astype(np.float64) / 255.0
        self.paste_array(dx, dy, a)

    def image(self):
        a = self.array()
        rgb = np.stack([a[..., 2], a[..., 1], a[..., 0]], axis=-1).copy()
        return Image.fromarray(rgb, 'RGB')

    def bmp(self):
        b = io.BytesIO()
        self.image().save(b, 'BMP')
        return b.getvalue()


# ---------------------------------------------------------------------
# the look of a skin: its colours and how its parts are drawn

class Look:
    name = ''
    radius = 0          # corners of the buttons
    brushed = 0.0       # streaks of brushed metal
    glow = False
    ghosts = True       # unlit segments show faintly
    seg_slant = 0.0

    def __init__(self):
        self.rnd = random.Random(1234)

    # --- the body of a window
    def body(self, cv, x, y, w, h):
        cv.vgrad(x, y, w, h, self.body0, self.body1)
        if self.brushed:
            rng = np.random.default_rng(7)
            base = np.asarray(cv.image().crop((x, y, x + w, y + h))).astype(np.float64) / 255.0
            streak = rng.normal(0, 1, (h, 1)) * 0.5 + rng.normal(0, 1, (h, w)) * 0.35
            # a few longer streaks
            k = np.ones(9) / 9.0
            streak = np.apply_along_axis(lambda r: np.convolve(r, k, 'same'), 1, streak)
            base = base + streak[..., None] * self.brushed
            cv.paste_array(x, y, np.clip(base, 0, 1))
        self.body_extra(cv, x, y, w, h)

    def body_extra(self, cv, x, y, w, h):
        pass

    def body_edge(self, cv, x, y, w, h):
        cv.bevel(x, y, w, h, self.hl, self.sh)

    # --- a display window (the LCD)
    def panel(self, cv, x, y, w, h):
        cv.vgrad(x, y, w, h, self.lcd0, self.lcd1)
        cv.bevel(x, y, w, h, self.panel_sh, self.panel_hl)
        if self.glow:
            cv.frame(x, y, w, h, self.edge2)

    # --- a button face
    def button(self, cv, x, y, w, h, pressed=False, lit=False):
        r = self.radius
        top, bot = (self.btn_p0, self.btn_p1) if pressed else (self.btn0, self.btn1)
        if r:
            cv.rrect(x, y, w, h, r, self.btn_edge)
            cv.rrect_grad(x + 1, y + 1, w - 2, h - 2, max(1, r - 1), top, bot)
            if not pressed:
                cv.hline(x + r, y + 1, w - 2 * r, lighten(top, 0.5), 0.8)
        else:
            cv.vgrad(x, y, w, h, top, bot)
            cv.bevel(x, y, w, h, self.btn_hl, self.btn_sh, inset=pressed)

    def slot(self, cv, x, y, w, h):
        cv.rect(x, y, w, h, self.slot0)
        cv.bevel(x, y, w, h, self.sh, self.hl)

    def glyph_col(self, pressed=False, lit=False):
        if lit:
            return self.lit
        return self.glyph_p if pressed else self.glyph

    # --- a lamp in a button (shuffle, repeat, EQ, PL)
    def lamp(self, cv, x, y, on):
        cv.rect(x, y, 4, 4, self.sh)
        cv.rect(x + 1, y + 1, 2, 2, self.lit if on else self.lamp_off)
        if on and self.glow:
            cv.rect(x - 1, y - 1, 6, 6, self.lit, 0.25)

    # --- titles
    def title_bar(self, cv, x, y, w, active, text):
        c0, c1 = (self.title0, self.title1) if active else (self.title_i0, self.title_i1)
        cv.vgrad(x, y, w, 14, c0, c1)
        cv.hline(x, y, w, self.hl if active else self.title_i0)
        cv.hline(x, y + 13, w, self.sh)
        tw = pixfont.width(text)
        tx = x + (w - tw) // 2
        # grooves on either side of the title
        for gx0, gx1 in ((x + 18, tx - 6), (tx + tw + 6, x + w - 40)):
            if gx1 - gx0 > 4:
                for k in (4, 7, 10):
                    cv.hline(gx0, y + k - 1, gx1 - gx0, self.groove_sh if active else self.title_i1)
                    cv.hline(gx0, y + k, gx1 - gx0, self.groove_hl if active else lighten(self.title_i0, 0.2))
        cv.text(tx, y + 5, text, self.title_text if active else self.title_text_i)

    def small_button(self, cv, x, y, kind, pressed=False):
        """the 9x9 buttons of a title bar: o(ptions), _ (minimise), s(hade), x (close)"""
        self.button(cv, x, y, 9, 9, pressed)
        g = self.glyph_col(pressed)
        if kind == 'x':
            cv.line(x + 2.5, y + 2.5, x + 6.5, y + 6.5, g, 1.3)
            cv.line(x + 6.5, y + 2.5, x + 2.5, y + 6.5, g, 1.3)
        elif kind == '_':
            cv.rect(x + 2, y + 6, 5, 1, g)
        elif kind == 's':
            cv.rect(x + 2, y + 2, 5, 1, g)
            cv.rect(x + 2, y + 4, 5, 1, g, 0.6)
        elif kind == 'S':
            cv.rect(x + 2, y + 6, 5, 1, g)
            cv.rect(x + 2, y + 4, 5, 1, g, 0.6)
        elif kind == 'o':
            cv.poly([(x + 2, y + 3), (x + 7, y + 3), (x + 4.5, y + 6.5)], g)

    # --- seven-segment digits for the time
    def digit(self, cv, x, y, d, w=9, h=13):
        segs = {
            '0': 'abcdef', '1': 'bc', '2': 'abged', '3': 'abgcd', '4': 'fgbc', '5': 'afgcd',
            '6': 'afgedc', '7': 'abc', '8': 'abcdefg', '9': 'abcfgd', '-': 'g', ' ': ''}[d]
        t = 1.6        # thickness
        x0, x1 = x + 1.2, x + w - 1.6
        y0, ym, y1 = y + 1.0, y + h / 2.0, y + h - 1.0
        sl = self.seg_slant

        def sx(px, py):
            return px + (y + h / 2.0 - py) * sl

        def seg(p0, p1, horiz):
            (ax, ay), (bx, by) = p0, p1
            g = 0.25
            if horiz:
                pts = [(ax + g, ay), (ax + g + t / 2, ay - t / 2), (bx - g - t / 2, by - t / 2), (bx - g, by),
                       (bx - g - t / 2, by + t / 2), (ax + g + t / 2, ay + t / 2)]
            else:
                pts = [(ax, ay + g), (ax + t / 2, ay + g + t / 2), (bx + t / 2, by - g - t / 2), (bx, by - g),
                       (bx - t / 2, by - g - t / 2), (ax - t / 2, ay + g + t / 2)]
            return [(sx(px, py), py) for px, py in pts]

        S = {
            'a': seg((x0 + t / 2, y0 + t / 2), (x1 - t / 2, y0 + t / 2), True),
            'g': seg((x0 + t / 2, ym), (x1 - t / 2, ym), True),
            'd': seg((x0 + t / 2, y1 - t / 2), (x1 - t / 2, y1 - t / 2), True),
            'f': seg((x0 + t / 2, y0 + t / 2), (x0 + t / 2, ym), False),
            'b': seg((x1 - t / 2, y0 + t / 2), (x1 - t / 2, ym), False),
            'e': seg((x0 + t / 2, ym), (x0 + t / 2, y1 - t / 2), False),
            'c': seg((x1 - t / 2, ym), (x1 - t / 2, y1 - t / 2), False),
        }
        for k, pts in S.items():
            if k in segs:
                if self.glow:
                    c = cv.c
                    c.move_to(*pts[0])
                    for p in pts[1:]:
                        c.line_to(*p)
                    c.close_path()
                    c.set_source_rgba(*self.lcd_fg, 0.35)
                    c.set_line_width(2.0)
                    c.stroke()
                cv.poly(pts, self.lcd_fg)
            elif self.ghosts:
                cv.poly(pts, self.lcd_dim)


# ---------------------------------------------------------------------
# the five skins

class Modern(Look):
    name = 'Modern'
    radius = 3
    brushed = 0.022
    ghosts = False
    seg_slant = 0.08
    body0, body1 = hexc('e9ecf0'), hexc('b7bec8')
    hl, sh = hexc('ffffff'), hexc('6d7784')
    lcd0, lcd1 = hexc('0d2547'), hexc('081a33')
    lcd_fg, lcd_dim = hexc('9fdcff'), hexc('1a3a62')
    panel_hl, panel_sh = hexc('f5f7fa'), hexc('5d6875')
    edge2 = hexc('3a6ea8')
    btn0, btn1 = hexc('fbfcfd'), hexc('c4ccd6')
    btn_p0, btn_p1 = hexc('a9b4c2'), hexc('d5dbe3')
    btn_edge = hexc('7a8594')
    btn_hl, btn_sh = hexc('ffffff'), hexc('7a8594')
    glyph, glyph_p, lit, lamp_off = hexc('2f5e96'), hexc('1c4272'), hexc('49a6ff'), hexc('8d99a8')
    title0, title1 = hexc('f3f5f8'), hexc('cfd6de')
    title_i0, title_i1 = hexc('dfe2e6'), hexc('c9ced4')
    title_text, title_text_i = hexc('2b4c78'), hexc('7d8794')
    groove_hl, groove_sh = hexc('ffffff'), hexc('9aa6b4')
    label = hexc('3b4f6b')
    slot0, slot1 = hexc('5f6b7a'), hexc('a6b0bd')
    fill0, fill1 = hexc('9fd6ff'), hexc('2f6fb5')
    vis_top, vis_mid, vis_bot = hexc('e8f7ff'), hexc('5fb4ff'), hexc('1b4f94')
    peak = hexc('ffffff')
    pl_normal, pl_current, pl_bg, pl_sel = '9FDCFF', 'FFFFFF', '0A1F3D', '2C5D96'

    def body_extra(self, cv, x, y, w, h):
        # a thin steel-blue line under the top edge
        pass


class RoundLook(Look):
    """the shapes of Graphite: one rounded display, round transport
    buttons, pill buttons, blue title bars (the colours here are a light
    version of it)"""
    name = 'Round'
    radius = 5
    brushed = 0.018
    ghosts = True
    seg_slant = 0.06
    body0, body1 = hexc('eef1f5'), hexc('c2c9d3')
    hl, sh = hexc('ffffff'), hexc('5d6a7e')
    lcd0, lcd1 = hexc('d3e0ee'), hexc('d3e0ee')
    lcd_fg, lcd_dim = hexc('132f5c'), hexc('c1d1e3')
    panel_hl, panel_sh = hexc('ffffff'), hexc('46597a')
    edge2 = hexc('46597a')
    btn0, btn1 = hexc('fdfeff'), hexc('c3cbd6')
    btn_p0, btn_p1 = hexc('aab6c6'), hexc('dde3ea')
    btn_edge = hexc('6c7a90')
    btn_hl, btn_sh = hexc('ffffff'), hexc('6c7a90')
    glyph, glyph_p, lit, lamp_off = hexc('1f3d6c'), hexc('0f2850'), hexc('3f86e0'), hexc('9aa6b6')
    title0, title1 = hexc('f7f9fb'), hexc('d2d9e2')
    title_i0, title_i1 = hexc('e6e9ed'), hexc('d3d8de')
    title_text, title_text_i = hexc('1f3d6c'), hexc('808a98')
    groove_hl, groove_sh = hexc('ffffff'), hexc('a3aebd')
    label = hexc('2a4268')
    slot0, slot1 = hexc('56657b'), hexc('98a5b6')
    fill0, fill1 = hexc('8fc0f5'), hexc('2e66b0')
    vis_top, vis_mid, vis_bot = hexc('0f2850'), hexc('2c4c7c'), hexc('5f7fa8')
    peak = hexc('0f2850')
    blue0, blue1 = hexc('6f97cc'), hexc('2f5690')
    pl_normal, pl_current, pl_bg, pl_sel = 'EEF3FA', 'FFFFFF', '5F7FAB', '8EA9CE'
    gloss, rim = 0.45, 0.8
    frame_col = hexc('4a5870')
    btn_dark_edge = hexc('24406a')

    # buttons: pills and rounded boxes with a glossy face
    def button(self, cv, x, y, w, h, pressed=False, lit=False):
        r = min(h / 2.0, 5.0)
        top, bot = (self.btn_p0, self.btn_p1) if pressed else (self.btn0, self.btn1)
        cv.rrect(x, y, w, h, r, self.btn_edge)
        cv.rrect_grad(x + 1, y + 1, w - 2, h - 2, max(1.0, r - 1), top, bot)
        if not pressed:
            cv.rrect(x + 2, y + 1.5, w - 4, (h - 2) / 2.0, max(1.0, r - 2), (1, 1, 1), self.gloss)

    def small_button(self, cv, x, y, kind, pressed=False):
        c0, c1 = (self.blue1, self.blue0) if pressed else (self.blue0, self.blue1)
        cv.rrect(x, y, 9, 9, 2, self.btn_dark_edge)
        cv.rrect_grad(x + 1, y + 1, 7, 7, 1.5, c0, c1)
        g = (1, 1, 1)
        if kind == 'x':
            cv.line(x + 2.8, y + 2.8, x + 6.2, y + 6.2, g, 1.2)
            cv.line(x + 6.2, y + 2.8, x + 2.8, y + 6.2, g, 1.2)
        elif kind == '_':
            cv.rect(x + 2, y + 5, 5, 2, g)
        elif kind in 'sS':
            cv.rect(x + 2, y + 2, 5, 1, g)
            cv.rect(x + 2, y + (6 if kind == 'S' else 4), 5, 1, g)
        elif kind == 'o':
            cv.poly([(x + 2, y + 3), (x + 7, y + 3), (x + 4.5, y + 6.5)], g)

    def round_button(self, cv, x, y, w, h, pressed, kind):
        d = min(w, h) - 1
        cx, cy, r = x + w / 2.0, y + h / 2.0, d / 2.0
        play = kind == 'play'
        c = cv.c
        c.arc(cx, cy, r, 0, 2 * math.pi)
        c.set_source_rgb(*(hexc('2c4a78') if play else self.btn_edge))
        c.fill()
        if play:
            c0, c1 = (self.blue1, self.blue0) if pressed else (self.blue0, self.blue1)
        else:
            c0, c1 = (self.btn_p0, self.btn_p1) if pressed else (self.btn0, self.btn1)
        g = cairo.LinearGradient(0, cy - r, 0, cy + r)
        g.add_color_stop_rgb(0, *c0)
        g.add_color_stop_rgb(1, *c1)
        c.arc(cx, cy, r - 1, 0, 2 * math.pi)
        c.set_source(g)
        c.fill()
        if not pressed:
            c.save()
            c.translate(cx, cy - r * 0.38)
            c.scale(r * 0.72, r * 0.45)
            c.arc(0, 0, 1, 0, 2 * math.pi)
            c.restore()
            c.set_source_rgba(1, 1, 1, 0.45 if play else min(0.7, self.gloss * 1.6))
            c.fill()
        col = (1, 1, 1) if play else (self.glyph_p if pressed else self.glyph)
        s = 0.75
        if kind == 'prev':
            cv.rect(int(cx - 4), int(cy - 3), 1, 6, col)
            tri(cv, cx - 3, cy - 3, 3.5, 6, col, left=True)
            tri(cv, cx + 0.5, cy - 3, 3.5, 6, col, left=True)
        elif kind == 'next':
            tri(cv, cx - 4, cy - 3, 3.5, 6, col)
            tri(cv, cx - 0.5, cy - 3, 3.5, 6, col)
            cv.rect(int(cx + 3), int(cy - 3), 1, 6, col)
        elif kind == 'play':
            tri(cv, cx - 2.2, cy - 3.5, 6, 7, col)
        elif kind == 'pause':
            cv.rect(cx - 3, cy - 3, 2, 6, col)
            cv.rect(cx + 1, cy - 3, 2, 6, col)
        elif kind == 'stop':
            cv.rect(cx - 3, cy - 3, 6, 6, col)
        elif kind == 'eject':
            cv.poly([(cx - 4, cy + 0.5), (cx + 4, cy + 0.5), (cx, cy - 3.5)], col)
            cv.rect(cx - 4, cy + 2, 8, 1.5, col)
        del s

    # the display: one rounded panel round the time, the visualiser and the song info
    def panel(self, cv, x, y, w, h):
        cv.rrect(x, y, w, h, 2.5, self.panel_sh)
        cv.rrect(x + 1, y + 1, w - 2, h - 2, 1.5, self.lcd0)
        cv.hline(x + 2, y + 1, w - 4, (1, 1, 1), 0.5)

    def display_path(self, cv, d):
        """the display's outline: one rounded shape, wide at the top (the
        song's title and its info) and deeper on the left (time and
        visualiser); d insets it"""
        c = cv.c
        x0, y0, x1, yb, xm, ya, r = 10 + d, 21 + d, 271 - d, 56 - d, 106 - d, 64 - d, 6 - d
        c.new_path()
        c.move_to(x0 + r, y0)
        c.line_to(x1 - r, y0)
        c.arc(x1 - r, y0 + r, r, -math.pi / 2, 0)
        c.line_to(x1, yb - r)
        c.arc(x1 - r, yb - r, r, 0, math.pi / 2)
        c.line_to(xm + 3, yb)
        c.arc_negative(xm + 3, yb + 3, 3, -math.pi / 2, math.pi)
        c.line_to(xm, ya - r)
        c.arc(xm - r, ya - r, r, 0, math.pi / 2)
        c.line_to(x0 + r, ya)
        c.arc(x0 + r, ya - r, r, math.pi / 2, math.pi)
        c.line_to(x0, y0 + r)
        c.arc(x0 + r, y0 + r, r, math.pi, 3 * math.pi / 2)
        c.close_path()

    def main_display(self, cv):
        for d, col, a in ((-1, (1, 1, 1), self.rim), (0, self.panel_sh, 1.0), (1, self.lcd0, 1.0)):
            self.display_path(cv, d)
            cv.c.set_source_rgba(*col, a)
            cv.c.fill()
        # a gloss along the top, clear of everything drawn there
        cv.rrect(12, 22, 272 - 12, 3, 1.5, (1, 1, 1), self.gloss * 1.2)
        # the info row: little boxes for the bit rate and the sample rate
        for (x, w) in ((108, 21), (153, 16)):
            cv.rrect(x, 40, w, 10, 1.5, self.lcd_fg, 0.85)
            cv.rect(x + 1, 41, w - 2, 8, self.lcd0)
        cv.text(131, 43, 'kbps', self.lcd_fg)
        cv.text(171, 43, 'khz', self.lcd_fg)
        # the volume groove and the position groove sit on the body

    def slot(self, cv, x, y, w, h):
        cv.rrect(x, y + 1, w, h - 2, 1.5, self.slot0)
        cv.hline(x + 1, y + h - 1, w - 2, (1, 1, 1), 0.7)

    def posbar_bg(self, cv):
        cv.rrect(0, 3, 248, 4, 2, self.slot0)
        cv.hline(2, 7, 244, (1, 1, 1), 0.8)

    def title_bar(self, cv, x, y, w, active, text):
        if 'EQUALIZER' in text or 'PLAYLIST' in text:
            # the equaliser and the playlist: a blue bar, white letters
            c0, c1 = (self.blue0, self.blue1) if active else (hexc('a9b6c8'), hexc('8695ab'))
            cv.vgrad(x, y, w, 14, c0, c1)
            cv.hline(x, y, w, lighten(c0, 0.4))
            cv.hline(x, y + 13, w, hexc('24406a'))
            cv.text_c(x + w // 2, y + 5, text, (1, 1, 1) if active else hexc('e6eaf0'))
            return
        Look.title_bar(self, cv, x, y, w, active, text)

    def body_edge(self, cv, x, y, w, h):
        cv.frame(x, y, w, h, self.frame_col)
        cv.hline(x + 1, y + 1, w - 2, self.hl)
        cv.vline(x + 1, y + 1, h - 2, self.hl)


class Graphite(RoundLook):
    """dark graphite metal with blue light, in the manner of the Winamp 5
    era players (an original design)"""
    name = 'Graphite'
    brushed = 0.012
    ghosts = True
    body0, body1 = hexc('45494f'), hexc('25282c')
    hl, sh = hexc('5d626a'), hexc('0c0d0f')
    lcd0, lcd1 = hexc('0b0e12'), hexc('0b0e12')
    lcd_fg, lcd_dim = hexc('8fc8ff'), hexc('16212d')
    panel_hl, panel_sh = hexc('5d626a'), hexc('050608')
    edge2 = hexc('2c6fc0')
    btn0, btn1 = hexc('575c64'), hexc('2c2f34')
    btn_p0, btn_p1 = hexc('1f2226'), hexc('3a3e44')
    btn_edge = hexc('0f1013')
    btn_hl, btn_sh = hexc('6b7079'), hexc('0f1013')
    glyph, glyph_p, lit, lamp_off = hexc('d9dde3'), hexc('7fbfff'), hexc('3d9bff'), hexc('3a3e44')
    title0, title1 = hexc('3a3e44'), hexc('22252a')
    title_i0, title_i1 = hexc('2c2f34'), hexc('202226')
    title_text, title_text_i = hexc('dfe4ea'), hexc('7b818a')
    groove_hl, groove_sh = hexc('4a4f56'), hexc('141619')
    label = hexc('a9b0ba')
    slot0, slot1 = hexc('0b0c0e'), hexc('2a2d32')
    fill0, fill1 = hexc('7fc0ff'), hexc('1f5fae')
    vis_top, vis_mid, vis_bot = hexc('d8ecff'), hexc('4fa3ff'), hexc('1a4c96')
    peak = hexc('ffffff')
    blue0, blue1 = hexc('3d82d6'), hexc('1c4a8c')
    pl_normal, pl_current, pl_bg, pl_sel = 'B9D7F5', 'FFFFFF', '111418', '23518C'
    gloss, rim = 0.16, 0.18
    btn_dark_edge = hexc('0b1e3a')
    frame_col = hexc('0a0b0d')


class ClassicAmiga(Look):
    name = 'Classic Amiga'
    radius = 0
    seg_slant = 0.0
    ghosts = True
    body0, body1 = hexc('0055aa'), hexc('0055aa')
    hl, sh = hexc('ffffff'), hexc('000022')
    lcd0, lcd1 = hexc('000000'), hexc('000000')
    lcd_fg, lcd_dim = hexc('ff8800'), hexc('2a1600')
    panel_hl, panel_sh = hexc('ffffff'), hexc('000022')
    edge2 = hexc('ff8800')
    btn0, btn1 = hexc('0055aa'), hexc('0055aa')
    btn_p0, btn_p1 = hexc('003f80'), hexc('003f80')
    btn_edge = hexc('000022')
    btn_hl, btn_sh = hexc('ffffff'), hexc('000022')
    glyph, glyph_p, lit, lamp_off = hexc('ffffff'), hexc('ff8800'), hexc('ff8800'), hexc('002b55')
    title0, title1 = hexc('ffffff'), hexc('ffffff')
    title_i0, title_i1 = hexc('0055aa'), hexc('0055aa')
    title_text, title_text_i = hexc('0055aa'), hexc('ffffff')
    groove_hl, groove_sh = hexc('ff8800'), hexc('0055aa')
    label = hexc('ffffff')
    slot0, slot1 = hexc('000022'), hexc('002b55')
    fill0, fill1 = hexc('ffbb55'), hexc('ff8800')
    vis_top, vis_mid, vis_bot = hexc('ffffff'), hexc('ffaa33'), hexc('cc5500')
    peak = hexc('ffffff')
    pl_normal, pl_current, pl_bg, pl_sel = 'FFFFFF', 'FF8800', '0055AA', '000022'

    def title_bar(self, cv, x, y, w, active, text):
        # the Workbench 1.3 look: a white bar, blue text, orange stripes
        Look.title_bar(self, cv, x, y, w, active, text)


class Dark(Look):
    name = 'Dark'
    radius = 2
    seg_slant = 0.06
    ghosts = True
    body0, body1 = hexc('2b2e34'), hexc('1b1d21')
    hl, sh = hexc('454951'), hexc('0b0c0e')
    lcd0, lcd1 = hexc('0d0e11'), hexc('08090b')
    lcd_fg, lcd_dim = hexc('56d6d9'), hexc('16282a')
    panel_hl, panel_sh = hexc('3a3e45'), hexc('050506')
    edge2 = hexc('2c6f72')
    btn0, btn1 = hexc('3a3e45'), hexc('26292e')
    btn_p0, btn_p1 = hexc('1c1e22'), hexc('2a2d33')
    btn_edge = hexc('0e0f11')
    btn_hl, btn_sh = hexc('51565f'), hexc('0e0f11')
    glyph, glyph_p, lit, lamp_off = hexc('d6d9de'), hexc('56d6d9'), hexc('56d6d9'), hexc('31353b')
    title0, title1 = hexc('33373e'), hexc('24272c')
    title_i0, title_i1 = hexc('26282d'), hexc('1d1f23')
    title_text, title_text_i = hexc('e6e8eb'), hexc('6b7079')
    groove_hl, groove_sh = hexc('3f434b'), hexc('121316')
    label = hexc('9aa0a9')
    slot0, slot1 = hexc('0c0d0f'), hexc('1c1e22')
    fill0, fill1 = hexc('7ef0f2'), hexc('1f7f86')
    vis_top, vis_mid, vis_bot = hexc('c9fbfc'), hexc('47c8cf'), hexc('155d74')
    peak = hexc('ffffff')
    pl_normal, pl_current, pl_bg, pl_sel = '9AD9DC', 'FFFFFF', '0D0E11', '23464A'


class LCD(Look):
    name = 'LCD'
    radius = 2
    seg_slant = 0.1
    ghosts = True
    body0, body1 = hexc('d6d2c6'), hexc('aca797')
    hl, sh = hexc('f3f1ea'), hexc('6f6a5d')
    lcd0, lcd1 = hexc('b4c195'), hexc('9fae82')
    lcd_fg, lcd_dim = hexc('1e2a18'), hexc('97a67c')
    panel_hl, panel_sh = hexc('f3f1ea'), hexc('5c5749')
    edge2 = hexc('5c5749')
    btn0, btn1 = hexc('e6e3da'), hexc('bdb8aa')
    btn_p0, btn_p1 = hexc('a6a193'), hexc('cdc9bd')
    btn_edge = hexc('6f6a5d')
    btn_hl, btn_sh = hexc('ffffff'), hexc('6f6a5d')
    glyph, glyph_p, lit, lamp_off = hexc('3b3a33'), hexc('141410'), hexc('e0442a'), hexc('8a8577')
    title0, title1 = hexc('e1ddd2'), hexc('c4bfb1')
    title_i0, title_i1 = hexc('cfcbbf'), hexc('bdb8aa')
    title_text, title_text_i = hexc('35332c'), hexc('8a8577')
    groove_hl, groove_sh = hexc('f7f5ef'), hexc('9a9585')
    label = hexc('46433a')
    slot0, slot1 = hexc('4c4a40'), hexc('8c8778')
    fill0, fill1 = hexc('6f7d55'), hexc('2c3624')
    vis_top, vis_mid, vis_bot = hexc('1e2a18'), hexc('26331e'), hexc('2e3b24')
    peak = hexc('11180e')
    pl_normal, pl_current, pl_bg, pl_sel = '1E2A18', '000000', 'AAB88C', '8C9A6C'


class Neon(Look):
    name = 'Neon'
    radius = 3
    seg_slant = 0.12
    glow = True
    ghosts = True
    body0, body1 = hexc('150a26'), hexc('07040d')
    hl, sh = hexc('3a1f66'), hexc('020104')
    lcd0, lcd1 = hexc('06030c'), hexc('030106')
    lcd_fg, lcd_dim = hexc('2ff3ff'), hexc('0c1d2b')
    panel_hl, panel_sh = hexc('ff2bd6'), hexc('6a1a63')
    edge2 = hexc('8a1f7c')
    btn0, btn1 = hexc('1d0f33'), hexc('0e0719')
    btn_p0, btn_p1 = hexc('3b1a57'), hexc('1f0e33')
    btn_edge = hexc('2ff3ff')
    btn_hl, btn_sh = hexc('2ff3ff'), hexc('0f6f7a')
    glyph, glyph_p, lit, lamp_off = hexc('ff4fe0'), hexc('2ff3ff'), hexc('2ff3ff'), hexc('2a1446')
    title0, title1 = hexc('1d0f33'), hexc('0b0614')
    title_i0, title_i1 = hexc('120a1f'), hexc('0a0612')
    title_text, title_text_i = hexc('ff4fe0'), hexc('5b3a7a')
    groove_hl, groove_sh = hexc('2ff3ff'), hexc('0b0614')
    label = hexc('b07fe0')
    slot0, slot1 = hexc('05020a'), hexc('1a0d2e')
    fill0, fill1 = hexc('ff4fe0'), hexc('2ff3ff')
    vis_top, vis_mid, vis_bot = hexc('ff4fe0'), hexc('9b5cff'), hexc('2ff3ff')
    peak = hexc('ffffff')
    pl_normal, pl_current, pl_bg, pl_sel = '2FF3FF', 'FF4FE0', '06030C', '2A1446'

    def body_extra(self, cv, x, y, w, h):
        # a faint grid, as on a synthwave sunset
        for gy in range(y + 3, y + h, 6):
            cv.hline(x, gy, w, hexc('2a1446'), 0.45)
        for gx in range(x + 3, x + w, 12):
            cv.vline(gx, y, h, hexc('2a1446'), 0.25)

    def body_edge(self, cv, x, y, w, h):
        cv.frame(x, y, w, h, hexc('ff2bd6'))
        cv.frame(x + 1, y + 1, w - 2, h - 2, hexc('5a1450'))


# ---------------------------------------------------------------------
# the glyphs of the transport buttons

def tri(cv, x, y, w, h, col, left=False):
    if left:
        cv.poly([(x + w, y), (x + w, y + h), (x, y + h / 2.0)], col)
    else:
        cv.poly([(x, y), (x, y + h), (x + w, y + h / 2.0)], col)


def transport_glyph(L, cv, kind, x, y, w, h, pressed):
    g = L.glyph_col(pressed)
    cx, cy = x + w / 2.0, y + h / 2.0
    if L.glow:
        cv.rrect(x + 3, y + 3, w - 6, h - 6, 2, g, 0.10)
    if kind == 'prev':
        cv.rect(int(cx - 5), int(cy - 4), 2, 8, g)
        tri(cv, cx - 3, cy - 4, 7, 8, g, left=True)
    elif kind == 'play':
        tri(cv, cx - 3.5, cy - 4.5, 8, 9, g)
    elif kind == 'pause':
        cv.rect(int(cx - 4), int(cy - 4), 3, 9, g)
        cv.rect(int(cx + 1), int(cy - 4), 3, 9, g)
    elif kind == 'stop':
        cv.rect(int(cx - 4), int(cy - 4), 8, 8, g)
    elif kind == 'next':
        tri(cv, cx - 4, cy - 4, 7, 8, g)
        cv.rect(int(cx + 3), int(cy - 4), 2, 8, g)
    elif kind == 'eject':
        cv.poly([(cx - 5, cy + 1), (cx + 5, cy + 1), (cx, cy - 5)], g)
        cv.rect(int(cx - 5), int(cy + 3), 10, 2, g)


# ---------------------------------------------------------------------
# the pictures

def main_bmp(L):
    cv = Canvas(275, 116)
    L.body(cv, 0, 0, 275, 116)
    L.title_bar(cv, 0, 0, 275, True, 'AMIWAVE')
    L.body_edge(cv, 0, 0, 275, 116)
    # the time and visualiser display
    if hasattr(L, 'main_display'):
        L.main_display(cv)
    else:
        L.panel(cv, 10, 22, 93, 40)     # (no clutter bar: the display takes its place)
    for cy in (30, 35):         # the colon of the time
        if L.glow:
            cv.rect(71, cy - 1, 4, 4, L.lcd_fg, 0.3)
        cv.rect(72, cy, 2, 2, L.lcd_fg)
    # the song title display and the info row
    if not hasattr(L, 'main_display'):
        L.panel(cv, 108, 22, 160, 13)
        L.panel(cv, 108, 40, 21, 10)
        cv.text(131, 43, 'kbps', L.label)
        L.panel(cv, 153, 40, 16, 10)
        cv.text(171, 43, 'khz', L.label)
        # behind the sliders and the window buttons
        cv.rect(16, 72, 248, 10, L.slot0)
    # the logo in the corner: three waves
    lx, ly = 253, 91
    for i in range(3):
        cv.c.set_source_rgba(*L.lit, 1.0 - i * 0.25)
        cv.c.set_line_width(1.4)
        cv.c.move_to(lx + 1, ly + 4 + i * 4)
        for k in range(1, 12):
            cv.c.line_to(lx + 1 + k, ly + 4 + i * 4 + math.sin(k * 0.9 + i) * 1.6)
        cv.c.stroke()
    return cv


def titlebar_bmp(L):
    cv = Canvas(344, 87, L.body1)
    for (bx, by, kind, pr) in ((0, 0, 'o', 0), (0, 9, 'o', 1), (9, 0, '_', 0), (9, 9, '_', 1),
                               (18, 0, 'x', 0), (18, 9, 'x', 1), (0, 18, 's', 0), (9, 18, 's', 1),
                               (0, 27, 'S', 0), (9, 27, 'S', 1)):
        L.small_button(cv, bx, by, kind, pr)
    for y0, act in ((0, True), (15, False)):
        L.title_bar(cv, 27, y0, 275, act, 'AMIWAVE')
        L.small_button(cv, 27 + 6, y0 + 3, 'o')
        L.small_button(cv, 27 + 244, y0 + 3, '_')
        L.small_button(cv, 27 + 254, y0 + 3, 's')
        L.small_button(cv, 27 + 264, y0 + 3, 'x')
    # the shaded window and the "easter egg" bars
    for y0, act in ((29, True), (42, False)):
        L.title_bar(cv, 27, y0, 275, act, '')
    for y0, act in ((57, True), (72, False)):
        L.title_bar(cv, 27, y0, 275, act, 'AMIWAVE')
        L.small_button(cv, 27 + 6, y0 + 3, 'o')
        L.small_button(cv, 27 + 244, y0 + 3, '_')
        L.small_button(cv, 27 + 254, y0 + 3, 's')
        L.small_button(cv, 27 + 264, y0 + 3, 'x')
    # the clutter bar: O A I D V, one under the other
    for x0, en in ((304, True), (312, False)):
        cv.vgrad(x0, 0, 8, 43, L.btn0, L.btn1)
        cv.bevel(x0, 0, 8, 43, L.btn_hl, L.btn_sh)
        for i, ch in enumerate('OAIDV'):
            col = L.label if en else mixc(L.label, L.btn1, 0.6)
            pixfont.draw(lambda px, py, c=col: cv.px(px, py, c), x0 + 2, 3 + i * 8, ch)
    # the shade-mode position bar
    cv.rect(0, 36, 17, 7, L.slot0)
    for x0 in (17, 20, 23):
        cv.rect(x0, 36, 3, 7, L.lit)
    return cv


def cbuttons_bmp(L, M):
    cv = Canvas(136, 36, L.body1)
    kinds = [('prev', 0, 23), ('play', 23, 23), ('pause', 46, 23), ('stop', 69, 23), ('next', 92, 22)]
    for pr in (0, 1):
        for kind, x0, w in kinds:
            cv.copy(16 + x0, 88, w, 18, x0, pr * 18, M)
            if hasattr(L, 'round_button'):
                L.round_button(cv, x0, pr * 18, w, 18, pr, kind)
            else:
                L.button(cv, x0, pr * 18, w, 18, pr)
                transport_glyph(L, cv, kind, x0, pr * 18, w, 18, pr)
        cv.copy(136, 89, 22, 16, 114, pr * 16, M)
        if hasattr(L, 'round_button'):
            L.round_button(cv, 114, pr * 16, 22, 16, pr, 'eject')
        else:
            L.button(cv, 114, pr * 16, 22, 16, pr)
            transport_glyph(L, cv, 'eject', 114, pr * 16, 22, 16, pr)
    return cv


def shufrep_bmp(L, M):
    cv = Canvas(92, 85, L.body1)
    for row in range(4):
        on, pr = row >= 2, row % 2 == 1
        y0 = row * 15
        cv.copy(210, 89, 28, 15, 0, y0, M)
        cv.copy(164, 89, 47, 15, 28, y0, M)
        # repeat
        L.button(cv, 0, y0, 28, 15, pr)
        L.lamp(cv, 3, y0 + 5, on)
        g = L.glyph_col(pr)
        cv.c.set_source_rgba(*g, 1)
        cv.c.set_line_width(1.2)
        cv.rrect_path(10.5, y0 + 4.5, 13, 6, 2.5)
        cv.c.stroke()
        tri(cv, 18, y0 + 2.5, 3, 4, g)
        # shuffle
        L.button(cv, 28, y0, 47, 15, pr)
        L.lamp(cv, 31, y0 + 5, on)
        cv.text(37, y0 + 5, 'SHUFFLE', g)
    for col, x0, txt in ((0, 0, 'EQ'), (1, 23, 'PL')):
        for row in range(2):
            for pr in (0, 1):
                bx = x0 + pr * 46
                y0 = 61 + row * 12
                cv.copy(219 + x0, 58, 23, 12, bx, y0, M)
                L.button(cv, bx, y0, 23, 12, pr)
                L.lamp(cv, bx + 3, y0 + 4, row == 1)
                cv.text(bx + 9, y0 + 4, txt, L.glyph_col(pr))
    return cv


def posbar_bmp(L, M):
    cv = Canvas(307, 10, L.body1)
    if hasattr(L, 'posbar_bg'):
        cv.copy(16, 72, 248, 10, 0, 0, M)
        L.posbar_bg(cv)
    else:
        cv.rect(0, 0, 248, 10, L.slot0)
        cv.vgrad(1, 3, 246, 4, L.slot0, L.slot1)
        cv.bevel(0, 2, 248, 6, L.sh, L.hl)
    for i, x0 in enumerate((248, 278)):
        cv.copy(100, 0, 29, 10, x0, 0)
        L.button(cv, x0, 0, 29, 10, i == 1)
        g = L.glyph_col(i == 1)
        for k in (11, 14, 17):
            cv.vline(x0 + k, 3, 4, g)
    return cv


def slider_frames(L, M, w, n=28, balance=False):
    """the 28 backgrounds of the volume or balance slider"""
    cv = Canvas(68, 433, L.body1)
    for i in range(n):
        y0 = i * 15
        x0 = 9 if balance else 0
        sw = 38 if balance else 68
        cv.rect(0, y0, 68, 15, L.body1)
        cv.copy(177 if balance else 107, 57, sw, 13, x0, y0, M)
        L.slot(cv, x0, y0 + 4, sw, 5)
        t = i / (n - 1.0)
        if balance:
            # a bar from the middle, as far as the balance goes
            mid = x0 + sw // 2
            ln = int(round((sw // 2 - 2) * t))
            col = mixc(L.fill0, L.fill1, t)
            if ln:
                cv.rect(mid - ln, y0 + 5, ln, 3, col)
                cv.rect(mid, y0 + 5, ln, 3, col)
            cv.vline(mid, y0 + 3, 7, L.label)
        else:
            ln = int(round((sw - 2) * t))
            if ln:
                cv.hgrad(x0 + 1, y0 + 5, ln, 3, L.fill0, mixc(L.fill0, L.fill1, t))
    # the thumbs: selected at 0, normal at 15
    for x0, pr in ((0, 1), (15, 0)):
        cv.copy(140, 58, 14, 11, x0, 422, M)
        L.button(cv, x0, 422, 14, 11, pr)
        g = L.glyph_col(pr)
        for k in (4, 6, 8):
            cv.vline(x0 + k + 1, 425, 5, g)
    return cv


def monoster_bmp(L, M):
    cv = Canvas(58, 24, L.body1)
    for row, lit in ((0, True), (1, False)):
        y0 = row * 12
        for x0, w, txt in ((0, 29, 'STEREO'), (29, 27, 'MONO')):
            cv.copy(239 if x0 == 0 else 212, 41, w, 12, x0, y0, M)
            col = L.lit if lit else mixc(L.label, L.body1, 0.55)
            if lit and L.glow:
                cv.rrect(x0 + 1, y0 + 2, w - 2, 8, 2, L.lit, 0.15)
            cv.text_c(x0 + w // 2, y0 + 4, txt, col)
    return cv


def playpaus_bmp(L):
    cv = Canvas(42, 9, L.lcd0)
    c = L.lcd_fg
    tri(cv, 2, 1, 6, 7, c)                      # play
    cv.rect(11, 1, 2, 7, c); cv.rect(14, 1, 2, 7, c)    # pause
    cv.rect(20, 2, 5, 5, c)                     # stop
    cv.rect(36, 0, 3, 9, L.lcd0)                # not working
    cv.rect(39, 0, 3, 9, L.lcd0)
    cv.rect(40, 2, 1, 5, L.lit)                 # working
    return cv


def nums_bmp(L):
    cv = Canvas(108, 13, L.lcd0)
    for d in range(10):
        cv.rect(d * 9, 0, 9, 13, L.lcd0)
        L.digit(cv, d * 9, 0, str(d))
    cv.rect(90, 0, 9, 13, L.lcd0)
    L.digit(cv, 90, 0, ' ')
    cv.rect(99, 0, 9, 13, L.lcd0)
    L.digit(cv, 99, 0, '-')
    return cv


def text_bmp(L):
    cv = Canvas(155, 18, L.lcd0)
    row0 = 'abcdefghijklmnopqrstuvwxyz"@'
    row1 = '0123456789~.:()-\'!_+\\/[]^&%,=$#'
    row2 = 'ÅÖÄ?*'
    for r, s in enumerate((row0, row1, row2)):
        for i, ch in enumerate(s):
            if ch == '~':
                # the ellipsis
                for k in (0, 2):
                    cv.px(i * 5 + k, r * 6 + 4, L.lcd_fg)
                continue
            pixfont.draw(lambda px, py: cv.px(px, py, L.lcd_fg), i * 5, r * 6, ch.upper() if ch.isalpha() else ch)
    return cv


def eqmain_bmp(L):
    cv = Canvas(275, 315, L.body1)
    L.body(cv, 0, 0, 275, 116)
    L.title_bar(cv, 0, 0, 275, True, 'AMIWAVE EQUALIZER')
    L.small_button(cv, 254, 3, 's')
    L.small_button(cv, 264, 3, 'x')
    L.body_edge(cv, 0, 0, 275, 116)
    # labels
    cv.text_c(28, 104, 'PRE', L.label)
    for i, lab in enumerate(['60', '170', '310', '600', '1K', '3K', '6K', '12K', '14K', '16K']):
        cx = 78 + 18 * i + 7
        cv.text(cx - pixfont.width(lab) // 2, 104, lab, L.label)
    for y0, lab in ((38, '+12'), (66, '0'), (95, '-12')):
        cv.text(46 + (15 - pixfont.width(lab)) // 2 + 1, y0 + 1, lab, L.label)
        cv.hline(62, y0 + 3, 12, mixc(L.label, L.body1, 0.6))
    # the frame of the graph
    cv.rect(85, 16, 115, 21, L.sh)
    # the title bars
    for y0, act in ((134, True), (149, False)):
        L.title_bar(cv, 0, y0, 275, act, 'AMIWAVE EQUALIZER')
        L.small_button(cv, 254, y0 + 3, 's')
        L.small_button(cv, 264, y0 + 3, 'x')
    L.small_button(cv, 0, 116, 'x')
    L.small_button(cv, 0, 125, 'x', True)
    L.small_button(cv, 254, 152, 'S')
    body = Canvas(275, 116)
    body.copy(0, 0, 275, 116, 0, 0, cv)
    # ON and AUTO: off, on, off pressed, on pressed
    for (x0, txt, on, pr) in ((10, 'ON', 0, 0), (36, 'AUTO', 0, 0), (69, 'ON', 1, 0), (95, 'AUTO', 1, 0),
                              (128, 'ON', 0, 1), (154, 'AUTO', 0, 1), (187, 'ON', 1, 1), (213, 'AUTO', 1, 1)):
        w = 26 if txt == 'ON' else 32
        cv.copy(14 if txt == 'ON' else 40, 18, w, 12, x0, 119, body)
        L.button(cv, x0, 119, w, 12, pr)
        L.lamp(cv, x0 + 3, 123, on)
        cv.text(x0 + 9, 123, txt, L.glyph_col(pr))
    # the slider slots, 28 of them, 14 to a row; frame 0 has the thumb at the top (+12 dB)
    for n in range(28):
        x0, y0 = 13 + (n % 14) * 15, 164 + (n // 14) * 65
        cv.copy(78, 38, 14, 63, x0, y0, body)
        cv.rect(x0 + 5, y0, 4, 63, L.slot0)
        cv.bevel(x0 + 5, y0, 4, 63, L.sh, L.hl)
        t = 1 - n / 27.0                     # 1: +12 dB
        top = int(round(n * 51 / 27.0)) + 5
        if top < 62:
            col = mixc(L.fill1, L.fill0, t)
            cv.vgrad(x0 + 6, y0 + top, 2, 62 - top, col, L.fill1)
    # thumbs
    for y0, pr in ((164, 0), (176, 1)):
        cv.copy(79, 60, 11, 11, 0, y0, body)
        L.button(cv, 0, y0, 11, 11, pr)
        g = L.glyph_col(pr)
        for k in (3, 5, 7):
            cv.hline(2, y0 + k, 7, g)
    # PRESETS
    for y0, pr in ((164, 0), (176, 1)):
        cv.copy(217, 18, 44, 12, 224, y0, body)
        L.button(cv, 224, y0, 44, 12, pr)
        cv.text_c(224 + 22, y0 + 4, 'PRESETS', L.glyph_col(pr))
    # the graph: background, line colours (top to bottom), the preamp line
    L.panel(cv, 0, 294, 113, 19)
    for k in (4, 9, 14):
        cv.hline(1, 294 + k, 111, L.lcd_dim)
    for k in range(19):
        t = abs(k - 9) / 9.0
        cv.px(115, 294 + k, mixc(L.lcd_fg, L.vis_bot if k > 9 else L.vis_top, t * 0.6))
    cv.hline(0, 314, 113, mixc(L.lcd_dim, L.lcd_fg, 0.5))
    return cv


def eq_ex_bmp(L):
    cv = Canvas(275, 82, L.body1)
    for y0, act in ((0, True), (15, False)):
        L.title_bar(cv, 0, y0, 275, act, 'EQUALIZER')
        L.small_button(cv, 254, y0 + 3, 'S')
        L.small_button(cv, 264, y0 + 3, 'x')
    for x0 in (1, 4, 7, 11, 14, 17):
        cv.rect(x0, 30, 3, 7, L.lit)
    L.small_button(cv, 1, 38, 'S')
    L.small_button(cv, 1, 47, 's')
    L.small_button(cv, 11, 38, 'x')
    L.small_button(cv, 11, 47, 'x', True)
    return cv


def pledit_bmp(L):
    cv = Canvas(280, 186, L.body1)

    def top_piece(x0, y0, w, act, title=None, corner=None):
        L.body(cv, x0, y0, w, 20)
        blue = hasattr(L, 'blue0')
        if blue:
            c0, c1 = (L.blue0, L.blue1) if act else (hexc('a9b6c8'), hexc('8695ab'))
        else:
            c0, c1 = (L.title0, L.title1) if act else (L.title_i0, L.title_i1)
        cv.vgrad(x0, y0 + 3, w, 14, c0, c1)
        cv.hline(x0, y0 + 3, w, lighten(c0, 0.4) if blue else (L.hl if act else c0))
        cv.hline(x0, y0 + 16, w, hexc('24406a') if blue else L.sh)
        if title:
            cv.text_c(x0 + w // 2, y0 + 8, title, (1, 1, 1) if blue else (L.title_text if act else L.title_text_i))
        elif blue:
            pass
        else:
            for k in (7, 10, 13):
                cv.hline(x0, y0 + k - 1, w, L.groove_sh if act else c1)
                cv.hline(x0, y0 + k, w, L.groove_hl if act else lighten(c0, 0.2))
        if corner == 'left':
            cv.vline(x0, y0, 20, L.hl)
            cv.hline(x0, y0, w, L.hl)
        if corner == 'right':
            cv.vline(x0 + w - 1, y0, 20, L.sh)
            cv.hline(x0, y0, w, L.hl)
            L.small_button(cv, x0 + 14, y0 + 3, 'x')
            L.small_button(cv, x0 + 4, y0 + 3, 's')

    for y0, act in ((0, True), (21, False)):
        top_piece(0, y0, 25, act, corner='left')
        top_piece(26, y0, 100, act, title='AMIWAVE PLAYLIST')
        top_piece(127, y0, 25, act)
        top_piece(153, y0, 25, act, corner='right')
    # the sides
    L.body(cv, 0, 42, 12, 29)
    cv.vline(0, 42, 29, L.hl)
    cv.vline(11, 42, 29, L.sh)
    L.body(cv, 31, 42, 20, 29)
    cv.vline(31, 42, 29, L.hl)
    cv.vline(50, 42, 29, L.sh)
    cv.rect(31 + 5, 42, 8, 29, L.slot0)          # the scroll bar's groove
    cv.vline(31 + 4, 42, 29, L.sh)
    cv.vline(31 + 13, 42, 29, L.hl)
    # scroll handle, and the 9x9 buttons pressed
    for x0, pr in ((52, 0), (61, 1)):
        L.button(cv, x0, 53, 8, 18, pr)
        for k in (6, 8, 10):
            cv.hline(x0 + 2, 53 + k, 4, L.glyph_col(pr))
    L.small_button(cv, 52, 42, 'x', True)
    L.small_button(cv, 62, 42, 's', True)
    L.small_button(cv, 150, 42, 'S', True)
    # shade backgrounds
    for (x0, y0, w) in ((72, 57, 25), (72, 42, 25), (99, 57, 50), (99, 42, 50)):
        L.title_bar(cv, x0, y0, w, True, '')
    # bottom: left corner with ADD REM SEL MISC, right corner with the times and LIST
    by = 72
    L.body(cv, 0, by, 125, 38)
    cv.vline(0, by, 38, L.hl)
    cv.hline(0, by + 37, 125, L.sh)
    for i, lab in enumerate(('ADD', 'REM', 'SEL', 'MISC')):
        x0 = 14 + 29 * i
        L.button(cv, x0, by + 8, 22, 18)
        cv.text_c(x0 + 11, by + 15, lab, L.glyph)
    L.body(cv, 126, by, 150, 38)
    cv.vline(126 + 149, by, 38, L.sh)
    cv.hline(126, by + 37, 150, L.sh)
    L.panel(cv, 126 + 5, by + 8, 70, 10)          # running time
    L.panel(cv, 126 + 63, by + 21, 34, 10)        # mini time
    # the small transport under the running time
    ax = [3, 10, 18, 28, 37, 45, 54]
    for i, kind in enumerate(('prev', 'play', 'pause', 'stop', 'next', 'eject')):
        x0, x1 = 126 + ax[i], 126 + ax[i + 1]
        g = L.glyph
        cx, cy = (x0 + x1) / 2.0, by + 26.5
        if kind == 'prev':
            cv.rect(int(cx - 3), int(cy - 3), 1, 6, g); tri(cv, cx - 2, cy - 3, 4, 6, g, left=True)
        elif kind == 'play':
            tri(cv, cx - 2, cy - 3, 5, 6, g)
        elif kind == 'pause':
            cv.rect(int(cx - 3), int(cy - 3), 2, 6, g); cv.rect(int(cx + 1), int(cy - 3), 2, 6, g)
        elif kind == 'stop':
            cv.rect(int(cx - 3), int(cy - 3), 6, 6, g)
        elif kind == 'next':
            tri(cv, cx - 2, cy - 3, 4, 6, g); cv.rect(int(cx + 2), int(cy - 3), 1, 6, g)
        elif kind == 'eject':
            cv.poly([(cx - 3, cy + 1), (cx + 3, cy + 1), (cx, cy - 3)], g); cv.rect(int(cx - 3), int(cy + 2), 6, 1, g)
    L.button(cv, 126 + 106, by + 8, 22, 18)
    cv.text_c(126 + 117, by + 11, 'LIST', L.glyph)
    cv.text_c(126 + 117, by + 18, 'OPTS', L.glyph)
    # the size grip
    for k in range(3):
        cv.line(126 + 149 - 3 - k * 3, by + 36, 126 + 149, by + 36 - 3 - k * 3, L.sh, 1)
    # the bottom tile and the "visualiser" piece (for wider playlists)
    L.body(cv, 179, 0, 25, 38)
    cv.hline(179, 37, 25, L.sh)
    L.body(cv, 205, 0, 75, 38)
    L.panel(cv, 205 + 3, 10, 70, 20)
    cv.hline(205, 37, 75, L.sh)
    # the menus' buttons (22x18 each, normal then selected)
    menus = [(0, ('URL', 'DIR', 'FILE')), (54, ('ALL', 'CROP', 'SEL', 'MISC')), (104, ('INV', 'NONE', 'ALL')),
             (154, ('SORT', 'INFO', 'OPTS')), (204, ('NEW', 'SAVE', 'LOAD'))]
    for x0, labs in menus:
        for i, lab in enumerate(labs):
            for pr in (0, 1):
                bx, by2 = x0 + pr * 23, 111 + i * 19
                L.button(cv, bx, by2, 22, 18, pr)
                cv.text_c(bx + 11, by2 + 7, lab[:4], L.glyph_col(pr))
        cv.rect(x0 + 48 if x0 < 250 else 250, 111, 3, 18 * len(labs), L.lit)
    return cv


def viscolor(L):
    rows = [L.lcd0, mixc(L.lcd0, L.lcd_dim, 0.6)]
    for i in range(16):
        t = i / 15.0
        rows.append(mixc(L.vis_top, L.vis_mid, t * 2) if t < 0.5 else mixc(L.vis_mid, L.vis_bot, (t - 0.5) * 2))
    for i in range(5):
        rows.append(mixc(L.vis_top, L.vis_bot, i / 5.0))
    rows.append(L.peak)
    lines = ['%d,%d,%d,' % tuple(int(round(v * 255)) for v in c) for c in rows]
    return ('\r\n'.join(lines) + '\r\n').encode()


def pledit_txt(L):
    return ('[Text]\r\nNormal=#%s\r\nCurrent=#%s\r\nNormalBG=#%s\r\nSelectedBG=#%s\r\nFont=Arial\r\n'
            % (L.pl_normal, L.pl_current, L.pl_bg, L.pl_sel)).encode()


def build(L):
    M = main_bmp(L)
    files = {
        'main.bmp': M, 'titlebar.bmp': titlebar_bmp(L), 'cbuttons.bmp': cbuttons_bmp(L, M),
        'shufrep.bmp': shufrep_bmp(L, M), 'posbar.bmp': posbar_bmp(L, M), 'volume.bmp': slider_frames(L, M, 68),
        'balance.bmp': slider_frames(L, M, 38, balance=True), 'monoster.bmp': monoster_bmp(L, M),
        'playpaus.bmp': playpaus_bmp(L), 'nums_ex.bmp': nums_bmp(L), 'text.bmp': text_bmp(L),
        'eqmain.bmp': eqmain_bmp(L), 'eq_ex.bmp': eq_ex_bmp(L), 'pledit.bmp': pledit_bmp(L),
    }
    out = {k: v.bmp() for k, v in files.items()}
    out['viscolor.txt'] = viscolor(L)
    out['pledit.txt'] = pledit_txt(L)
    out['readme.txt'] = ('%s - a skin for AmiWave (and any Winamp 2.x compatible player).\r\n'
                         'Original artwork, made by tools/mkskins.py.\r\n' % L.name).encode()
    return out, files


def write_wsz(path, files):
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as z:
        for name in sorted(files):
            zi = zipfile.ZipInfo(name, (2026, 12, 26, 12, 0, 0))
            zi.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(zi, files[name])


LOOKS = [Modern, Graphite, ClassicAmiga, Dark, LCD, Neon]


def main():
    outdir = sys.argv[1] if len(sys.argv) > 1 and not sys.argv[1].startswith('--') else 'skins'
    png = None
    if '--png' in sys.argv:
        png = sys.argv[sys.argv.index('--png') + 1]
        os.makedirs(png, exist_ok=True)
    os.makedirs(outdir, exist_ok=True)
    for cls in LOOKS:
        L = cls()
        files, canv = build(L)
        write_wsz(os.path.join(outdir, L.name + '.wsz'), files)
        if png:
            for k, v in canv.items():
                v.image().save(os.path.join(png, '%s_%s.png' % (L.name.replace(' ', '_'), k[:-4])))
        print('made', L.name)


if __name__ == '__main__':
    main()
