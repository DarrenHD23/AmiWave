# Writes classic 4-colour Workbench icons for AmiWave (tool + drawer).
# Colours follow the default OS 3.x palette: 0 grey, 1 black, 2 white, 3 blue.
import struct, math

W, H = 56, 30

FONT = { "L": ["100", "100", "100", "100", "111"], "O": ["111", "101", "101", "101", "111"],   # 3x5 letters
    'D': ["110", "101", "101", "101", "110"], 'S': ["011", "100", "010", "001", "110"],
    'P': ["110", "101", "110", "100", "100"], 'A': ["010", "101", "111", "101", "101"],
    'R': ["110", "101", "110", "101", "101"], 'M': ["101", "111", "111", "101", "101"],
    'F': ["111", "100", "110", "100", "100"], 'G': ["011", "100", "101", "101", "011"],
    'C': ["011", "100", "100", "100", "011"],
    '6': ["011", "100", "111", "101", "111"], '8': ["111", "101", "111", "101", "111"],
    'K': ["101", "101", "110", "101", "101"],
}

def chip(label, selected=False):
    """A chip with pins, its name, and a load gauge under it."""
    px = [[0] * W for _ in range(H)]
    x0, x1, y0, y1 = 12, 43, 3, 19
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            px[y][x] = 1
    for x in range(x0 + 2, x1 - 1, 3):          # pins top and bottom
        px[y0 - 1][x] = px[y0 - 2][x] = 2
        px[y1 + 1][x] = px[y1 + 2][x] = 2
    for y in range(y0 + 2, y1 - 1, 3):          # pins left and right
        px[y][x0 - 1] = px[y][x0 - 2] = 2
        px[y][x1 + 1] = px[y][x1 + 2] = 2
    tx = x0 + (x1 - x0 + 1 - (len(label) * 4 - 1)) // 2
    for ch in label:                            # the name, 2x tall
        g = FONT[ch]
        for r in range(5):
            for c in range(3):
                if g[r][c] == "1":
                    for k in range(2):
                        px[y0 + 4 + r * 2 + k - 1][tx + c] = 2
        tx += 4
    # gauge: black frame, blue fill to 60 %
    gy0, gy1, gx0, gx1 = 23, 28, 6, 49
    for x in range(gx0, gx1 + 1):
        px[gy0][x] = px[gy1][x] = 1
    for y in range(gy0, gy1 + 1):
        px[y][gx0] = px[y][gx1] = 1
    for y in range(gy0 + 1, gy1):
        for x in range(gx0 + 1, gx0 + 1 + (gx1 - gx0 - 1) * 6 // 10):
            px[y][x] = 3
    if selected:
        px = [[{0: 0, 1: 3, 2: 2, 3: 1}[c] for c in row] for row in px]
    return px

def picture(selected=False):
    if KIND:
        return chip(KIND, selected)
    px = [[0] * W for _ in range(H)]
    # rounded dark panel
    for y in range(1, H - 1):
        for x in range(1, W - 1):
            cx = min(x - 1, W - 2 - x); cy = min(y - 1, H - 2 - y)
            if cx < 3 and cy < 3 and (3 - cx) ** 2 + (3 - cy) ** 2 > 10:
                continue
            px[y][x] = 1
    # LED bars, 9 columns of 4px cells
    heights = [3, 5, 4, 6, 5, 3, 4, 2, 3]
    peaks = [4, 6, 6, 6, 6, 5, 5, 3, 4]
    for i, h in enumerate(heights):
        x0 = 5 + i * 5
        for r in range(h):
            y0 = H - 5 - r * 3
            col = 3 if r < 3 else 2
            for y in range(y0 - 1, y0 + 1):
                for x in range(x0, x0 + 4):
                    px[y][x] = col
        y0 = H - 5 - peaks[i] * 3
        for x in range(x0, x0 + 4):
            px[y0][x] = 2
    if selected:
        px = [[{0: 0, 1: 3, 2: 2, 3: 1}[c] for c in row] for row in px]
    return px

def image(px, depth=2):
    bpr = ((W + 15) // 16) * 2
    data = b""
    for plane in range(depth):
        for y in range(H):
            row = bytearray(bpr)
            for x in range(W):
                if (px[y][x] >> plane) & 1:
                    row[x // 8] |= 0x80 >> (x % 8)
            data += bytes(row)
    hdr = struct.pack(">hhhhhIBBI", 0, 0, W, H, depth, 1, (1 << depth) - 1, 0, 0)
    return hdr + data

KIND = None

def diskobject(dtype, drawer):
    gadget = struct.pack(">IhhhhHHHIIIiIHI",
                         0, 0, 0, W, H + 1,
                         0x0006,        # GADGIMAGE | GADGHIMAGE
                         0x0003, 0x0001,
                         1, 1,          # GadgetRender, SelectRender
                         0, 0, 0, 0,
                         1)             # UserData: OS 2.x icon revision
    do = struct.pack(">HH", 0xE310, 1) + gadget + struct.pack(">BBIIiiIII",
         dtype, 0,
         0, 0,                          # DefaultTool, ToolTypes
         -0x80000000, -0x80000000,      # NO_ICON_POSITION
         1 if drawer else 0, 0,
         32768 if not drawer else 0)
    assert len(do) == 78
    out = do
    if drawer:
        nw = struct.pack(">hhhhBBIIIIIIIhhHHH",
                         50, 30, 360, 140, 255, 255, 0,
                         0x0000240F,    # standard drawer window flags
                         0, 0, 0, 0, 0, 90, 40, 65535, 65535, 1)
        assert len(nw) == 48
        out += nw + struct.pack(">ii", 0, 0)
    out += image(picture()) + image(picture(True))
    if drawer:
        out += struct.pack(">IH", 0, 0)  # dd_Flags, dd_ViewModes
    return out

open("extras/AmiWave.info", "wb").write(diskobject(3, False))   # WBTOOL
open("extras/drawer.info", "wb").write(diskobject(2, True))     # WBDRAWER
KIND = "DSP"
open("extras/DSPMonitor.info", "wb").write(diskobject(3, False))
open("extras/DSPFractal.info", "wb").write(diskobject(3, False))
open("extras/DSPGalaxy.info", "wb").write(diskobject(3, False))
KIND = "ARM"
open("extras/ARMMonitor.info", "wb").write(diskobject(3, False))
open("extras/ARMFractal.info", "wb").write(diskobject(3, False))
KIND = "68K"
open("extras/Fractal68k.info", "wb").write(diskobject(3, False))
KIND = "PPC"
open("extras/PPCMonitor.info", "wb").write(diskobject(3, False))
open("extras/PPCFractal.info", "wb").write(diskobject(3, False))
KIND = "FPGA"
open("extras/FPGATempMonitor.info", "wb").write(diskobject(3, False))
KIND = "LOAD"
open("extras/ALoadColour.info", "wb").write(diskobject(3, False))
