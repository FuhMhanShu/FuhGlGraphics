#!/usr/bin/env python3
"""Fetch OpenStreetMap rivers, lakes, roads, buildings and land use for a FuhGlGraphics heightmap.

Reads the sidecar JSON of a heightmap written by fetch_terrarium.py (bbox + Web-Mercator
georeference), downloads the matching OSM features from the Overpass API (or reads a saved
Overpass JSON with --input), and writes `<out>.json` in the format that
procedural::loadGeoFeatures() reads. All coordinates are HEIGHTMAP PIXELS (x = column,
y = row, sample centers at integers), so the engine needs no map projection.

  rivers: waterway=river|stream|canal|brook|ditch|drain  (lines, OSM flow direction)
  lakes:  natural=water, landuse=reservoir/basin           (outer rings of ways + multipolygons)
  roads:  highway=*                                        (lines + bridge/tunnel/layer tags)
  buildings: building=*                                    (outer ring + levels/height/roof tags)
  landuse: landuse/natural/leisure areas mapped to forest, scrub, meadow, farmland, built,
           rock, glacier, wetland

Example:
  python3 tools/geo_prep/fetch_terrarium.py --bbox 11.075 47.482 11.115 47.505 --zoom 15 --out geo/garmisch
  python3 tools/geo_prep/fetch_osm.py --heightmap geo/garmisch.json --out geo/garmisch_osm

OSM data: (c) OpenStreetMap contributors, available under the Open Database License (ODbL),
https://www.openstreetmap.org/copyright. Python standard library only.
"""

import argparse
import json
import math
import sys
import urllib.parse
import urllib.request

OVERPASS_URL = "https://overpass-api.de/api/interpreter"
ATTRIBUTION = "(c) OpenStreetMap contributors, ODbL (https://www.openstreetmap.org/copyright)"
TILE = 256

WATERWAYS = ("river", "stream", "canal", "brook", "ditch", "drain")
SKIP_HIGHWAYS = ("proposed", "construction", "platform", "elevator", "corridor", "bus_stop", "rest_area",
                 "services", "raceway", "abandoned", "razed", "no")


def overpass_query(bbox):
    lon0, lat0, lon1, lat1 = bbox
    b = "%.7f,%.7f,%.7f,%.7f" % (lat0, lon0, lat1, lon1)  # Overpass order: south,west,north,east
    # The global [bbox:...] setting applies to every statement, so the filters need no
    # per-line bounding box.
    return """[out:json][timeout:180][bbox:BBOX];
(
  way["waterway"~"^(WATERWAYS)$"];
  way["natural"="water"];
  relation["natural"="water"];
  way["landuse"~"^(reservoir|basin)$"];
  relation["landuse"~"^(reservoir|basin)$"];
  way["highway"];
  way["building"];
  relation["building"]["type"="multipolygon"];
  way["landuse"];
  relation["landuse"]["type"="multipolygon"];
  way["natural"~"^(wood|scrub|grassland|heath|bare_rock|scree|shingle|glacier|wetland)$"];
  relation["natural"~"^(wood|scrub|grassland|heath|bare_rock|scree|shingle|glacier|wetland)$"];
  way["leisure"~"^(park|garden|pitch|golf_course)$"];
);
out body;
>;
out skel qt;
""".replace("BBOX", b).replace("WATERWAYS", "|".join(WATERWAYS))


def fetch_overpass(query, url):
    data = urllib.parse.urlencode({"data": query}).encode()
    req = urllib.request.Request(url, data=data, headers={"User-Agent": "fuhglgraphics-geo-prep"})
    last = None
    for attempt in range(4):
        try:
            with urllib.request.urlopen(req, timeout=240) as resp:
                return json.loads(resp.read().decode("utf-8"))
        except OSError as exc:  # busy server / network hiccup: retry
            last = exc
            print("fetch_osm: retry %d: %s" % (attempt + 1, exc), file=sys.stderr)
    raise SystemExit("fetch_osm: Overpass request failed: %s" % last)


class Projector:
    """lon/lat -> heightmap pixel (sample centers at integer coordinates)."""

    def __init__(self, meta):
        self.width = int(meta["width"])
        self.height = int(meta["height"])
        if meta.get("projection") == "webmercator" and "pixelOrigin" in meta:
            self.zoom = int(meta["zoom"])
            self.ox, self.oy = float(meta["pixelOrigin"][0]), float(meta["pixelOrigin"][1])
            self.mode = "mercator"
        else:  # fallback: linear in lon/lat over the bbox (small areas only)
            self.bbox = meta["bbox"]
            self.mode = "linear"

    def __call__(self, lon, lat):
        if self.mode == "mercator":
            n = TILE * (2 ** self.zoom)
            x = (lon + 180.0) / 360.0 * n
            lr = math.radians(lat)
            y = (1.0 - math.log(math.tan(lr) + 1.0 / math.cos(lr)) / math.pi) / 2.0 * n
            return x - self.ox - 0.5, y - self.oy - 0.5
        lon0, lat0, lon1, lat1 = self.bbox
        return ((lon - lon0) / (lon1 - lon0) * (self.width - 1), (lat1 - lat) / (lat1 - lat0) * (self.height - 1))


def join_rings(ways):
    """Joins open member ways (lists of node ids) end to end into closed rings."""
    rings, pending = [], [list(w) for w in ways if len(w) >= 2]
    while pending:
        ring = pending.pop(0)
        changed = True
        while ring[0] != ring[-1] and changed:
            changed = False
            for k, w in enumerate(pending):
                if w[0] == ring[-1]:
                    ring += w[1:]
                elif w[-1] == ring[-1]:
                    ring += w[-2::-1]
                elif w[-1] == ring[0]:
                    ring = w[:-1] + ring
                elif w[0] == ring[0]:
                    ring = w[:0:-1] + ring
                else:
                    continue
                pending.pop(k)
                changed = True
                break
        if ring[0] == ring[-1] and len(ring) >= 4:
            rings.append(ring)
    return rings


LANDUSE_KIND = {
    ("landuse", "forest"): "forest", ("natural", "wood"): "forest", ("natural", "scrub"): "scrub",
    ("landuse", "meadow"): "meadow", ("landuse", "grass"): "meadow", ("landuse", "village_green"): "meadow",
    ("landuse", "recreation_ground"): "meadow", ("natural", "grassland"): "meadow", ("natural", "heath"): "meadow",
    ("leisure", "park"): "meadow", ("leisure", "garden"): "meadow", ("leisure", "pitch"): "meadow",
    ("leisure", "golf_course"): "meadow",
    ("landuse", "farmland"): "farmland", ("landuse", "orchard"): "farmland", ("landuse", "vineyard"): "farmland",
    ("landuse", "allotments"): "farmland", ("landuse", "farmyard"): "built",
    ("landuse", "residential"): "built", ("landuse", "commercial"): "built", ("landuse", "retail"): "built",
    ("landuse", "industrial"): "built", ("landuse", "railway"): "built", ("landuse", "construction"): "built",
    ("landuse", "cemetery"): "meadow", ("landuse", "quarry"): "rock",
    ("natural", "bare_rock"): "rock", ("natural", "scree"): "rock", ("natural", "shingle"): "rock",
    ("natural", "glacier"): "glacier", ("natural", "wetland"): "wetland",
}


def landuse_kind(tags):
    for key in ("natural", "landuse", "leisure"):
        k = LANDUSE_KIND.get((key, tags.get(key, "")))
        if k:
            return k
    return ""


def number(tags, key):
    v = tags.get(key, "")
    try:
        return float(v.replace("m", "").replace(",", ".").strip())
    except ValueError:
        return 0.0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--heightmap", required=True, help="sidecar JSON of the heightmap (fetch_terrarium.py)")
    ap.add_argument("--out", required=True, help="output prefix (writes <out>.json)")
    ap.add_argument("--input", default="", help="use a saved Overpass JSON instead of downloading")
    ap.add_argument("--save-raw", default="", help="also save the raw Overpass JSON here")
    ap.add_argument("--overpass", default=OVERPASS_URL, help="Overpass API endpoint")
    args = ap.parse_args()

    with open(args.heightmap) as f:
        meta = json.load(f)
    if "bbox" not in meta or "width" not in meta or "height" not in meta:
        raise SystemExit("fetch_osm: the heightmap sidecar needs bbox, width and height")
    proj = Projector(meta)

    if args.input:
        with open(args.input) as f:
            osm = json.load(f)
    else:
        osm = fetch_overpass(overpass_query(meta["bbox"]), args.overpass)
        if args.save_raw:
            with open(args.save_raw, "w") as f:
                json.dump(osm, f)

    nodes, ways, rels = {}, {}, []
    for e in osm.get("elements", []):
        if e["type"] == "node":
            nodes[e["id"]] = (e["lon"], e["lat"])
        elif e["type"] == "way":
            ways[e["id"]] = e
        elif e["type"] == "relation":
            rels.append(e)

    def line(node_ids):
        pts = []
        for nid in node_ids:
            if nid in nodes:
                x, y = proj(*nodes[nid])
                pts.append([round(x, 2), round(y, 2)])
        return pts

    rivers, lakes, roads, buildings, landuse = [], [], [], [], []

    def add_building(tags, rings):
        if not rings or tags.get("building") in ("no", "roof", "construction", "demolished", "proposed"):
            return
        buildings.append({"building": tags.get("building", "yes"), "name": tags.get("name", ""),
                          "levels": int(number(tags, "building:levels")), "height": number(tags, "height"),
                          "roofShape": tags.get("roof:shape", ""), "ring": rings[0]})
    for w in ways.values():
        tags = w.get("tags", {})
        if not tags:
            continue  # member way of a relation only
        if tags.get("waterway") in WATERWAYS:
            pts = line(w.get("nodes", []))
            if len(pts) >= 2:
                rivers.append({"waterway": tags["waterway"], "name": tags.get("name", ""),
                               "width": number(tags, "width"), "tunnel": tags.get("tunnel", "no") not in ("no", ""),
                               "points": pts})
        if tags.get("natural") == "water" or tags.get("landuse") in ("reservoir", "basin"):
            nd = w.get("nodes", [])
            if len(nd) >= 4 and nd[0] == nd[-1]:
                lakes.append({"name": tags.get("name", ""), "water": tags.get("water", ""), "rings": [line(nd)]})
        if "building" in tags:
            nd = w.get("nodes", [])
            if len(nd) >= 4 and nd[0] == nd[-1]:
                add_building(tags, [line(nd)])
        kind = landuse_kind(tags)
        if kind:
            nd = w.get("nodes", [])
            if len(nd) >= 4 and nd[0] == nd[-1]:
                landuse.append({"kind": kind, "rings": [line(nd)]})
        hw = tags.get("highway")
        if hw and hw not in SKIP_HIGHWAYS and tags.get("area") != "yes":
            nd = w.get("nodes", [])
            pts = line(nd)
            if len(pts) >= 2:
                roads.append({"highway": hw, "name": tags.get("name", ""),
                              "bridge": tags.get("bridge", "no") not in ("no", ""),
                              "tunnel": tags.get("tunnel", "no") not in ("no", ""),
                              "layer": int(number(tags, "layer")), "width": number(tags, "width"),
                              "lanes": int(number(tags, "lanes")), "surface": tags.get("surface", ""),
                              "footway": tags.get("footway", ""),
                              "points": pts})
    for r in rels:
        tags = r.get("tags", {})
        outer = [ways[m["ref"]]["nodes"] for m in r.get("members", [])
                 if m["type"] == "way" and m.get("role", "outer") in ("outer", "") and m["ref"] in ways]
        rings = [line(rg) for rg in join_rings(outer)]
        rings = [rg for rg in rings if len(rg) >= 4]
        if not rings:
            continue
        if tags.get("natural") == "water" or tags.get("landuse") in ("reservoir", "basin"):
            lakes.append({"name": tags.get("name", ""), "water": tags.get("water", ""), "rings": rings})
        elif "building" in tags:
            add_building(tags, rings)
        elif landuse_kind(tags):
            landuse.append({"kind": landuse_kind(tags), "rings": rings})

    # stable output order (deterministic worlds for the same data)
    rivers.sort(key=lambda r: (r["waterway"], r["name"], r["points"][0]))
    lakes.sort(key=lambda l: (l["name"], l["rings"][0][0]))
    roads.sort(key=lambda r: (r["highway"], r["name"], r["points"][0]))
    buildings.sort(key=lambda b: b["ring"][0])
    landuse.sort(key=lambda l: (l["kind"], l["rings"][0][0]))
    out = {
        "format": "fuhgl-geo-features",
        "version": 1,
        "coordinates": "heightmap-pixels",
        "heightmapWidth": proj.width,
        "heightmapHeight": proj.height,
        "bbox": meta["bbox"],
        "attribution": ATTRIBUTION,
        "rivers": rivers,
        "lakes": lakes,
        "roads": roads,
        "buildings": buildings,
        "landuse": landuse,
    }
    with open(args.out + ".json", "w") as f:
        json.dump(out, f, separators=(",", ":"))
    print("fetch_osm: wrote %s.json (%d rivers, %d lakes, %d roads, %d buildings, %d land-use areas)"
          % (args.out, len(rivers), len(lakes), len(roads), len(buildings), len(landuse)), file=sys.stderr)


if __name__ == "__main__":
    main()
