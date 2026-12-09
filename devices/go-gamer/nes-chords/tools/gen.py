#!/usr/bin/env python3
"""Generate CHR graphics and lookup tables for the NES chord box.

Usage: gen.py <font8x8_basic.h> <out_dir>

Writes:
  chr.bin  - 8 KB pattern data (background table 0 used, table 1 blank)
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

# big font: 2x scaled, colour 2, 4 tiles each (TL, TR, BL, BR)
BIG_CHARS = " ABCDEFG#bmajdisu4+M7569"
BIG_BASE = len(tiles)
bigmap = [BIG_BASE] * 96  # default: big space
for i, ch in enumerate(BIG_CHARS):
    bm = bitmap(ch)
    big = [[bm[y // 2][x // 2] * 2 for x in range(16)] for y in range(16)]
    for ty, tx in ((0, 0), (0, 1), (1, 0), (1, 1)):
        tiles.append(tile([row[tx * 8:tx * 8 + 8] for row in big[ty * 8:ty * 8 + 8]]))
    bigmap[ord(ch) - 0x20] = BIG_BASE + i * 4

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

# sprites: 1 = white, 2 = the sound's colour, 3 = its light shade
def sprite(art):
    return tile([[".123".index(c) if c in ".123" else 0 for c in row] for row in art])


SPR_BASE = len(tiles)
tiles.append(sprite([   # big ball
    "..2222..",
    ".233222.",
    "22312222",
    "22222222",
    "22222222",
    "22222222",
    ".222222.",
    "..2222..",
]))
tiles.append(sprite([   # mid ball
    "........",
    "...22...",
    "..2312..",
    ".222222.",
    ".222222.",
    "..2222..",
    "...22...",
    "........",
]))
tiles.append(sprite([   # dot
    "........",
    "........",
    "...22...",
    "..2222..",
    "..2222..",
    "...22...",
    "........",
    "........",
]))
tiles.append(sprite([   # spark
    "........",
    "...1....",
    "...1....",
    ".11311..",
    "...1....",
    "...1....",
    "........",
    "........",
]))
tiles.append(sprite([   # small spark
    "........",
    "........",
    "...3....",
    "..313...",
    "...3....",
    "........",
    "........",
    "........",
]))
tiles.append(sprite([   # bass pill
    "........",
    "........",
    ".333333.",
    "33111133",
    "33111133",
    ".333333.",
    "........",
    "........",
]))

assert len(tiles) <= 256, len(tiles)
chr_data = b"".join(tiles).ljust(0x2000, b"\0")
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


# crossfade speed: 8.8 fade steps per frame for each tempo x XFADE length
TEMPO_FRAMES = [12, 10, 9, 8, 7, 6, 5, 4]       # frames per 16th (chords.s)
XF_BEATS = [0.5, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32]
XF_STEPS = 55
xf_inc = [max(1, round(XF_STEPS * 256 / (b * 4 * tf))) for tf in TEMPO_FRAMES for b in XF_BEATS]
assert max(xf_inc) < 0x8000

inc = f"""; generated by tools/gen.py - do not edit
BIG_BASE = ${BIG_BASE:02X}
KB_TA    = ${KB_TA:02X}
KB_TB    = ${KB_TB:02X}
KB_BOT   = ${KB_BOT:02X}
SPR_BASE = ${SPR_BASE:02X}

.segment "RODATA"
bigmap:
{byterows(bigmap)}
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
(out_dir / "gen.inc").write_text(inc)
print(f"tiles used: {len(tiles)}  big@{BIG_BASE:#x} kb@{KB_TA:#x}")
