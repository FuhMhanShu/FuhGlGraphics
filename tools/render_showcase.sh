#!/bin/sh
# Renders the complete showcase (docs/showcase.md) headless: ONE seed, from generation to AI control.
#   tools/render_showcase.sh [build-dir] [out-dir] [seed]
# Then pick, compress and animate the results into docs/images/showcase/:
#   python3 tools/make_showcase_media.py [out-dir] [docs/images/showcase]
#
# Needs a build with examples + tools and a GL context (on Linux: -DFUHGL_LINUX_BACKEND=EGL and Mesa;
# FUHGL_BACKEND=surfaceless is set when unset). Exit code 2 from a tool means "no GL context".
# Software rendering (Mesa llvmpipe) is enough; the full run takes about 25 minutes on two cores.
set -eu
BUILD="${1:-build}"
OUT="${2:-showcase_out}"
SEED="${3:-1337}"
mkdir -p "$OUT"
: "${FUHGL_BACKEND:=surfaceless}"
export FUHGL_BACKEND
SIZE="--width 1600 --height 900"

run() { # name, command...
    name="$1"; shift
    printf '%-14s' "$name"
    if "$@" >"$OUT/$name.log" 2>&1; then echo "ok"; else echo "FAILED (see $OUT/$name.log)"; fi
}

E="$BUILD/examples/fuhglgraphics"
W="${E}_worldgen_screenshot"
# 01 Generate: the finished world (map, panorama, gate, landmark, castle, village, meadow) ...
run world       "$W" --prefix "$OUT/world" --mode world --seed "$SEED" --era medieval $SIZE
# ... and the same seed after every pipeline stage (the stage hashes are printed to stages.log)
run stages      "$W" --prefix "$OUT/stages" --mode stages --seed "$SEED" --era medieval $SIZE
# 02 Simulate: weather over the world, and a dry storm that becomes a wildfire (five frames, one camera)
run day         "$W" --prefix "$OUT/day" --mode daycycle --seed "$SEED" --era medieval $SIZE
run rain        "$W" --prefix "$OUT/rain" --mode rain --seed "$SEED" --era medieval $SIZE
run fire        "$W" --prefix "$OUT/fire" --mode firestory --seed "$SEED" $SIZE
# 03 Render / 04 Water
run renderer    "${E}_scene_screenshot" --out "$OUT/renderer.png" $SIZE
run water       "${E}_water_screenshot" --out "$OUT/water.png" $SIZE
run sea         "${E}_sea_state_screenshot" --out "$OUT/sea_beaufort9.png" --beaufort 9 $SIZE
# 05 Edit / 06 Control: a console session = the tool calls an MCP client makes, then the result
run editor      "$BUILD/tools/editor/fuhglgraphics_editor" --screenshot "$OUT/editor_console.png" $SIZE --frames 12 --tab 5 \
    --console 'scene_add_shape {"shape":"sphere","name":"ball","radius":0.8,"translation":[0,0.9,2]}' \
    --console 'scene_set_material {"name":"ball","albedo":[0.9,0.15,0.1],"metallic":0.9,"roughness":0.25}' \
    --console 'scene_add_light {"type":"point","name":"lamp","translation":[-2,1.8,1],"color":[0.3,0.5,1.0],"intensity":40,"range":8}' \
    --console 'command_log {}'
echo "raw images + logs in $OUT/ (world, stages, day, rain, fire write several files with their prefix)"
