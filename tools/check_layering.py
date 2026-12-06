#!/usr/bin/env python3
"""Module dependency guard for FuhGlGraphics.

Scans every `#include` of include/fuhglgraphics/** and src/** (quoted relative includes and
<fuhglgraphics/...> includes), maps each file to its module (the first directory below
include/fuhglgraphics or src), and compares the resulting module -> module edges with the
allowed graph in tools/layering_baseline.json.

  python3 tools/check_layering.py            # fail on any edge that is not in the baseline
  python3 tools/check_layering.py --dot      # print the measured graph (Graphviz)
  python3 tools/check_layering.py --report   # print edges grouped by module + cycles
  python3 tools/check_layering.py --update   # rewrite the baseline from the current tree

The baseline records the architecture *as it is*; it documents known layering exceptions
(see docs/concepts/architecture.md) and makes sure no NEW module edge appears unnoticed.
Removing an edge from the code never fails the check (run --update to tighten the baseline).
"""
import argparse
import json
import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
INC = os.path.join(ROOT, "include", "fuhglgraphics")
SRC = os.path.join(ROOT, "src")
BASELINE = os.path.join(ROOT, "tools", "layering_baseline.json")
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]')
SKIP_MODULES = {"(root)"}


def module_of(path):
    """Module of a file below include/fuhglgraphics or src (None when elsewhere)."""
    for base in (INC, SRC):
        rel = os.path.relpath(path, base)
        if not rel.startswith(".."):
            parts = rel.replace(os.sep, "/").split("/")
            return parts[0] if len(parts) > 1 else "(root)"
    return None


def scan(public_only=False):
    """Returns {(from_module, to_module): [(file, included)]} (public headers + sources, or
    only the public headers when public_only)."""
    edges = {}
    for base in ((INC,) if public_only else (INC, SRC)):
        for dp, _, fs in os.walk(base):
            for f in fs:
                if not f.endswith((".hpp", ".cpp", ".h")):
                    continue
                path = os.path.join(dp, f)
                src_mod = module_of(path)
                if src_mod is None or src_mod in SKIP_MODULES:
                    continue
                with open(path, encoding="utf-8", errors="ignore") as fh:
                    for line in fh:
                        m = INCLUDE_RE.match(line)
                        if not m:
                            continue
                        kind, inc = m.groups()
                        target = None
                        if inc.startswith("fuhglgraphics/"):
                            target = os.path.join(ROOT, "include", inc)
                        elif kind == '"':
                            target = os.path.normpath(os.path.join(dp, inc))
                            if not os.path.exists(target):
                                target = os.path.join(ROOT, "include", "fuhglgraphics", inc)
                        if not target:
                            continue
                        dst_mod = module_of(os.path.normpath(target))
                        if dst_mod and dst_mod != src_mod and dst_mod not in SKIP_MODULES:
                            rel = os.path.relpath(path, ROOT).replace(os.sep, "/")
                            edges.setdefault((src_mod, dst_mod), []).append((rel, inc))
    return edges


def graph(edges):
    g = {}
    for (a, b) in edges:
        g.setdefault(a, set()).add(b)
    return g


def two_cycles(g):
    return sorted({tuple(sorted((a, b))) for a in g for b in g[a] if a in g.get(b, ())})


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    ap.add_argument("--update", action="store_true")
    ap.add_argument("--dot", action="store_true")
    ap.add_argument("--report", action="store_true")
    ap.add_argument("--public", action="store_true",
                    help="with --report/--dot: only #includes of public headers (include/)")
    args = ap.parse_args()
    edges = scan(public_only=args.public and not args.update)
    g = graph(edges)

    if args.dot:
        print("digraph fuhglgraphics {\n  rankdir=LR;")
        for a in sorted(g):
            for b in sorted(g[a]):
                print(f'  "{a}" -> "{b}";')
        print("}")
        return 0
    if args.report:
        for a in sorted(g):
            print(f"{a:10s} -> {', '.join(sorted(g[a]))}")
        print("\nmutual (2-cycle) module pairs:", two_cycles(g) or "none")
        return 0
    if args.update:
        data = {"edges": {a: sorted(g[a]) for a in sorted(g)}}
        with open(BASELINE, "w", encoding="utf-8") as fh:
            json.dump(data, fh, indent=2)
            fh.write("\n")
        print(f"baseline updated: {sum(len(v) for v in g.values())} edges")
        return 0

    if not os.path.exists(BASELINE):
        print("tools/layering_baseline.json missing - run with --update", file=sys.stderr)
        return 2
    with open(BASELINE, encoding="utf-8") as fh:
        allowed = {a: set(b) for a, b in json.load(fh)["edges"].items()}
    bad = [(a, b) for (a, b) in sorted(edges) if b not in allowed.get(a, set())]
    if bad:
        print("New module dependencies that are not in tools/layering_baseline.json:")
        for a, b in bad:
            f, inc = edges[(a, b)][0]
            print(f"  {a} -> {b}   (e.g. {f}: #include {inc})")
        print("\nIf the edge is intended, justify it in docs/concepts/architecture.md and run\n"
              "  python3 tools/check_layering.py --update")
        return 1
    print(f"layering ok: {sum(len(v) for v in g.values())} module edges, all in the baseline")
    return 0


if __name__ == "__main__":
    sys.exit(main())
