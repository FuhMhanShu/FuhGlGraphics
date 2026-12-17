#!/usr/bin/env python3
"""Download a square OpenStreetMap raster preview around a center as a PNG.

Stitches the standard 256 px slippy-map tiles of tile.openstreetmap.org into one
square RGB image of --size px, centered on --center (or covering --bbox), and writes

  <out>.png   RGB8 image, north up
  <out>.json  sidecar: width, height, projection "webmercator", zoom, pixelOrigin
              (global Web-Mercator pixel of the top-left sample's cell corner) and
              center — enough for a UI to convert pixel drags back to lon/lat.

Example:
  python3 tools/geo_prep/map_preview.py --center 12.135,50.495 --zoom 13 --size 512 --out build/geo/preview

Map data: (c) OpenStreetMap contributors, ODbL (https://www.openstreetmap.org/copyright).
Tile usage policy: https://operations.osmfoundation.org/policies/tiles/
Python standard library only.
"""

import argparse
import json
import math
import os
import struct
import sys
import urllib.parse
import urllib.request
import zlib

from fetch_terrarium import TILE, decode_png_rgb8, lonlat_to_pixel

TILE_URL = "https://tile.openstreetmap.org/{z}/{x}/{y}.png"
ATTRIBUTION = "(c) OpenStreetMap contributors, ODbL (https://www.openstreetmap.org/copyright)"
USER_AGENT = "fuhglgraphics-geo-prep/1.0 (map_preview.py)"


def fetch_tile(z, x, y, cache_dir):
    path = os.path.join(cache_dir, "%d_%d_%d.png" % (z, x, y)) if cache_dir else None
    if path and os.path.exists(path):
        with open(path, "rb") as f:
            return f.read()
    req = urllib.request.Request(TILE_URL.format(z=z, x=x, y=y), headers={"User-Agent": USER_AGENT})
    last = None
    for attempt in range(4):
        try:
            with urllib.request.urlopen(req, timeout=30) as resp:
                data = resp.read()
            if path:
                with open(path, "wb") as f:
                    f.write(data)
            return data
        except OSError as exc:  # rate limit / network hiccup: retry
            last = exc
            print("map_preview: retry %d/%d/%d: %s" % (z, x, y, exc), file=sys.stderr)
    raise SystemExit("map_preview: tile %d/%d/%d failed: %s" % (z, x, y, last))


def write_png_rgb8(path, width, height, pixels):
    """RGB8 PNG, filter 0 rows, zlib level 9. `pixels` = rows of bytearray RGB."""
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        raw += pixels[y]

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
        f.write(chunk(b"IEND", b""))


def pixel_to_lonlat(x, y, zoom):
    """Global Web-Mercator pixel (float) -> (lon, lat)."""
    n = TILE * (2 ** zoom)
    lon = x / n * 360.0 - 180.0
    lat = math.degrees(math.atan(math.sinh(math.pi * (1.0 - 2.0 * y / n))))
    return lon, lat


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--center", default="", help="lon,lat of the image center")
    ap.add_argument("--bbox", nargs=4, type=float, default=None, metavar=("LON_MIN", "LAT_MIN", "LON_MAX", "LAT_MAX"),
                    help="alternative: cover this bbox instead of a square around --center")
    ap.add_argument("--zoom", type=int, required=True, help="slippy-map tile zoom 1..17")
    ap.add_argument("--size", type=int, default=512, help="square image size in px (default 512)")
    ap.add_argument("--out", required=True, help="output prefix (writes <out>.png + <out>.json)")
    ap.add_argument("--max-tiles", type=int, default=64, help="safety limit on downloaded tiles")
    ap.add_argument("--cache", default="", help="optional tile cache directory")
    args = ap.parse_args()

    if not 1 <= args.zoom <= 17:
        ap.error("zoom must be 1..17")
    if args.bbox:
        if not (args.bbox[0] < args.bbox[2] and args.bbox[1] < args.bbox[3]):
            ap.error("bbox must be LON_MIN LAT_MIN LON_MAX LAT_MAX with min < max")
        lon0, lat0, lon1, lat1 = args.bbox
        cx, cy = lonlat_to_pixel(0.5 * (lon0 + lon1), 0.5 * (lat0 + lat1), args.zoom)
        width = height = max(1, int(round(min(abs(lonlat_to_pixel(lon1, lat0, args.zoom)[0] - lonlat_to_pixel(lon0, lat0, args.zoom)[0]),
                                              abs(lonlat_to_pixel(lon0, lat1, args.zoom)[1] - lonlat_to_pixel(lon0, lat0, args.zoom)[1])))))
        # Fit the bbox inside a square of `width` px, keeping aspect 1:1.
        px0, py0 = lonlat_to_pixel(lon0, lat1, args.zoom)
        px1, py1 = lonlat_to_pixel(lon1, lat0, args.zoom)
        side = max(px1 - px0, py1 - py0)
        width = height = max(64, int(math.ceil(side)))
        ix0 = int(math.floor(cx - width / 2.0))
        iy0 = int(math.floor(cy - height / 2.0))
        center = [0.5 * (lon0 + lon1), 0.5 * (lat0 + lat1)]
    else:
        if not args.center:
            ap.error("either --center or --bbox is required")
        try:
            lon_c, lat_c = (float(v) for v in args.center.split(","))
        except ValueError:
            ap.error("--center must be lon,lat")
        if not (-180 <= lon_c <= 180 and -85 <= lat_c <= 85):
            ap.error("center out of range")
        cx, cy = lonlat_to_pixel(lon_c, lat_c, args.zoom)
        width = height = max(64, args.size)
        ix0 = int(math.floor(cx - width / 2.0))
        iy0 = int(math.floor(cy - height / 2.0))
        center = [round(lon_c, 7), round(lat_c, 7)]

    tx0, ty0 = ix0 // TILE, iy0 // TILE
    tx1, ty1 = (ix0 + width - 1) // TILE, (iy0 + height - 1) // TILE
    count = (tx1 - tx0 + 1) * (ty1 - ty0 + 1)
    if count > args.max_tiles:
        ap.error("%d tiles needed (> --max-tiles %d): lower --zoom or use a smaller --size" % (count, args.max_tiles))
    if args.cache:
        os.makedirs(args.cache, exist_ok=True)
    out_dir = os.path.dirname(os.path.abspath(args.out))
    os.makedirs(out_dir, exist_ok=True)

    print("map_preview: zoom %d, %d tiles, %dx%d px" % (args.zoom, count, width, height), file=sys.stderr)
    pixels = [bytearray(width * 3) for _ in range(height)]
    for ty in range(ty0, ty1 + 1):
        for tx in range(tx0, tx1 + 1):
            tw, th, bpp, rows = decode_png_rgb8(fetch_tile(args.zoom, tx, ty, args.cache))
            if tw != TILE or th != TILE:
                raise SystemExit("map_preview: unexpected tile size %dx%d" % (tw, th))
            for ly in range(TILE):
                gy = ty * TILE + ly - iy0
                if not 0 <= gy < height:
                    continue
                row = rows[ly]
                dst = pixels[gy]
                for lx in range(TILE):
                    gx = tx * TILE + lx - ix0
                    if 0 <= gx < width:
                        dst[gx * 3] = row[lx * bpp]
                        dst[gx * 3 + 1] = row[lx * bpp + 1]
                        dst[gx * 3 + 2] = row[lx * bpp + 2]

    write_png_rgb8(args.out + ".png", width, height, pixels)
    lon_c, lat_c = pixel_to_lonlat(cx, cy, args.zoom)
    meta = {
        "width": width,
        "height": height,
        "projection": "webmercator",
        "zoom": args.zoom,
        "pixelOrigin": [ix0, iy0],
        "center": [round(lon_c, 7), round(lat_c, 7)],
        "source": "osm-raster",
        "attribution": ATTRIBUTION,
    }
    with open(args.out + ".json", "w") as f:
        json.dump(meta, f, indent=2)
    print("map_preview: wrote %s.png (%dx%d)" % (args.out, width, height), file=sys.stderr)


if __name__ == "__main__":
    main()
