# GPU culling (P5)

Instance batches (`render::InstanceBatch`) are culled on the GPU and drawn with one indirect
draw per LOD level. Two optional effects cut more work: Hi-Z occlusion culling and shadow
caster culling. Both are off by default.

## Why does it exist?

Large outdoor scenes draw thousands of trees, rocks and props. Frustum culling alone still draws
everything behind a hill, a wall or a house, and the shadow pass draws every caster, also those
whose shadow never reaches the screen.

## How it works

### GpuInstanceCuller

`render::GpuInstanceCuller` (`render/gpu_culling.hpp`, shader `deferred/cull_instances.comp`)
runs one compute dispatch per batch level:

1. World bounding sphere per instance (model × local sphere, radius × largest axis scale).
2. Frustum test (6 planes) and camera distance band `[min, max)` (LOD levels, impostor band).
3. Optional Hi-Z occlusion test (below).
4. The visible model matrices are compacted into an SSBO. The same buffer is the divisor-1
   instance attribute buffer (locations 4..7). An atomic counter writes the instance count of a
   `glDraw*Indirect` command.

It has the same frustum and band rules as FuhGLCore's `GpuCuller` (F34/F49), so with occlusion
off the frames are unchanged. It lives in FuhGlGraphics, so no newer FuhGLCore is needed.
GL ≥ 4.3; below that, batches use the CPU path (no occlusion).

### Hi-Z occlusion culling (`Effect::OcclusionCulling`)

In the G-buffer pass, after the regular draw items and before the batches are culled:

1. `HiZPyramid::build` copies the G-buffer depth into an R32F mip chain (`deferred/hiz_build.comp`).
   Each level holds the **maximum** (farthest) depth of the texels it covers. With odd sizes the
   last texel also covers the extra row or column, so the pyramid stays conservative.
2. For each instance that passes the frustum test, the 8 corners of the sphere's bounding box are
   projected. A corner behind the camera or a box that reaches the near plane → visible.
3. The screen rectangle picks the first mip level where it spans at most 2×2 texels. The max
   depth of those texels is compared with the box's nearest depth: if the instance is farther
   than every occluder there, it is culled.

Occluders are the regular draw items (terrain, buildings, walls). Batch instances do not occlude
each other. Needs GL 4.3 and no MSAA (the depth must be a single-sample texture). The test is
conservative: it never removes a visible instance, so the frame does not change.

### Shadow caster culling (`Effect::ShadowCulling`)

Before the shadow pass, each batch keeps in its shadow instance data only the instances whose
shadow can reach the camera frustum. The sphere is swept along the light's travel direction. A
frustum plane rejects it when the sphere is fully outside that plane and the sweep does not move
toward it (`dot(n, lightDir) <= 0`). The set is re-uploaded only when it changes.

It is used for the directional shadow (CSM or single map). Point and spot shadows and the planar
water reflection keep all casters. Runs on the CPU and works for both batch paths.

With cascades (`enableCsmShadows()`) the choice is made again for each cascade: items, batch instances and the places of merged crowds
are tested against its light view. What fails would have been clipped anyway. Batches cast with the LOD level shown at the near end of the
cascade. These settings go further and may change the picture a little; both are 0 by default:

| Setting | Effect |
|---|---|
| `shadowMinTexels` | casters smaller than this on the map are left out |
| `shadowLodBias` | batches cast with a level this much coarser, also in lamp shadows |

A single point-light cube shadow (`enablePointShadows()`) needs all casters and switches the choice per cascade off.

### Items outside the view (`cullItems`)

`Scene::fillFrame()` hands over everything, because objects outside the picture can throw shadows into it. The G-buffer pass skips items
whose bounding sphere misses the view. Items with a skin, instances or an own shader are always drawn.

## Usage

```cpp
renderer.setEffectEnabled(render::Effect::OcclusionCulling, true); // GL 4.3, msaa 0
renderer.setEffectEnabled(render::Effect::ShadowCulling, true);
// statistics
batch.visibleCount();   // instances drawn (GPU path: reads back, synchronizes)
batch.occludedCount();  // instances removed by Hi-Z
renderer.profiler().latest().counters.shadowBatchInstances;
```

In a scene: the effect names are `"occlusion culling"` and `"shadow culling"` (effect list, HUD, MCP).

## Crowds: `scene::ItemBatcher`

An `InstanceBatch` suits things that stand still. Figures that walk, change their animation mesh every few frames and come and go are
ordinary nodes, each one a draw call per pass. `scene::ItemBatcher` (`scene/item_batcher.hpp`) merges them per frame:

```cpp
scene.fillFrame(frame, &camera, width, height);
frame.view.lodEnabled = true;             // decides which mesh an item uses
batcher.merge(frame, camera.eye());       // before the renderer
renderer.setItemPlaces(&batcher.places()); // optional: shadow maps draw only the figures within reach
renderer.render(frame.view, &frame.materialIds, &frame.castShadow);
```

Items with the same mesh (after the LOD choice) and the same look become one item with instances, for the picture and all shadow passes.
It works from GL 3.3 on. Items with GPU skinning, an own shader or instances of their own stay alone, and so does a mesh that appears with
two different looks in one frame, because a mesh holds only one set of instances. Call `clear()` to draw the meshes without merging again.

## Performance considerations

The Hi-Z build is one small compute dispatch per mip level at internal resolution. It is only
built when at least one batch uses the GPU path. Read-backs (`visibleCount`, `occludedCount`) stall
the GPU; use them only in tests and tools.

## Limitations

- Only the regular draw items occlude; a dense forest does not hide the trees behind it.
- No occlusion with MSAA or on the CPU path.
- Shadow culling does not truncate the frustum to the shadow distance (conservative).

## Verification

- `fuhglgraphics_tests` (`tests/test_gpu_culling.cpp`): CPU twins `hizBuildCpu`,
  `hizSphereVisible`, `InstanceBatch::cullShadowSpheres`.
- `fuhglgraphics_gl_smoke_culling`: GPU pyramid = CPU pyramid on every level, GPU counts = CPU
  reference, a wall hides 1196 of 1431 instances with the same frame, shadow culling submits fewer
  casters with the same frame.

- `fuhglgraphics_gl_smoke_item_batcher`: 61 items become 7, no pixel differs.

## Source / Implementation

`include/fuhglgraphics/render/gpu_culling.hpp`, `src/render/gpu_culling.cpp`,
`shaders/deferred/cull_instances.comp`, `shaders/deferred/hiz_build.comp`,
`src/render/instance_batch.cpp`, `src/scene/item_batcher.cpp`, `src/render/deferred_renderer.cpp`.
