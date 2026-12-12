# Deferred renderer

`render::DeferredRenderer` draws a frame in two halves: geometry is written once into a G-buffer,
then lighting and all post effects run per pixel on that buffer, as passes of one render graph.
*(History: G3.)*

![G3 deferred render](../images/g3_deferred_1280x720.png)

## Why does it exist?

Many lights and many screen-space effects (SSAO, SSR, GI, volumetrics, decals, wetness) all need
per-pixel position, normal and material. A G-buffer provides that once, and the render graph makes
the cost of each step visible and removable.

## How it works

### G-buffer

| Attachment | Format | Content |
| --- | --- | --- |
| `gAlbedo` | RGBA8 | albedo |
| `gNormal` | RGBA8 | encoded normal |
| `gPbr` | RGBA8 | metallic, roughness, AO, subsurface (`.a`) |
| `gEmissive` | RGBA16F | HDR emission |
| `gMotion` | RG16F | screen-space motion vectors (TAA) |
| `gMatId` | RGBA8 | material id (decals, weathering gate) |
| `gDepth` | D24 | depth |

### Pass order (as declared in `src/render/deferred_renderer.cpp`)

| Pass | Reads | Writes | Effect |
| --- | --- | --- | --- |
| `reflection` | — | `refl` | planar reflection for water |
| `shadows` | — | `shadowMaps` | shadow maps |
| `gbuffer` | `shadowMaps` | G-buffer | — |
| `ssao` / `hbao` | `gNormal`, `gDepth` | `ssao` / `hbao` | `Ssao` / `Hbao` |
| `lighting` | G-buffer, `ssao`, `hbao` | `hdr` | PBR, IBL, probes, sky, wetness, weathering |
| `gi` | `hdr`, G-buffer | `hdrG` | `Gi` |
| `ssr` | `hdrG`, … | `hdrS` | `Ssr` |
| `water` | `hdrS`, `gDepth`, `refl` | `hdrW` | `Water` |
| `particles` | `hdrW` | `hdrP` | `Particles` |
| `fire`, `haze` | `hdrP` → | `hdrFi` → `hdrH` | `Fire`, `HeatHaze` |
| `glass` | `hdrH` | `hdrGl` | `Glass` |
| `volumetric` | `hdrGl` | `hdrV` | `VolumetricFog` |
| `bloom`, `flare` | `hdrV` → | `hdrB` → `hdrF` | `Bloom`, `LensFlare`/`Anamorphic` |
| `taa` | `hdrF`, `gMotion`, history | `taa` | `Taa` |
| `upscale`, `ca`, `dof` | → | `up`, `ca`, `dof` | `Upscale`, `ChromaticAberration`, `Dof` |
| `tonemap` | `dof` | `ldr` | `Tonemap` |
| *custom passes* | `@chain` | own outputs | `addPostPass` |
| `comic`, `present` | chain | `comic`, `output()` | `ComicLook` |

Shadows, the planar reflection and the G-buffer are *self-targeted* passes of the same graph, so
they are ordered, culled and timed like the post chain. The debug HUD is drawn after the graph.

### Capability gating

Every shader is GLSL 330. `effectSupported(effect, glMajor, glMinor)` is a pure function; GPU
skinning, occlusion culling and voxel GI need GL 4.3, everything else 3.3. A refused effect prints a warning and is disabled.

## Usage

```cpp
render::DeferredRenderer renderer;
renderer.create(1280, 720, /*msaaSamples=*/0);
renderer.enableCsmShadows(2048, 4);
renderer.setRenderScale(0.75f);                                 // render at 75 %, upscale
renderer.setEffectEnabled(render::Effect::Ssao, true);
renderer.render(sceneView, &materialIds, &castShadow);          // fuhgl::render::SceneView
// renderer.output(): LDR frame; texAlbedo()/texNormal()/texDepth()/hdrTexture() for inspection
```

## Example

[Tutorial G3](../en/tutorials/g3_deferred_renderer.md) · [Journey 1: Render your first scene](../tutorials/01-first-scene.md) ·
`fuhglgraphics_screenshot` / `fuhglgraphics_scene_screenshot`.

## Performance considerations

`renderScale < 1` shrinks the whole HDR chain. `postGraphInfo()` reports per-pass CPU/GPU time and
VRAM; see [profiling](../developer/profiling.md). MSAA multiplies G-buffer memory — prefer TAA.

## Limitations

OpenGL only; one renderer. Effects are combined on a fixed pass order, so a new effect that must run
between two existing ones needs a change in the renderer (or a custom post pass after the tonemap).

## Related systems

[Lighting](lighting.md) · [Shadows](shadows.md) · [Temporal effects](temporal-effects.md) ·
[Reflections](reflections.md) · [Post-processing](post-processing.md) · [GPU culling](gpu-culling.md) · [Characters](characters.md) · [Voxel GI](voxel-gi.md) · [Photogrammetry assets](photogrammetry.md) ·
[Render graph (developer)](../developer/render-graph.md)

## Source / Implementation

`include/fuhglgraphics/render/deferred_renderer.hpp`, `render/gbuffer.hpp`, `render/effects.hpp`,
`src/render/deferred_renderer.cpp`, `shaders/deferred/`.
