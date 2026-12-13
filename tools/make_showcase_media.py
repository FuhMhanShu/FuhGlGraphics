#!/usr/bin/env python3
"""Turns the raw output of tools/render_showcase.sh into the curated showcase media.

    python3 tools/make_showcase_media.py [raw-dir] [dest-dir]      (defaults: showcase_out, docs/images/showcase)

* copies the frames used by README.md / docs/showcase.md under stable names,
* re-compresses every PNG (docs/compress_png.py --lossy: 256-colour palette; showcase images are no CI references),
* builds two GIFs from the real frames (needs Pillow: pip install pillow; skipped without it):
  generate.gif (the six pipeline stages) and wildfire.gif (the five fire frames).
No frame is synthesized: a GIF is a slideshow of the PNGs that the tools rendered.
"""
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
raw = Path(sys.argv[1] if len(sys.argv) > 1 else "showcase_out")
dest = Path(sys.argv[2] if len(sys.argv) > 2 else ROOT / "docs/images/showcase")

PICK = {
    "hero.png": "world_world_castle.png",
    "world_panorama.png": "world_panorama.png",
    "world_gate.png": "world_world_gate.png",
    "world_village.png": "world_world_village.png",
    "stage_1_terrain.png": "stages_stage_1_terrain.png",
    "stage_2_hydrology.png": "stages_stage_2_hydrology.png",
    "stage_3_climate.png": "stages_stage_3_climate.png",
    "stage_4_settlements.png": "stages_stage_4_settlements.png",
    "stage_5_vegetation.png": "stages_stage_5_vegetation.png",
    "stage_6_life.png": "stages_stage_6_life.png",
    "day_dawn.png": "day_daycycle_dawn.png",
    "day_noon.png": "day_daycycle_noon.png",
    "day_sunset.png": "day_daycycle_sunset.png",
    "day_night.png": "day_daycycle_night.png",
    "rain_street.png": "rain_rain_street.png",
    "rain_storm.png": "rain_rain_storm.png",
    "fire_1_spring.png": "fire_fire_1_spring.png",
    "fire_2_storm.png": "fire_fire_2_storm.png",
    "fire_3_ignition.png": "fire_fire_3_ignition.png",
    "fire_4_wildfire.png": "fire_fire_4_wildfire.png",
    "fire_5_aftermath.png": "fire_fire_5_aftermath.png",
    "renderer.png": "renderer.png",
    "water.png": "water.png",
    "sea_beaufort9.png": "sea_beaufort9.png",
    "editor_console.png": "editor_console.png",
}
GIFS = {
    "generate.gif": ["stage_1_terrain", "stage_2_hydrology", "stage_3_climate", "stage_4_settlements", "stage_5_vegetation", "stage_6_life"],
    "wildfire.gif": ["fire_1_spring", "fire_2_storm", "fire_3_ignition", "fire_4_wildfire", "fire_5_aftermath"],
}

dest.mkdir(parents=True, exist_ok=True)
missing = [src for src in PICK.values() if not (raw / src).exists()]
if missing:
    sys.exit("missing raw images: " + ", ".join(missing))
for name, src in PICK.items():
    shutil.copyfile(raw / src, dest / name)
subprocess.check_call([sys.executable, str(ROOT / "docs/compress_png.py"), "--lossy", str(dest)])

try:
    from PIL import Image
except ImportError:
    print("Pillow not installed: GIFs skipped (pip install pillow)")
    sys.exit(0)
for gif, frames in GIFS.items():
    imgs = []
    for f in frames:
        im = Image.open(dest / (f + ".png")).convert("RGB")
        imgs.append(im.resize((960, 540), Image.LANCZOS).quantize(colors=128, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE))
    hold = [1200] * (len(imgs) - 1) + [2400]
    imgs[0].save(dest / gif, save_all=True, append_images=imgs[1:], duration=hold, loop=0, optimize=True)
    print(f"{gif}: {len(imgs)} frames, {(dest / gif).stat().st_size // 1024} KiB")
