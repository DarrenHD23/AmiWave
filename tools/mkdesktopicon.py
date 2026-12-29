#!/usr/bin/env python3
"""AmiWave's icon for the desktop and phone builds (the Workbench icon's
look): LED spectrum on a dark rounded square. Writes amiwave.png (1024),
amiwave.ico and amiwave.icns into the folder given."""
import sys, os, math
from PIL import Image, ImageDraw, ImageFilter

def icon(S=1024, rounded=True):
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    bg = Image.new('RGBA', (S, S))
    px = bg.load()
    for y in range(S):
        t = y / (S - 1)
        c = (int(28 + 22 * t), int(26 + 6 * t), int(64 - 14 * t), 255)
        for x in range(S):
            px[x, y] = c
    mask = Image.new('L', (S, S), 0)
    m = int(S * 0.06) if rounded else 0
    ImageDraw.Draw(mask).rounded_rectangle((m, m, S - 1 - m, S - 1 - m), radius=int(S * 0.2) if rounded else 0, fill=255)
    im.paste(bg, (0, 0), mask)
    d = ImageDraw.Draw(im)
    cols, rows = 9, 9
    x0, x1, y0, y1 = S * 0.2, S * 0.8, S * 0.22, S * 0.8
    pitch = (x1 - x0) / cols
    cell = pitch * 0.78
    heights = [5, 7, 4, 6, 8, 5, 7, 3, 6]
    grad = [(255, 72, 152), (220, 74, 204), (150, 78, 226), (85, 120, 234), (76, 212, 234)]
    for i in range(cols):
        for r in range(heights[i]):
            t = r / (rows - 1)
            k = t * (len(grad) - 1); a = int(k); b = min(a + 1, len(grad) - 1); f = k - a
            c = tuple(int(grad[a][j] * (1 - f) + grad[b][j] * f) for j in range(3))
            cx = x0 + i * pitch + (pitch - cell) / 2
            cy = y1 - (r + 1) * pitch + (pitch - cell) / 2
            d.rounded_rectangle((cx, cy, cx + cell, cy + cell), radius=cell * 0.22, fill=c + (255,))
    # the peak line
    pts = [(x0 + (i + 0.5) * pitch, y1 - (heights[i] + 0.6) * pitch) for i in range(cols)]
    glow = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(glow).line(pts, fill=(255, 255, 255, 200), width=int(S * 0.03), joint='curve')
    glow = glow.filter(ImageFilter.GaussianBlur(S * 0.012))
    im.alpha_composite(glow)
    ImageDraw.Draw(im).line(pts, fill=(255, 255, 255, 255), width=int(S * 0.014), joint='curve')
    return im

out = sys.argv[1] if len(sys.argv) > 1 else '.'
os.makedirs(out, exist_ok=True)
big = icon()
big.save(os.path.join(out, 'amiwave.png'))
big.save(os.path.join(out, 'amiwave.ico'), sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
big.save(os.path.join(out, 'amiwave.icns'))
full = icon(rounded=False)          # phones round it themselves
full.save(os.path.join(out, 'amiwave-square.png'))
