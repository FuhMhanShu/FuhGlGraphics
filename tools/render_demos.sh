#!/bin/sh
# Renders EVERY tech demo in examples/ once, headless, and measures how long each one takes.
#   tools/render_demos.sh [build-dir] [out-dir]
# Writes the PNGs and one log per demo into out-dir, plus out-dir/timings.tsv
# (demo, status, wall seconds, files written). The [demo] lines in the logs come from
# examples/screenshot/png_writer.hpp (path, size, KB, seconds since the process started).
#
# The command lines are the canonical ones from docs/demos.md (the tech-demo gallery).
# Needs a build with examples + tools and a GL context (on Linux: -DFUHGL_LINUX_BACKEND=EGL and
# Mesa; FUHGL_BACKEND=surfaceless is set when unset). Exit code 2 from a tool means "no GL context".
# Software rendering (Mesa llvmpipe) is enough. Optional: the glTF demo needs a model, set
# GLTF_MODEL=/path/to/model.glb (CI uses the Kenney pirate ship, see .github/workflows/ci.yml).
# Afterwards: python3 docs/compress_png.py --lossy out-dir   (before copying anything into docs/images)
set -u
BUILD="${1:-build}"
OUT="${2:-demo_out}"
mkdir -p "$OUT"
: "${FUHGL_BACKEND:=surfaceless}"
export FUHGL_BACKEND
TSV="$OUT/timings.tsv"
printf 'demo\tstatus\tseconds\tfiles\n' >"$TSV"
E="$BUILD/examples/fuhglgraphics"

now() { date +%s.%N; }
run() { # name, command...
    name="$1"; shift
    printf '%-26s' "$name"
    t0=$(now)
    if "$@" >"$OUT/$name.log" 2>&1; then st=ok; else st="FAILED($?)"; fi
    t1=$(now)
    secs=$(awk -v a="$t0" -v b="$t1" 'BEGIN { printf "%.1f", b - a }')
    files=$(grep -c '^\[demo\] wrote' "$OUT/$name.log")
    printf '%s\t%s\t%s\t%s\n' "$name" "$st" "$secs" "$files" >>"$TSV"
    printf '%-10s %6ss  %s file(s)\n' "$st" "$secs" "$files"
}
O="$OUT"
HD="--width 1280 --height 720"

# --- Renderer core ---------------------------------------------------------------------------
run screenshot          "${E}_screenshot" --out "$O/g3_deferred.png" $HD --frames 24
run scene               "${E}_scene_screenshot" --out "$O/g9_scene_graph.png" $HD --frames 24
run landscape           "${E}_landscape_screenshot" --out "$O/g9_landscape.png" $HD --frames 24
run landscape_pcss      "${E}_landscape_screenshot" --out "$O/g9_landscape_pcss.png" $HD --frames 24 --shadow-filter pcss --light-size 0.8 --point-shadows --contact-shadows
run probes              "${E}_probes_screenshot" --out "$O/g7_probes_on.png" $HD --frames 16
run decals              "${E}_decals_screenshot" --out "$O/g8_decals_on.png" $HD --frames 16
run ssao                "${E}_ssao_screenshot" --out "$O/g15_ssao_on.png" $HD --frames 16
run ssr                 "${E}_ssr_screenshot" --out "$O/g16_ssr_on.png" $HD --frames 16
run voxel_gi            "${E}_voxel_gi_screenshot" --prefix "$O/p7_voxel_gi"
run atmosphere          "${E}_atmosphere_screenshot" --prefix "$O/p3_atmosphere"
run surface_layers      "${E}_surface_layers_screenshot" --prefix "$O/p2_surface"
run parallax_house      "${E}_parallax_house_screenshot" --prefix "$O/parallax_house"
# --- Post-processing ---------------------------------------------------------------------------
run bloom               "${E}_bloom_screenshot" --out "$O/g17_bloom_on.png" $HD --frames 16
run dof                 "${E}_dof_screenshot" --out "$O/g10_dof_on.png" $HD --frames 16 --focus 9
run tonemap             "${E}_tonemap_screenshot" --prefix "$O/g23_tonemap"
run comic               "${E}_comic_screenshot" --out "$O/g40_comic_on.png" $HD --frames 16
run postfx              "${E}_postfx_screenshot" --prefix "$O/postfx"
run postfx2             "${E}_postfx2_screenshot" --prefix "$O/postfx2"
# --- Volumetrics, weather, water, fire, glass --------------------------------------------------
run volumetric          "${E}_volumetric_screenshot" --prefix "$O/g21_volumetric"
run wetness             "${E}_wetness_screenshot" --prefix "$O/g22_wetness"
run weather_storm       "${E}_weather_screenshot" --out "$O/g38_weather_storm.png" --weather storm
run particles           "${E}_particles_screenshot" --out "$O/g5_particles_fire.png" --kind fire $HD --frames 24
run water               "${E}_water_screenshot" --out "$O/g13_water.png" $HD
run sea_state           "${E}_sea_state_screenshot" --out "$O/g43_sea_beaufort9.png" --beaufort 9 $HD
run river               "${E}_river_screenshot" --prefix "$O/river" --shot all
run zombie_cave         "${E}_zombie_cave_screenshot" --prefix "$O/g44_zombie_cave"
run cave                "${E}_cave_screenshot" --prefix "$O/g36_cave"
run sunrise             "${E}_sunrise_screenshot" --prefix "$O/sunrise"
# --- Scene, assets, animation, UI -------------------------------------------------------------
if [ -n "${GLTF_MODEL:-}" ]; then
run gltf                "${E}_gltf_demo" --model "$GLTF_MODEL" --out "$O/g4_gltf.png" $HD --frames 24
fi
run animation           "${E}_animation_screenshot" --out "$O/g6_animation_bend.png" --time 0.55 $HD --frames 16
run gpu_skinning        "${E}_gpu_skinning_screenshot" --out "$O/g14_gpu_skinning_on.png" $HD --frames 16 --bend 1.05
run picking             "${E}_picking_screenshot" --out "$O/g18_picking_marker.png" $HD
run serialization       "${E}_serialization_screenshot" --prefix "$O/g19_serialization"
run ui                  "${E}_ui_screenshot" --out "$O/g41_ui.png" $HD
run scan_asset          "${E}_scan_asset_screenshot" --prefix "$O/p8_scan"
# --- Procedural building blocks -----------------------------------------------------------------
run noise               "${E}_noise_screenshot" --prefix "$O/g24_noise"
run marching_cubes      "${E}_marching_cubes_screenshot" --prefix "$O/g25_marching_cubes"
run lsystem             "${E}_lsystem_screenshot" --prefix "$O/g26_lsystem"
run wfc                 "${E}_wfc_screenshot" --prefix "$O/g27_wfc"
run voronoi             "${E}_voronoi_screenshot" --prefix "$O/g28_voronoi"
run mandelbulb          "${E}_mandelbulb_screenshot" --prefix "$O/g29_mandelbulb"
run terrain             "${E}_terrain_screenshot" --prefix "$O/g20_terrain"
run vegetation          "${E}_vegetation_screenshot" --prefix "$O/p4_vegetation"
run vegetation_showcase "${E}_vegetation_showcase" --prefix "$O/g37_vegetation"
# --- Worlds ---------------------------------------------------------------------------------------
run worldgen_stages     "${E}_worldgen_screenshot" --prefix "$O/stages" --mode stages --seed 1337 --era medieval
run worldgen_world      "${E}_worldgen_screenshot" --prefix "$O/world" --mode world --seed 1337 --era medieval
run worldgen_fire      "${E}_worldgen_screenshot" --prefix "$O/fire" --mode firestory --seed 1337
run grown_village       "${E}_grown_world_screenshot" --scene village --view street --out "$O/pa3_village_street.png"
run grown_cave          "${E}_grown_world_screenshot" --scene cave --out "$O/pa3_cave.png"
# --- Game content: levels and props ---------------------------------------------------------------
run dungeon_level       "${E}_dungeon_level_screenshot" --era medieval --out "$O/pa1b_medieval_level.png"
run cave_level          "${E}_cave_level_screenshot" --era medieval --out "$O/pa1c_medieval_level.png"
run game_assets         "${E}_game_assets_screenshot" --out "$O/pa_game_assets.png"
run props_lineup        "${E}_medieval_props_screenshot" --mode lineup --era medieval --out "$O/pa2b_medieval_lineup.png"
# --- Characters and creatures -------------------------------------------------------------------
run character           "${E}_character_screenshot" "$O/character"
run character_cloth     "${E}_character_cloth_screenshot" --prefix "$O/p6_character"
run creature            "${E}_creature_screenshot" --prefix "$O/g30_creature"
run creature_showcase   "${E}_creature_showcase" --prefix "$O/g32_creature_showcase"
run creature_lineup     "${E}_creature_lineup" --prefix "$O/g32_lineup"
# --- Everything at once ---------------------------------------------------------------------------
run apocalypse          "${E}_apocalypse_showcase" --out "$O/apocalypse.png" --width 1920 --height 1080
run milmesgrund         "${E}_milmesgrund_demo" --prefix "$O/milmesgrund" --only nacht --width 1280 --height 720 --frames 10
# --- Editor (console session = the tool calls an MCP client makes) ---------------------------------
run editor              "$BUILD/tools/editor/fuhglgraphics_editor" --screenshot "$O/editor_console.png" $HD --frames 12 --tab 5 \
    --console 'scene_add_shape {"shape":"sphere","name":"ball","radius":0.8,"translation":[0,0.9,2]}' \
    --console 'scene_set_material {"name":"ball","albedo":[0.9,0.15,0.1],"metallic":0.9,"roughness":0.25}' \
    --console 'command_log {}'
echo "PNGs + logs in $OUT/, timings in $TSV"
