#!/usr/bin/env python3
"""Bake the knob globe's relief (hillshade) into data/relief.bin.

The phone's globe shades its mountains from the AWS Terrarium elevation tiles
("Terrain: Mapzen/AWS"), sepia shadows and cream highlights with the light from
335 degrees. This bakes the same thing once: zoom-4 Terrarium tiles mosaicked,
resampled to a 2048 x 1024 latitude/longitude grid, shaded, and packed at 4
bits a cell (two cells a byte, low nibble first). 0 means flat or sea; 1..7 is
light, 9..15 is shadow (value - 8 = strength), 8 is unused.

    # tiles: https://s3.amazonaws.com/elevation-tiles-prod/terrarium/4/{x}/{y}.png
    #        saved as <dir>/{x}_{y}.png for x, y in 0..15
    python3 tools/bake_relief.py <dir> data/relief.bin [preview.png]
"""
import math
import sys

import numpy as np
from PIL import Image

W, H = 2048, 1024
AZIMUTH, ALTITUDE, EXAG = 335.0, 45.0, 0.55


def mosaic(d):
    n = 16
    out = np.zeros((256 * n, 256 * n), np.float32)
    for x in range(n):
        for y in range(n):
            a = np.asarray(Image.open(f"{d}/{x}_{y}.png").convert("RGB"), np.float32)
            out[y * 256:(y + 1) * 256, x * 256:(x + 1) * 256] = a[..., 0] * 256 + a[..., 1] + a[..., 2] / 256 - 32768
    return out


def main():
    src, dst = sys.argv[1], sys.argv[2]
    m = mosaic(src)
    S = m.shape[0]
    lat = 90 - (np.arange(H) + 0.5) * 180 / H
    lng = -180 + (np.arange(W) + 0.5) * 360 / W
    latc = np.clip(lat, -85.05, 85.05)
    my = (1 - np.log(np.tan(np.pi / 4 + np.radians(latc) / 2)) / np.pi) / 2 * S
    mx = (lng + 180) / 360 * S
    X, Y = np.meshgrid(mx, my)
    x0 = np.clip(np.floor(X).astype(int), 0, S - 2)
    y0 = np.clip(np.floor(Y).astype(int), 0, S - 2)
    fx, fy = X - x0, Y - y0
    z = (m[y0, x0] * (1 - fx) * (1 - fy) + m[y0, x0 + 1] * fx * (1 - fy)
         + m[y0 + 1, x0] * (1 - fx) * fy + m[y0 + 1, x0 + 1] * fx * fy)
    z[np.abs(lat) > 85] = 0
    land = z > 0
    zl = np.where(land, z, 0) * EXAG
    R = 6371000.0
    dy = math.pi * R / H
    dx = 2 * math.pi * R / W * np.cos(np.radians(lat))[:, None]
    gx = (np.roll(zl, -1, 1) - np.roll(zl, 1, 1)) / (2 * dx)
    gy = (np.roll(zl, 1, 0) - np.roll(zl, -1, 0)) / (2 * dy)   # north minus south
    slope = np.arctan(np.hypot(gx, gy))
    aspect = np.arctan2(-gx, -gy)    # direction the slope faces, clockwise from north
    az, al = math.radians(AZIMUTH), math.radians(ALTITUDE)
    shade = np.sin(al) * np.cos(slope) + np.cos(al) * np.sin(slope) * np.cos(az - aspect)
    v = shade - math.sin(al)
    # at 20 km a cell real slopes are gentle; scale so the steepest few percent
    # of land saturate, as MapLibre's exaggerated planet-zoom relief reads
    v = np.clip(v / np.percentile(np.abs(v[land]), 97), -1, 1)
    q = np.zeros((H, W), np.uint8)
    lit = np.round(v * 7).astype(int)
    q[(lit > 0) & land] = lit[(lit > 0) & land]
    q[(lit < 0) & land] = 8 + (-lit[(lit < 0) & land])
    packed = (q[:, 0::2] | (q[:, 1::2] << 4)).astype(np.uint8)
    packed.tofile(dst)
    if len(sys.argv) > 3:
        img = np.full((H, W), 128, np.uint8)
        img[q > 0] = 128 + np.where(q[q > 0] < 8, q[q > 0], -(q[q > 0] - 8)) * 16
        Image.fromarray(img).save(sys.argv[3])
    print(f"{dst}: {packed.size} bytes, land cells {land.mean():.1%}")


if __name__ == "__main__":
    main()
