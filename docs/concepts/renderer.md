# Renderer

`render::DeferredRenderer` turns a `SceneView` (draw items, lights, camera, environment) into an
LDR frame. It is a deferred PBR renderer whose whole frame — shadows, G-buffer and every post
effect — is one **render graph**.

## Why does it exist?

A world engine needs many lights, many effects and a way to see what they cost. Deferred shading
decouples geometry from lighting; the render graph makes the frame structure explicit so passes can
be skipped when their effect is off, intermediate textures can share memory, and every pass can be
timed.

## How it works

1. **Geometry → G-buffer.** One pass writes albedo, normal, metallic/roughness/AO (+ subsurface),
   HDR emissive, motion vectors, a material id and depth. Optional MSAA on the G-buffer; GPU skinning,
   parallax occlusion mapping and the simulation tint are handled in this pass.
2. **Shadows** are rendered before it: single map, cascaded (`enableCsmShadows`), a cube map for one
   point light (`enablePointShadow`), screen-space contact shadows; the filter is selectable
   (PCF 3×3, Poisson, PCSS, VSM — FuhGLCore's shadow kit).
3. **Lighting** reads the G-buffer: PBR with FuhGLCore lights, image-based lighting, SH light probes,
   SSAO/HBAO, subsurface wrap, wetness and weathering, the procedural sky for background pixels.
   Up to 64 lights use the UBO loop; `lighting.clusteredLights` switches to clustered shading
   (CPU binning, more than 64 lights).
4. **HDR chain** — each stage reads the previous HDR image and writes the next:
   GI → SSR → water → particles → fire → heat haze → glass → volumetric fog → bloom → lens flare.
5. **Resolve** — TAA (Halton jitter + motion vectors) → FSR1-style upscaling (internal
   `renderScale` < 1) → chromatic aberration → DoF → tonemap (ACES / Reinhard / Uncharted 2 /
   linear) → optional custom passes → comic look → present.

The exact pass order is the one in `src/render/deferred_renderer.cpp`; [Deferred renderer](../rendering/deferred-renderer.md)
lists it with the resource each pass reads and writes.

### Effects

`render::Effect` has 34 entries (`kEffectCount`). `renderer.setEffectEnabled(effect, on)` toggles
one; unsupported ones are refused with a warning (`effectSupported`, pure function of the GL
version). In a scene, effects live on nodes (`scene::Effects`, merged over all nodes per frame) and
are applied with `frame.effects.applyTo(renderer)`.

| Group | Effects |
| --- | --- |
| Geometry/shading | `Msaa`, `GpuSkinning`, `Decals`, `Subsurface`, `Weathering` |
| Lighting | `Shadows`, `CsmShadows`, `PointShadows`, `ContactShadows`, `Ibl`, `LightProbes`, `Ssao`, `Hbao`, `Gi` |
| Reflections/transparents | `Ssr`, `Water`, `Particles`, `Fire`, `HeatHaze`, `Glass` |
| Atmosphere | `Sky`, `Lightning`, `VolumetricFog`, `Wetness` |
| Post | `Bloom`, `LensFlare`, `Anamorphic`, `Taa`, `Upscale`, `ChromaticAberration`, `Dof`, `Tonemap`, `ComicLook` |
| Debug | `DebugHud` |

### Instanced content

`render::InstanceBatch` draws one mesh at many transforms with per-frame culling (GPU compute on
GL ≥ 4.3, CPU fallback) and optional LOD; `DeferredRenderer::setInstanceBatches()` takes them. The
[streamer](../world/streaming.md) and `Node::instancing` use it.

## Usage

```cpp
render::DeferredRenderer renderer;
renderer.create(1280, 720, /*msaa=*/0);       // needs a current GL ≥ 3.3 context
renderer.enableCsmShadows(2048, 4);
renderer.setRenderScale(0.75f);

scene::FrameData frame;
scene.fillFrame(frame, nullptr, 1280, 720);   // scene → SceneView + effects
frame.effects.applyTo(renderer);
renderer.render(frame.view, &frame.materialIds, &frame.castShadow);
// renderer.output() is the LDR frame
```

Step by step: [First render](../getting-started/first-render.md), [Tutorial 1](../tutorials/01-first-scene.md).

## Performance considerations

- Every pass is timed on the GPU (`GpuProfiler`); `renderer.postGraphInfo()` returns passes, order,
  resource sizes and VRAM estimates (editor Profiler tab, MCP `render_graph_info`).
- Lower `setRenderScale()` before dropping effects: the HDR chain runs at the internal resolution.
- Transient textures are aliased where lifetimes allow; shadow maps and the G-buffer stay dedicated.
- Effects that are off cost nothing: their passes are not executed.

## Limitations

- OpenGL only (3.3 core baseline; 4.3 for compute paths). There is no second backend, by decision —
  see [roadmap](../project/roadmap.md).
- The default light path ends at 64 lights; more needs the opt-in clustered lighting.
- Global illumination is a screen-space cone march (`Effect::Gi`) plus SH light probes; advanced GI
  and virtual shadow maps are deferred (status matrix in [developer/architecture.md](../developer/architecture.md)).

## Related systems

[Deferred renderer](../rendering/deferred-renderer.md) · [Lighting](../rendering/lighting.md) ·
[Post-processing](../rendering/post-processing.md) · [Render graph (developer)](../developer/render-graph.md) ·
[Materials](materials.md) · [Scene system](scene-system.md)

## Source / Implementation

`include/fuhglgraphics/render/deferred_renderer.hpp`, `render/effects.hpp`,
`src/render/deferred_renderer.cpp`, GLSL in `shaders/`, tests `test_render`, `test_postpass` and
the `gl_smoke_*` scenes.
