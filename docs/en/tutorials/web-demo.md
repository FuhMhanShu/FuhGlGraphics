# Web demo (W3b): FuhGlGraphics in the browser

`examples/web_demo` renders the G3 demo scene (terrain, PBR props, sunset sky + IBL, sun with
CSM shadows, point lights, TAA + tonemapping) in the browser with WebGL 2. It uses the same
`render::DeferredRenderer` and the same scene code as the native screenshot tool
(`examples/screenshot/demo_scene.hpp`). The browser window and GL loader come from FuhGLCore's
web SDK (Core W3a); FuhGlGraphics adds no browser code to the library.

![G3 demo scene in Chromium (WebGL 2)](../../images/web_demo_webgl2.png)

## Build

Requires the Emscripten SDK (CI pins 4.0.10).

```bash
source /path/to/emsdk/emsdk_env.sh
emcmake cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release
cmake --build build-web --parallel
python3 -m http.server 8000 --directory build-web/examples/web_demo
# open http://127.0.0.1:8000/fuhglgraphics_web_demo.html
```

Under Emscripten only the library and `examples/web_demo` are built; unit tests and tools stay
native. The browser smoke test is `tests/web/demo-smoke.mjs` (Playwright, workflow
`.github/workflows/web.yml`). It needs the page served at `http://127.0.0.1:8000/` and fails on
any WebGL error in the console.

## Pinned FuhGLCore revision

The web build fetches FuhGLCore at `FUHGLGRAPHICS_FUHGLCORE_WEB_GIT_TAG` (a tested commit with
the web SDK). Native builds keep using `FUHGLGRAPHICS_FUHGLCORE_GIT_TAG`. To move the pin forward:
build and run the smoke test against the new commit, then change the cache default in
`CMakeLists.txt`. Override it for one build with `-DFUHGLGRAPHICS_FUHGLCORE_WEB_GIT_TAG=<sha>`.
The current pin lives on a FuhGLCore branch that is not merged yet; move it to the merge commit
once the web SDK is on `main`.

## What the page checks

At frame 16 the demo checks the image: mean luminance > 40, less than 10 % black pixels, and sky
present. It writes the result to `document.documentElement.dataset` (`result`, `api`, `glError`,
`meanLum`, `sky`, `firstImageMs`, `frames`, `gbufferPasses`, `decalPixels`). After that the camera
orbits the scene. A red decal on the terrain checks the decal pass (`decalPixels` counts its
colour in the G-buffer albedo).

## WG1: devices with four draw buffers

The G-buffer has six colour targets. WebGL 2 only guarantees four draw buffers and colour
attachments. When the device reports fewer than six (`GL_MAX_DRAW_BUFFERS`,
`GL_MAX_COLOR_ATTACHMENTS`), the renderer draws the geometry twice: pass 0 writes albedo, normal,
PBR and emissive; pass 1 writes motion and material ID into a second framebuffer, with the depth
test against pass 0 and no depth writes. MSAA is off on this path. All later passes read the same
textures as before, so the image is identical (`tests/gl_smoke_gbuffer_split.cpp` compares both
paths: image, material IDs and motion match exactly).

- Force the fallback: `renderer.setMaxGBufferDrawBuffers(4)` before `create()`, or `?gbuffer=4`
  in the web demo URL. `renderer.gBufferPasses()` reports 1 or 2.
- Cost: the fallback draws the geometry twice (vertex work and fragment shading of pass 1).
- Float render targets: GLES / WebGL 2 need `EXT_color_buffer_float`. Without it `create()` fails
  and `createError()` says why; the web demo then shows "unsupported".
- Decals read albedo, normal and depth while writing albedo and normal. On GLES / WebGL and on the
  fallback they read copies (`glBlitFramebuffer`) instead, because WebGL drops draws that read and
  write the same texture.

Local result in headless Chromium (SwiftShader): mean luminance 179, sky RGB 111/165/211, first
checked image after about 9 s, no WebGL errors. On a real GPU the first image is much faster.

## WG1b: reference scenes

`examples/web_scenes` renders four reference scenes with the same renderer; `?scene=` picks one
(`terrain`, `dungeon`, `character`, `props`), `&gbuffer=4` adds the WG1a fallback.

![WebGL 2 reference scenes: terrain, dungeon, character, props](../../images/web_scenes_webgl2.png)

| Scene | Content | What the page checks |
| --- | --- | --- |
| `terrain` | G20 `TerrainComponent` with four LOD levels, crates, 600 rocks in an `InstanceBatch`, CSM sun | rocks use the CPU culling path (no compute shaders in WebGL 2) and only part of them is drawn (`visibleInstances`), `lodLevel` |
| `dungeon` | `generateDungeonLevel` (six rooms): floors, walls, trim, period props, 26 lights (clustered lighting) | props present, `items`, `lights` |
| `character` | generated human (`humangen`, hair) walking in place: gait pose, rig, `anim::skinMeshCpu` every frame | the skinned mesh moves (`skinDelta` > 5 cm) |
| `props` | eight generated medieval props with their light hints, CSM sun | at least six props |

Every scene also checks the mean luminance, the geometry coverage (pixels with a material ID in the
G-buffer) and GL errors. `tests/web/scenes-smoke.mjs` runs all four scenes on both G-buffer paths
and fails on any WebGL error in the console or a black canvas.

Local result in headless Chromium (SwiftShader), same values on both G-buffer paths:

| Scene | Build | First checked image | Coverage | Scene values |
| --- | --- | --- | --- | --- |
| terrain | 0.2 s | 6.6 s | 68 % | 325 of 600 rocks visible, LOD 0 |
| dungeon | 0.2 s | 6.5 s | 31 % | 217 draw items, 26 lights |
| character | 2.7 s | 9.3 s | 53 % | 54 558 vertices, skinDelta 0.49 m |
| props | 0.1 s | 5.9 s | 64 % | 8 props, 3 lights |

The character build (marching-cubes surface, skin weights) is the slowest step in WebAssembly.
Particles keep their CPU path (G5, native `gl_smoke_particles`); they are not part of these scenes.

## Fixes found by the browser port

WebGL is stricter than desktop GL. The port found three issues that are fixed in the renderer
for all platforms:

| Problem | Fix |
| --- | --- |
| G-buffer pass drew nothing: textures from the previous frame were still bound to sampler units while attached to the G-buffer FBO (WebGL feedback loop) | `releaseTextureUnits2D()` unbinds the 2D units before the G-buffer pass |
| All effects were off: `gl::version()` is 0.0 on ES/WebGL | `effectGlLevel()` treats ES 3.0+ (WebGL 2) as GL 3.3 for effect gating; `effectSupported(e, DeviceInfo)` uses the API when it is ES |
| Dummy shadow cube map rejected: `DEPTH_COMPONENT24` with `GL_FLOAT` | upload type `GL_UNSIGNED_INT` |
| Decals sampled the G-buffer they wrote to (WebGL feedback loop) | read copies on GLES / WebGL (WG1) |

GPU skinning (needs GL 4.3) stays off in the browser; the renderer prints one warning for it.
