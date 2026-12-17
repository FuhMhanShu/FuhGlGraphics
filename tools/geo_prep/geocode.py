#!/usr/bin/env python3
"""Resolve a place name to a WGS84 bounding box via the Nominatim geocoding API.

Prints one JSON object on stdout:

  {"displayName": "...", "center": [lon, lat], "bbox": [lonMin, latMin, lonMax, latMax]}

Exit code 0 on success, 1 when nothing was found, 2 on usage/network errors.
Python standard library only.

Example:
  python3 tools/geo_prep/geocode.py --query "Plauen, Germany"

Data: (c) OpenStreetMap contributors, ODbL (https://www.openstreetmap.org/copyright).
Nominatim usage policy: https://operations.osmfoundation.org/policies/nominatim/
"""

import argparse
import json
import sys
import urllib.parse
import urllib.request

NOMINATIM_URL = "https://nominatim.openstreetmap.org/search"
USER_AGENT = "fuhglgraphics-geo-prep/1.0 (geocode.py)"


def geocode(query, limit=5, countrycodes=""):
    params = {"q": query, "format": "json", "limit": str(limit), "addressdetails": "0"}
    if countrycodes:
        params["countrycodes"] = countrycodes
    url = NOMINATIM_URL + "?" + urllib.parse.urlencode(params)
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    last = None
    for attempt in range(4):
        try:
            with urllib.request.urlopen(req, timeout=30) as resp:
                return json.loads(resp.read().decode("utf-8"))
        except OSError as exc:  # rate limit / network hiccup: retry
            last = exc
            print("geocode: retry %d: %s" % (attempt + 1, exc), file=sys.stderr)
    raise SystemExit("geocode: Nominatim request failed: %s" % last)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--query", required=True, help="place name, e.g. \"Plauen, Germany\"")
    ap.add_argument("--limit", type=int, default=5, help="max results to inspect (default 5)")
    ap.add_argument("--countrycodes", default="", help="comma-separated country codes to bias, e.g. \"de\"")
    args = ap.parse_args()

    results = geocode(args.query, args.limit, args.countrycodes)
    # Prefer the first result that carries a bounding box.
    for r in results:
        bb = r.get("boundingbox")
        if not bb or len(bb) != 4:
            continue
        south, north, west, east = (float(v) for v in bb)
        if west >= east or south >= north:
            continue
        lon = float(r["lon"])
        lat = float(r["lat"])
        print(json.dumps({
            "displayName": r.get("display_name", args.query),
            "center": [round(lon, 7), round(lat, 7)],
            "bbox": [round(west, 7), round(south, 7), round(east, 7), round(north, 7)],
        }))
        return
    print("geocode: no result with a bounding box for %r" % args.query, file=sys.stderr)
    raise SystemExit(1)


if __name__ == "__main__":
    main()
