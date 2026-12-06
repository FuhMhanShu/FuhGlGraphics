# First render

The fastest way to see the engine work is one of the screenshot tools. They run headless and write a PNG.

```sh
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_scene_screenshot --out scene.png
```

`FUHGL_BACKEND=surfaceless` needs the EGL backend ([installation](installation.md)); on a desktop, omit it.
Exit code 2 means no GL context could be created.

| Tool | What it shows |
| --- | --- |
| `fuhglgraphics_scene_screenshot` | scene graph, PBR materials, instancing, lamps, shadows |
| `fuhglgraphics_water_screenshot` | Gerstner water with reflection and refraction |
| `fuhglgraphics_weather_screenshot --weather rain` | sky, clouds, fog and rain by weather state |
| `fuhglgraphics_worldgen_screenshot --mode world` | a generated world |

Each takes `--width`, `--height`, `--frames` and tool-specific flags (see the comment at the top of its
`main.cpp`). The same images are used throughout the docs and listed on the [showcase page](../showcase.md).

Next: [First scene](first-scene.md).
