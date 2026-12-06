#!/bin/sh
# Renders the five showcase demos (docs/showcase.md) headless into one directory.
#   tools/render_showcase.sh [build-dir] [out-dir]
# Needs a build with examples + tools and a GL context (on Linux: -DFUHGL_LINUX_BACKEND=EGL and Mesa;
# FUHGL_BACKEND=surfaceless is set when unset). Exit code 2 from a tool means "no GL context".
set -eu
BUILD="${1:-build}"
OUT="${2:-showcase_out}"
mkdir -p "$OUT"
: "${FUHGL_BACKEND:=surfaceless}"
export FUHGL_BACKEND

run() { # name, command...
    name="$1"; shift
    printf '%-16s' "$name"
    if "$@" >"$OUT/$name.log" 2>&1; then echo "ok"; else echo "FAILED (see $OUT/$name.log)"; fi
}

E="$BUILD/examples/fuhglgraphics"
run demo_renderer   "${E}_scene_screenshot" --out "$OUT/demo_renderer.png"
run demo_water      "${E}_water_screenshot" --out "$OUT/demo_water.png"
run demo_world      "${E}_worldgen_screenshot" --prefix "$OUT/demo_world" --mode world --seed 7
run demo_simulation "${E}_worldgen_screenshot" --prefix "$OUT/demo_simulation" --mode wildfire --live-sim
run demo_editor     "$BUILD/tools/editor/fuhglgraphics_editor" --screenshot "$OUT/demo_editor.png" --frames 30
echo "images in $OUT/ (demo_world and demo_simulation write several files with that prefix)"
