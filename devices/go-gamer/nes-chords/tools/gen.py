#!/usr/bin/env python3
"""Generate CHR graphics and lookup tables for the NES chord box.

Usage: gen.py <font8x8_basic.h> <out_dir>

Writes:
  chr.bin  - 8 KB pattern data (both tables the same: font, big letters, keys, garden)
  gen.inc  - ca65 include: tile constants, big-font map, period tables
"""
import re
import sys
from pathlib import Path

font_h, out_dir = Path(sys.argv[1]), Path(sys.argv[2])

# ---------------------------------------------------------------- font
rows = re.findall(r"\{([^}]*)\}", font_h.read_text())
font = []
for r in rows:
    vals = [int(v, 16) for v in re.findall(r"0x[0-9A-Fa-f]+", r)]
    if len(vals) == 8:
        font.append(vals)
assert len(font) >= 128, len(font)


def glyph(ch):
    """8x8 bitmap as list of rows of 0/1, leftmost pixel first."""
    rows8 = font[ord(ch)]
    return [[(b >> x) & 1 for x in range(8)] for b in rows8]


# custom glyphs in unused ASCII slots: '`' -> degree sign, '~' -> o-slash
CUSTOM = {
    "`": ["..##....", ".#..#...", ".#..#...", "..##....",
          "........", "........", "........", "........"],
    "{": ["........", ".######.", ".######.", ".######.",
          ".######.", ".######.", ".######.", "........"],
    "}": ["........", "........", "........", "...##...",
          "...##...", "........", "........", "........"],
    "~": ["........", "......#.", "..####..", ".#..##..",
          ".#.#.#..", ".##..#..", "..####..", ".#......"],
}


def bitmap(ch):
    if ch in CUSTOM:
        return [[1 if c == "#" else 0 for c in row] for row in CUSTOM[ch]]
    return glyph(ch)


def tile(pix):
    """pix: 8x8 values 0..3 -> 16 bytes NES 2bpp."""
    p0, p1 = [], []
    for row in pix:
        a = b = 0
        for x, v in enumerate(row):
            if v & 1:
                a |= 0x80 >> x
            if v & 2:
                b |= 0x80 >> x
        p0.append(a)
        p1.append(b)
    return bytes(p0 + p1)


tiles = []

# tiles 0x00-0x5F: small font, ASCII 0x20-0x7F, colour 1
for c in range(0x20, 0x80):
    tiles.append(tile(bitmap(chr(c))))

# big font: 2x scaled, colour 2, 4 tiles each (TL, TR, BL, BR). Repeated
# quarters share one tile (that frees room for the garden's plants), so each
# quarter has its own map.
BIG_CHARS = " ABCDEFG#bmajdisu4+M7569"
BIG_BASE = len(tiles)
big_maps = [[0] * 96 for _ in range(4)]   # TL, TR, BL, BR (default: blank)
for ch in BIG_CHARS:
    bm = bitmap(ch)
    big = [[bm[y // 2][x // 2] * 2 for x in range(16)] for y in range(16)]
    for q, (ty, tx) in enumerate(((0, 0), (0, 1), (1, 0), (1, 1))):
        t = tile([row[tx * 8:tx * 8 + 8] for row in big[ty * 8:ty * 8 + 8]])
        if t not in tiles[BIG_BASE:] and t != tiles[0]:
            tiles.append(t)
        big_maps[q][ord(ch) - 0x20] = 0 if t == tiles[0] else tiles.index(t, BIG_BASE)

# keyboard tiles. colours: 0 gap, 1 white key, 2 lit, 3 black key


def kb_top(side, b, w, variant_b):
    wc = 2 if w else 1
    bc = {1: 3, 2: 2}.get(b, 0)
    pix = []
    for y in range(8):
        row = []
        for x in range(8):
            if side == 0:  # left half of a white key
                if b:
                    v = bc if x <= 2 else (0 if x == 3 else wc)
                    if variant_b and y == 7 and x <= 3:
                        v = 0
                else:
                    v = 0 if x == 0 else wc
            else:  # right half
                if b:
                    v = wc if x <= 3 else (0 if x == 4 else bc)
                    if variant_b and y == 7 and x >= 4:
                        v = 0
                else:
                    v = wc
            row.append(v)
        pix.append(row)
    return tile(pix)


def kb_bottom(side, w):
    wc = 2 if w else 1
    pix = []
    for y in range(8):
        row = []
        for x in range(8):
            v = wc
            if side == 0 and x == 0:
                v = 0
            if y == 7:
                v = 0
            row.append(v)
        pix.append(row)
    return tile(pix)


KB_TA = len(tiles)
for side in (0, 1):
    for b in (0, 1, 2):
        for w in (0, 1):
            tiles.append(kb_top(side, b, w, False))
KB_TB = len(tiles)
for side in (0, 1):
    for b in (0, 1, 2):
        for w in (0, 1):
            tiles.append(kb_top(side, b, w, True))
KB_BOT = len(tiles)
for side in (0, 1):
    for w in (0, 1):
        tiles.append(kb_bottom(side, w))

# box-drawing tiles for the drum-mode d-pad cross, colour 1:
# horizontal, vertical, top-left, top-right, bottom-left, bottom-right
BOX = len(tiles)
def box(up, down, left, right):
    pix = [[0] * 8 for _ in range(8)]
    for y in range(8):
        for x in range(8):
            mid_y, mid_x = y in (3, 4), x in (3, 4)
            if mid_y and ((left and x <= 4) or (right and x >= 3)):
                pix[y][x] = 1
            if mid_x and ((up and y <= 4) or (down and y >= 3)):
                pix[y][x] = 1
    return tile(pix)
for parts in ((0, 0, 1, 1), (1, 1, 0, 0), (0, 1, 0, 1), (0, 1, 1, 0), (1, 0, 0, 1), (1, 0, 1, 0)):
    tiles.append(box(*parts))

# garden tiles: plants that grow out of the keyboard.
# . background, w white, g stem green, f flower colour
GARDEN = len(tiles)
GARDEN_ART = {
 "STEM":   ["...gg...", "...gg...", "...gg...", "...gg...", "...gg...", "...gg...", "...gg...", "...gg..."],
 "LEAF_L": ["...gg...", "g..gg...", "ggggg...", ".gggg...", "...gg...", "...gg...", "...gg...", "...gg..."],
 "LEAF_R": ["...gg...", "...gg..g", "...ggggg", "...gggg.", "...gg...", "...gg...", "...gg...", "...gg..."],
 "LEAF_B": ["...gg...", "g..gg..g", "gggggggg", ".gggggg.", "...gg...", "...gg...", "...gg...", "...gg..."],
 "TWIG_L": [".f......", "..g.....", "...gg...", "...gg...", "...gg...", "...gg...", "...gg...", "...gg..."],
 "TWIG_R": ["......f.", ".....g..", "...gg...", "...gg...", "...gg...", "...gg...", "...gg...", "...gg..."],
 "SPROUT": ["........", "........", "........", "g......g", "gg....gg", ".gg..gg.", "..gggg..", "...gg..."],
 "BUD":    ["........", "...ff...", "..ffff..", "..ffff..", "...ff...", "..gggg..", "...gg...", "...gg..."],
 "STUB":   ["........", "........", "........", "........", "...gg...", "...gg...", "...gg...", "...gg..."],
 "TULIP":  ["........", ".f.ff.f.", ".ffffff.", ".ffffff.", ".ffffff.", "..ffff..", "...gg...", "...gg..."],
 "DAISY":  ["...ww...", ".w.ww.w.", "..wffw..", "wwffffww", "..wffw..", ".w.gg.w.", "...gg...", "...gg..."],
 "BLOSSOM":["..ffff..", ".ffffff.", "fffwwfff", "fffwwfff", ".ffffff.", "..ffff..", "...gg...", "...gg..."],
 "BERRY":  ["........", ".ff..ff.", "fwf..fwf", ".ff..ff.", "..g..g..", "...gg...", "...gg...", "...gg..."],
 "CELL_ON":  ["........", ".gggggg.", ".gggggg.", ".gggggg.", ".gggggg.", ".gggggg.", ".gggggg.", "........"],
 "CELL_OFF": ["........", "........", "........", "...ww...", "...ww...", "........", "........", "........"],
 "CUR_ON":   ["wwwwwwww", "wggggggw", "wggggggw", "wggggggw", "wggggggw", "wggggggw", "wggggggw", "wwwwwwww"],
 "CUR_OFF":  ["wwwwwwww", "w......w", "w......w", "w..ww..w", "w..ww..w", "w......w", "w......w", "wwwwwwww"],
 "GROUND_T": ["gggggggg", "........", "........", "........", "........", "........", "........", "........"],
}
for name, art in GARDEN_ART.items():
    assert len(art) == 8 and all(len(r) == 8 for r in art), name
    tiles.append(tile([[".wgf".index(c) for c in r] for r in art]))


# garden toy: trees, bushes, grass, mushrooms, flowers, sunflowers.
# . background, b colour 1 (bark / white), g green, d colour 3 (shade,
# berries, apples, caps, petals: the palette picks which)
def mirror(art):
    return [r[::-1] for r in art]
TOY_ART = {
 "TRUNK_L":  ["...bbbbb", "...bb.bb", "...bbbbb", "...b.bbb", "...bbbbb", "...bbb.b", "...bbbbb", "..bbbbbb"],
 "CANOPY":   ["ggggdggg", "gdgggggd", "ggggggdg", "ggdggggg", "gggggdgg", "dggdgggg", "gggggggd", "ggdggggg"],
 "CAN_L":    [".ggggggg", "gggdgggg", "gggggggd", "gdgggggg", "gggggdgg", "gggggggg", ".gggdggg", ".ggggggg"],
 "CAN_TL":   ["........", "....gggg", "..gggggg", ".gggdggg", ".ggggggg", "gggggdgg", "gdgggggg", "gggggggg"],
 "CAN_OTL":  ["........", "........", "........", "......gg", "....gggg", "...ggdgg", "..gggggg", ".ggggggg"],
 "CAN_BL":   ["gggdgggg", ".ggggggg", ".gggggdg", "..gggggg", "...ggggg", ".....ggg", "........", "........"],
 "PINE_T":   ["........", "........", "........", ".......g", "......gg", ".....ggg", "....gggg", "...ggdgg"],
 "PINE_L":   ["......gg", ".....ggg", "....gggd", "...ggggg", "..gdgggg", ".ggggggg", "gggggdgg", "gggggggg"],
 "PINE_W":   ["........", "........", "........", "........", "......gg", "....gggg", "..gggdgg", "gggggggg"],
 "BUSH_L":   ["........", "........", "....gggg", "..ggdggg", ".ggggggd", "gggdgggg", "gggggggg", "ggggdggg"],
 "GRASS":    ["........", "..g....g", "g.g...g.", ".gg..gg.", "..g.g.g.", ".g.gg.g.", "g.gggg..", ".gggggg."],
 "FERN":     ["...g....", "..ggg...", ".g.g.g..", "...g....", "..ggg.g.", ".g.g.g..", "g..gg...", "...g...."],
 "MUSH":     ["........", "........", "..dddd..", ".dbdddd.", "dddddbdd", "...bb...", "...bb...", "..bbbb.."],
 "MUSH2":    ["........", "........", "........", "........", "..ddd...", ".ddbdd..", "...b....", "..bbb..."],
 "MCAP_L":   ["........", "....dddd", "..dddddd", ".ddbdddd", "dddddddb", "dddbdddd", "dddddddd", ".bbbbbbb"],
 "MSTEM_L":  ["......bb", ".....bbb", ".....bbb", ".....bbb", ".....bbb", ".....bbb", "....bbbb", "..bbbbbb"],
 "SUNHEAD":  ["..dddd..", ".dddddd.", "ddbbbbdd", "ddbbbbdd", "ddbbbbdd", "ddbbbbdd", ".dddddd.", "..dddd.."],
}
for n, m in (("TRUNK_L", "TRUNK_R"), ("CAN_L", "CAN_R"), ("CAN_TL", "CAN_TR"), ("CAN_OTL", "CAN_OTR"),
             ("CAN_BL", "CAN_BR"), ("PINE_T", "PINE_TR"), ("PINE_L", "PINE_R"), ("PINE_W", "PINE_WR"),
             ("BUSH_L", "BUSH_R"), ("MCAP_L", "MCAP_R"), ("MSTEM_L", "MSTEM_R")):
    TOY_ART[m] = mirror(TOY_ART[n])
# They go after everything else, in both pattern tables.
TOY = len(tiles)
for name, art in TOY_ART.items():
    assert len(art) == 8 and all(len(r) == 8 for r in art), name
    tiles.append(tile([[".bgd".index(c) for c in r] for r in art]))

assert len(tiles) <= 256, len(tiles)
table0 = list(tiles) + [bytes(16)] * (256 - len(tiles))
table1 = list(table0)
chr_data = b"".join(table0 + table1)
assert len(chr_data) == 0x2000
(out_dir / "chr.bin").write_bytes(chr_data)

# ---------------------------------------------------------------- periods
CPU = 1789773
lo, hi = [], []
for m in range(24, 128):
    f = 440.0 * 2 ** ((m - 69) / 12)
    p = round(CPU / (16 * f)) - 1
    p = max(8, min(2047, p))
    lo.append(p & 0xFF)
    hi.append(p >> 8)


def byterows(vals):
    out = []
    for i in range(0, len(vals), 16):
        out.append("  .byte " + ",".join(f"${v:02X}" for v in vals[i:i + 16]))
    return "\n".join(out)


# crossfade speed: 8.8 fade steps per clock tick for each XFADE length
TF = 12                                          # clock ticks per 16th (chords.s)
XF_BEATS = [0.5, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32]
XF_STEPS = 55
xf_inc = [max(1, round(XF_STEPS * 256 / (b * 4 * TF))) for b in XF_BEATS]
assert max(xf_inc) < 0x8000

inc = f"""; generated by tools/gen.py - do not edit
BIG_BASE = ${BIG_BASE:02X}
KB_TA    = ${KB_TA:02X}
KB_TB    = ${KB_TB:02X}
KB_BOT   = ${KB_BOT:02X}
BOX_H    = ${BOX:02X}
BOX_V    = ${BOX+1:02X}
BOX_TL   = ${BOX+2:02X}
BOX_TR   = ${BOX+3:02X}
BOX_BL   = ${BOX+4:02X}
BOX_BR   = ${BOX+5:02X}

.segment "RODATA"
big_tl:
{byterows(big_maps[0])}
big_tr:
{byterows(big_maps[1])}
big_bl:
{byterows(big_maps[2])}
big_br:
{byterows(big_maps[3])}
; pulse timer periods for MIDI 24..127 (index = note - 24)
per_lo:
{byterows(lo)}
per_hi:
{byterows(hi)}
xf_inc_lo:
{byterows([v & 0xFF for v in xf_inc])}
xf_inc_hi:
{byterows([v >> 8 for v in xf_inc])}
"""
inc += "".join(f"G_{n:8} = ${GARDEN + i:02X}\n" for i, n in enumerate(GARDEN_ART))

# garden toy shapes: (column, rows above the ground, tile), in growing order
def T(n):
    return TOY + list(TOY_ART).index(n) if n in TOY_ART else GARDEN + list(GARDEN_ART).index(n)
def rows(*rs):
    out = []
    for dy, cells in enumerate(rs, 1):
        out += [(c, dy, t) for c, t in cells]
    return out
CAN_ROW = [(0, "CAN_L"), (1, "CANOPY"), (2, "CANOPY"), (3, "CAN_R")]
SHAPES = [  # kind, width in pairs, cells
 (0, 2, rows([(1, "TRUNK_L"), (2, "TRUNK_R")], [(1, "TRUNK_L"), (2, "TRUNK_R")],
             [(0, "CAN_BL"), (1, "CANOPY"), (2, "CANOPY"), (3, "CAN_BR")], CAN_ROW,
             [(1, "CAN_TL"), (2, "CAN_TR")])),
 (0, 2, rows(*[[(1, "TRUNK_L"), (2, "TRUNK_R")]] * 4,
             [(0, "CAN_BL"), (1, "CANOPY"), (2, "CANOPY"), (3, "CAN_BR")], CAN_ROW, CAN_ROW,
             [(0, "CAN_OTL"), (1, "CANOPY"), (2, "CANOPY"), (3, "CAN_OTR")],
             [(1, "CAN_TL"), (2, "CAN_TR")])),
 (0, 2, rows([(1, "TRUNK_L"), (2, "TRUNK_R")],
             [(0, "PINE_W"), (1, "PINE_L"), (2, "PINE_R"), (3, "PINE_WR")],
             [(1, "PINE_L"), (2, "PINE_R")], [(1, "PINE_L"), (2, "PINE_R")],
             [(1, "PINE_T"), (2, "PINE_TR")])),
 (1, 1, rows([(0, "BUSH_L"), (1, "BUSH_R")])),
 (1, 1, rows([(0, "CANOPY"), (1, "CANOPY")], [(0, "BUSH_L"), (1, "BUSH_R")])),
 (1, 2, rows([(0, "BUSH_L"), (1, "CANOPY"), (2, "CANOPY"), (3, "BUSH_R")], [(1, "BUSH_L"), (2, "BUSH_R")])),
 (2, 1, rows([(0, "GRASS"), (1, "FERN")])),
 (2, 1, rows([(0, "FERN"), (1, "GRASS")], [(1, "FERN")])),
 (3, 1, rows([(0, "MUSH"), (1, "MUSH2")])),
 (3, 1, rows([(0, "MSTEM_L"), (1, "MSTEM_R")], [(0, "MCAP_L"), (1, "MCAP_R")])),
 (4, 1, rows([(0, "STEM"), (1, "LEAF_L")], [(0, "LEAF_R"), (1, "DAISY")], [(0, "TULIP")])),
 (4, 1, rows([(0, "LEAF_R"), (1, "STEM")], [(0, "TULIP"), (1, "LEAF_L")], [(1, "STEM")], [(1, "BLOSSOM")])),
 (4, 1, rows([(0, "STEM"), (1, "STEM")], [(0, "DAISY"), (1, "LEAF_R")], [(1, "DAISY")])),
 (5, 1, rows([(0, "STEM"), (1, "LEAF_L")], [(0, "LEAF_R"), (1, "BUD")], [(0, "STEM")], [(0, "LEAF_L")], [(0, "SUNHEAD")])),
 (5, 1, rows([(0, "STEM"), (1, "STEM")], [(0, "SUNHEAD"), (1, "LEAF_L")], [(1, "STEM")], [(1, "LEAF_R")], [(1, "STEM")], [(1, "SUNHEAD")])),
]
TOY_PALS = [(1, 2), (1, 2), (1, 1), (0, 2), (0, 0), (3, 3)]   # per kind: two choices
inc += "\n; garden toy shapes\n"
first, nvar = [], []
for k in range(6):
    idx = [i for i, sh in enumerate(SHAPES) if sh[0] == k]
    first.append(idx[0]); nvar.append(len(idx))
for i, (k, w, cells) in enumerate(SHAPES):
    inc += f"shp_{i}_c:  .byte " + ",".join(str(c + 0) for c, dy, t in cells) + "\n"
    inc += f"shp_{i}_y:  .byte " + ",".join(str(dy) for c, dy, t in cells) + "\n"
    inc += f"shp_{i}_t:  .byte " + ",".join(f"${T(t):02X}" for c, dy, t in cells) + "\n"
n = len(SHAPES)
inc += "shp_c_lo: .lobytes " + ",".join(f"shp_{i}_c" for i in range(n)) + "\n"
inc += "shp_c_hi: .hibytes " + ",".join(f"shp_{i}_c" for i in range(n)) + "\n"
inc += "shp_y_lo: .lobytes " + ",".join(f"shp_{i}_y" for i in range(n)) + "\n"
inc += "shp_y_hi: .hibytes " + ",".join(f"shp_{i}_y" for i in range(n)) + "\n"
inc += "shp_t_lo: .lobytes " + ",".join(f"shp_{i}_t" for i in range(n)) + "\n"
inc += "shp_t_hi: .hibytes " + ",".join(f"shp_{i}_t" for i in range(n)) + "\n"
inc += "shp_len:  .byte " + ",".join(str(len(c)) for k, w, c in SHAPES) + "\n"
inc += "shp_h:    .byte " + ",".join(str(max(dy for c, dy, t in cl)) for k, w, cl in SHAPES) + "\n"
inc += "shp_w:    .byte " + ",".join(str(w) for k, w, c in SHAPES) + "\n"
inc += "toy_first: .byte " + ",".join(map(str, first)) + "\n"
inc += "toy_nvar:  .byte " + ",".join(map(str, nvar)) + "\n"
inc += "toy_pal:   .byte " + ",".join(f"{a},{b}" for a, b in TOY_PALS) + "\n"
(out_dir / "gen.inc").write_text(inc)
print(f"tiles used: {len(tiles)}  big@{BIG_BASE:#x} kb@{KB_TA:#x} toy@{TOY:#x}")
