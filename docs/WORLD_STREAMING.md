# World streaming (G42 + C3a/C3c)

Status: terrain, vegetation, props and buildings are streamed; **cities (`PlacedCity`,
city-local meshes) are not streamed yet** — attach them as before (see the end of this
document).

`world::WorldStreamer` (`include/fuhglgraphics/world/streaming.hpp`) keeps large
`procedural::generateWorld()` worlds fluid: only the chunks around the camera live on the GPU,
everything is built on worker threads, and every chunk carries LOD levels.

## Opt-in streaming quality knobs (`StreamParams`, C3a/C3c)

| Parameter | Default | Effect |
|---|---|---|
| `uploadBudgetMs` | 0 (off) | chunks are uploaded one LOD level per step until the GL-thread budget is spent; a chunk is attached to the scene only when complete (no partial pop-in). Worst `update()` frame: 19 → 9 ms in the reference world. |
| `cacheBytes` | 0 (off) | CPU data of resident chunks is kept and moved into an LRU region cache on unload; re-entering a chunk skips the worker rebuild. Reference: return visit 883 → 195 ms (8 of 10 chunks from cache). |
| `instancedVegetation` | false | prototype plants (set `WorldGenParams::vegetationVariants`) are no longer baked into the chunk meshes; the streamer keeps one culled LOD `InstanceBatch` per prototype over all resident chunks (`instanceBatches()` → `DeferredRenderer::setInstanceBatches()`, `setBatchSetup()` for materials). `buildChunk` 395 ms/25.8 MiB → 2 ms/0.3 MiB; settle after a camera jump 869 → 21–35 ms. |

Telemetry: `WorldStreamer::stats()` (builds, uploads, cache hits/evictions/bytes, build ms,
last/max upload ms, resident bytes), `ChunkData::buildMs` / `byteSize()`, and
`setGpuRegistry()` reports resident chunk geometry to the A4 GPU registry (category
`geometry`). Prototype LOD chains are simplified on a background thread; `preload()` waits
for them too.

## What it does per chunk

| Part | How |
|------|-----|
| Terrain | Patch of the global heightmap, LOD = grid step 1/2/4/8. Normals and colors come from the full-res heightmap, so there are no lighting seams. **Skirts** hide the cracks between neighbours on different LOD levels. |
| Trees, bushes, rocks, road props | **Static batching**: all objects of a kind in the chunk become ONE world-space mesh, so you get one draw call per kind and chunk. LOD chain via FuhGLCore F47 `simplifyMesh` (incremental, `objectLodRatio`). The coarsest level is faceted low poly (`lowPolyFarObjects`). |
| Clutter | Batched, no LOD, only drawn close by (`drawDistance`). |
| Roads, bridges | World-space ribbons cut per chunk by triangle centroid, full detail. |
| Buildings | Individual (facade/roof textures per house), parts walls/roof/detail/glass each with an LOD chain. |

## Frame loop

```cpp
#include <fuhglgraphics/world/streaming.hpp>

procedural::GeneratedWorld world = procedural::generateWorld(procedural::worldPresetParams(1));
world::StreamParams sp;            // chunksPerSide = 8, loadRadius = 160, unloadRadius = 200
sp.workerThreads = 3;              // CPU chunk builds run in the background
sp.uploadsPerFrame = 1;            // GPU upload budget per frame (avoids hitches)
world::WorldStreamer streamer(world, scene.root().createChild("world"), sp);
streamer.setEntrySetup([&](scene::MeshEntry& e, world::ChunkMeshKind kind, int building) {
    if (kind == world::ChunkMeshKind::Terrain) e.roughness = 0.9f;            // splat textures etc.
    if (kind == world::ChunkMeshKind::BuildingWalls) e.albedoTexture = facadeFor(world.buildings[building]);
});
streamer.preload(cam.position);    // loading screen: everything in loadRadius

while (running) {
    streamer.update(cam.position);  // GL thread: unload / request / upload (budgeted) / draw distances
    scene.updateWorldTransforms();
    scene.fillFrame(frame, &cam, w, h);
    renderer.render(frame.view, ...);
}
```

The `GeneratedWorld` must outlive the streamer and must not be changed while it runs.
Cities (`PlacedCity`, city-local meshes) are not streamed yet — attach them as before.

## Tuning

- **Stutter while moving**: lower `uploadsPerFrame`, raise `workerThreads`.
- **Pop-in**: raise `loadRadius` / `terrainLodSteps` / `objectLodSteps`.
- **Too many triangles far away**: lower `objectLodRatio`, raise `objectLods`, lower `drawDistance` of small kinds.
- **Draw calls**: fewer, bigger chunks (`chunksPerSide`) = fewer calls but coarser culling.

Reference (preset world, 380 m, 64 chunks): 5.9 M triangles at LOD 0 → 1.2 M at LOD 2;
building all chunks takes ~14 s of CPU in total (max ~0.6 s per chunk), spread over the workers.
