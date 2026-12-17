#!/usr/bin/env python3
"""Fetch open elevation data for a bounding box as a FuhGlGraphics heightmap.

Downloads the Terrarium terrain tiles of the AWS Open Data "Terrain Tiles" set
(https://registry.opendata.aws/terrain-tiles/), stitches them, crops them to the bounding
box and writes

  <out>.png   16-bit grayscale heightmap (0 = minMeters, 65535 = maxMeters), north up
  <out>.json  sidecar: encoding, minMeters, maxMeters, metersPerPixel, bbox, attribution

which procedural::loadHeightmapFile() reads directly. Python standard library only.

Example (Wetterstein / Zugspitze, ~13 m per pixel):
  python3 tools/geo_prep/fetch_terrarium.py --bbox 10.93 47.38 11.05 47.45 --zoom 13 \\
      --out build/geo/zugspitze

Data attribution (required when you publish results): see
https://github.com/tilezen/joerd/blob/master/docs/attribution.md
(SRTM, GMTED, ETOPO1, EU-DEM, national DEMs, ...).
"""

import argparse
import json
import math
import os
import struct
import sys
import urllib.request
import zlib

TILE_URL = "https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{x}/{y}.png"
TILE = 256
ATTRIBUTION = ("Terrain Tiles (AWS Open Data, Mapzen/Tilezen): SRTM, GMTED2010, ETOPO1, EU-DEM and "
               "others, see https://github.com/tilezen/joerd/blob/master/docs/attribution.md")


def lonlat_to_pixel(lon, lat, zoom):
    """Global Web-Mercator pixel coordinates (float) at the given zoom."""
    n = TILE * (2 ** zoom)
    x = (lon + 180.0) / 360.0 * n
    lat_r = math.radians(lat)
    y = (1.0 - math.log(math.tan(lat_r) + 1.0 / math.cos(lat_r)) / math.pi) / 2.0 * n
    return x, y


def decode_png_rgb8(data):
    """Minimal PNG decoder for 8-bit RGB / RGBA / palette, non-interlaced (Terrarium and OSM tiles)."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos, idat, width, height, ctype = 8, b"", 0, 0, 0
    palette, trns = b"", b""
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or ctype not in (2, 3, 6) or interlace:
                raise ValueError("unsupported PNG (depth %d, color type %d, interlace %d)" % (depth, ctype, interlace))
        elif kind == b"PLTE":
            palette = body
        elif kind == b"tRNS":
            trns = body
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    bpp = {2: 3, 3: 1, 6: 4}[ctype]
    raw = zlib.decompress(idat)
    stride = width * bpp
    rows, prev = [], bytearray(stride)
    for r in range(height):
        f = raw[r * (stride + 1)]
        line = bytearray(raw[r * (stride + 1) + 1:(r + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    if ctype == 3:  # expand palette indices to RGB(A)
        if len(palette) % 3:
            raise ValueError("bad PLTE chunk")
        out = []
        for line in rows:
            row = bytearray(width * (4 if trns else 3))
            for i, idx in enumerate(line):
                row[i * (4 if trns else 3)] = palette[idx * 3]
                row[i * (4 if trns else 3) + 1] = palette[idx * 3 + 1]
                row[i * (4 if trns else 3) + 2] = palette[idx * 3 + 2]
                if trns:
                    row[i * 4 + 3] = trns[idx] if idx < len(trns) else 255
            out.append(row)
        return width, height, 4 if trns else 3, out
    return width, height, bpp, rows


def write_png_gray16(path, width, height, samples):
    """16-bit grayscale PNG, filter 0 rows, zlib level 9."""
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        row = samples[y * width:(y + 1) * width]
        raw += struct.pack(">%dH" % width, *row)

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 16, 0, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
        f.write(chunk(b"IEND", b""))


def fetch_tile(z, x, y, cache_dir):
    path = os.path.join(cache_dir, "%d_%d_%d.png" % (z, x, y)) if cache_dir else None
    if path and os.path.exists(path):
        with open(path, "rb") as f:
            return f.read()
    req = urllib.request.Request(TILE_URL.format(z=z, x=x, y=y), headers={"User-Agent": "fuhglgraphics-geo-prep"})
    for attempt in range(4):
        try:
            with urllib.request.urlopen(req, timeout=60) as resp:
                data = resp.read()
            break
        except OSError as exc:  # network hiccup: retry with backoff
            if attempt == 3:
                raise
            print("  retry %d/%d/%d: %s" % (z, x, y, exc), file=sys.stderr)
    if path:
        with open(path, "wb") as f:
            f.write(data)
    return data


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--bbox", nargs=4, type=float, required=True, metavar=("LON_MIN", "LAT_MIN", "LON_MAX", "LAT_MAX"))
    ap.add_argument("--zoom", type=int, default=12, help="tile zoom 1..15 (12: ~30 m/px, 13: ~15 m/px at 45 deg)")
    ap.add_argument("--out", required=True, help="output prefix (writes <out>.png + <out>.json)")
    ap.add_argument("--max-tiles", type=int, default=64, help="safety limit on downloaded tiles")
    ap.add_argument("--cache", default="", help="optional tile cache directory")
    args = ap.parse_args()

    lon0, lat0, lon1, lat1 = args.bbox
    if not (lon0 < lon1 and lat0 < lat1):
        ap.error("bbox must be LON_MIN LAT_MIN LON_MAX LAT_MAX with min < max")
    if not 1 <= args.zoom <= 15:
        ap.error("zoom must be 1..15")
    z = args.zoom
    px0, py0 = lonlat_to_pixel(lon0, lat1, z)  # north-west corner
    px1, py1 = lonlat_to_pixel(lon1, lat0, z)  # south-east corner
    ix0, iy0, ix1, iy1 = int(math.floor(px0)), int(math.floor(py0)), int(math.ceil(px1)), int(math.ceil(py1))
    tx0, ty0, tx1, ty1 = ix0 // TILE, iy0 // TILE, (ix1 - 1) // TILE, (iy1 - 1) // TILE
    count = (tx1 - tx0 + 1) * (ty1 - ty0 + 1)
    if count > args.max_tiles:
        ap.error("%d tiles needed (> --max-tiles %d): lower --zoom or the bbox" % (count, args.max_tiles))
    if args.cache:
        os.makedirs(args.cache, exist_ok=True)
    out_dir = os.path.dirname(os.path.abspath(args.out))
    os.makedirs(out_dir, exist_ok=True)

    width, height = ix1 - ix0, iy1 - iy0
    meters = [0.0] * (width * height)
    print("fetch_terrarium: zoom %d, %d tiles, %dx%d px" % (z, count, width, height), file=sys.stderr)
    for ty in range(ty0, ty1 + 1):
        for tx in range(tx0, tx1 + 1):
            tw, th, bpp, rows = decode_png_rgb8(fetch_tile(z, tx, ty, args.cache))
            if tw != TILE or th != TILE:
                raise ValueError("unexpected tile size %dx%d" % (tw, th))
            for ly in range(TILE):
                gy = ty * TILE + ly - iy0
                if not 0 <= gy < height:
                    continue
                row = rows[ly]
                for lx in range(TILE):
                    gx = tx * TILE + lx - ix0
                    if 0 <= gx < width:
                        r, g, b = row[lx * bpp], row[lx * bpp + 1], row[lx * bpp + 2]
                        meters[gx + width * gy] = r * 256.0 + g + b / 256.0 - 32768.0

    lo, hi = min(meters), max(meters)
    span = max(hi - lo, 1e-3)
    samples = [int(round((m - lo) / span * 65535.0)) for m in meters]
    write_png_gray16(args.out + ".png", width, height, samples)
    lat_c = 0.5 * (lat0 + lat1)
    mpp = 2.0 * math.pi * 6378137.0 * math.cos(math.radians(lat_c)) / (TILE * 2 ** z)
    meta = {
        "encoding": "gray16",
        "minMeters": round(lo, 3),
        "maxMeters": round(hi, 3),
        "metersPerPixel": round(mpp, 4),
        "width": width,
        "height": height,
        "bbox": [lon0, lat0, lon1, lat1],
        "projection": "webmercator",
        "zoom": z,
        # global Web-Mercator pixel (at `zoom`) of the top-left sample's cell corner: sample (i, j)
        # covers global pixel (pixelOrigin[0] + i, pixelOrigin[1] + j); fetch_osm.py uses this
        "pixelOrigin": [ix0, iy0],
        "source": "terrarium",
        "attribution": ATTRIBUTION,
    }
    with open(args.out + ".json", "w") as f:
        json.dump(meta, f, indent=2)
    print("fetch_terrarium: wrote %s.png (%dx%d, %.1f .. %.1f m, %.2f m/px)" % (args.out, width, height, lo, hi, mpp),
          file=sys.stderr)


if __name__ == "__main__":
    main()
