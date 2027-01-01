#!/usr/bin/env python3
"""Bake the knob globe's map data into world_data.c.

Countries come from Muninn's own public/beta/world.geo.json (the outlines the
phone tints, with the same tint class `t`); an edge two countries share is
flagged as a border, the rest is coast. Land and lakes come from Natural Earth
(public domain) at 1:110m and 1:50m, for zooms past the country tints. City lights for
the night side come from Muninn's public/beta/cities.json (the same list the
app's night side uses).

    python3 tools/bake_world.py <dir with ne_*.geojson> <path to cities.json> > world_data.c

The Natural Earth files are ne_{110m,50m}_{land,lakes}.geojson from
https://github.com/nvkelso/natural-earth-vector/tree/master/geojson.

Coordinates are stored as int16, 180 steps per degree (about 600 m), which is
finer than the 1:50m data itself.
"""
import json
import sys

Q = 180  # steps per degree


def q(v):
    return max(-32767, min(32767, round(v * Q)))


def polygons(path):
    d = json.load(open(path))
    for f in d["features"]:
        g = f["geometry"]
        if not g:
            continue
        cs = g["coordinates"]
        if g["type"] == "Polygon":
            cs = [cs]
        for poly in cs:
            yield poly, int((f.get("properties") or {}).get("t", 0) or 0)


def layer(name, path, min_points=4, countries=False):
    pts, rings, polys, bbox, tints = [], [0], [0], [], []
    for poly, tint in polygons(path):
        kept = 0
        lat0, lat1, lng0, lng1 = 99.0, -99.0, 999.0, -999.0
        for ring in poly:
            # drop consecutive duplicates after quantising
            out = []
            for lng, lat in ring:
                p = (q(lat), q(lng))
                if not out or out[-1] != p:
                    out.append(p)
            if len(out) > 1 and out[0] == out[-1]:
                out.pop()  # rings are closed implicitly
            if len(out) < min_points - 1:
                continue
            pts.extend(out)
            rings.append(len(pts))
            kept += 1
            for la, ln in out:
                lat0, lat1 = min(lat0, la / Q), max(lat1, la / Q)
                lng0, lng1 = min(lng0, ln / Q), max(lng1, ln / Q)
        if kept:
            polys.append(len(rings) - 1)
            bbox.append((q(lat0), q(lat1), q(lng0), q(lng1)))
            tints.append(tint)
    o = []
    o.append(f"/* {name}: {len(polys) - 1} polygons, {len(rings) - 1} rings, {len(pts)} points */")
    o.append(f"static const int16_t {name}_pts[] = {{")
    for i in range(0, len(pts), 8):
        o.append("  " + ",".join(f"{a},{b}" for a, b in pts[i:i + 8]) + ",")
    o.append("};")
    o.append(f"static const uint32_t {name}_rings[] = {{" + ",".join(map(str, rings)) + "};")
    o.append(f"static const uint32_t {name}_polys[] = {{" + ",".join(map(str, polys)) + "};")
    o.append(f"static const int16_t {name}_bbox[] = {{")
    for b in bbox:
        o.append("  " + ",".join(map(str, b)) + ",")
    o.append("};")
    tint_ref = border_ref = dup_ref = "NULL"
    if countries:
        # an edge two countries share is a border; an edge only one has is coast
        from collections import Counter
        count = Counter()
        edges = []
        for r in range(len(rings) - 1):
            a, b = rings[r], rings[r + 1]
            for i in range(a, b):
                e = (pts[i], pts[i + 1 if i + 1 < b else a])
                key = (min(e), max(e))
                count[key] += 1
                edges.append(key)
        bits = bytearray((len(pts) + 7) // 8)
        dup = bytearray((len(pts) + 7) // 8)
        seen = set()
        for i, key in enumerate(edges):
            if count[key] > 1:
                bits[i >> 3] |= 1 << (i & 7)
                # the neighbour's copy of a border already inked: draw each border once
                if key in seen:
                    dup[i >> 3] |= 1 << (i & 7)
                seen.add(key)
        o.append(f"static const uint8_t {name}_border[] = {{" + ",".join(map(str, bits)) + "};")
        o.append(f"static const uint8_t {name}_dup[] = {{" + ",".join(map(str, dup)) + "};")
        o.append(f"static const uint8_t {name}_tint[] = {{" + ",".join(map(str, tints)) + "};")
        tint_ref, border_ref, dup_ref = f"{name}_tint", f"{name}_border", f"{name}_dup"
    o.append(f"const globe_layer_t {name} = {{ {name}_pts, {name}_rings, {name}_polys, {name}_bbox, {len(polys) - 1}, {tint_ref}, {border_ref}, {dup_ref} }};")
    return "\n".join(o)


def cities(path, n=600):
    cs = json.load(open(path))
    cs = sorted(cs, key=lambda c: -c.get("p", 0))[:n]
    o = [f"static const int16_t city_pts[] = {{"]
    for c in cs:
        size = 3 if c.get("p", 0) >= 5_000_000 else 2 if c.get("p", 0) >= 1_000_000 else 1
        o.append(f"  {q(c['lat'])},{q(c['lng'])},{size},")
    o.append("};")
    o.append(f"const globe_cities_t globe_cities = {{ city_pts, {len(cs)} }};")
    return "\n".join(o)


def main():
    src, city_path = sys.argv[1], sys.argv[2]
    countries_path = city_path.replace("cities.json", "world.geo.json")
    print("/* Generated by tools/bake_world.py from Natural Earth (public domain) and Muninn's cities.json. Do not edit. */")
    print('#include "globe.h"\n')
    print(layer("globe_countries", countries_path, countries=True))
    print(layer("globe_land110", f"{src}/ne_110m_land.geojson"))
    print(layer("globe_land50", f"{src}/ne_50m_land.geojson"))
    print(layer("globe_lakes110", f"{src}/ne_110m_lakes.geojson"))
    print(layer("globe_lakes50", f"{src}/ne_50m_lakes.geojson"))
    print(cities(city_path))


if __name__ == "__main__":
    main()
