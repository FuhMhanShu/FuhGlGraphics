# World streaming (G42)

`world::WorldStreamer` (`include/fuhglgraphics/world/streaming.hpp`) keeps large
`procedural::generateWorld()` worlds fluid: only the chunks around the camera live on the GPU,
everything is built on worker threads, and every chunk carries LOD levels.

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

The `GeneratedWorld` must outlive the streamer and must not be changed while it runs. Cities
(`PlacedCity`, city-local meshes) are not streamed. Attach them as before.

## Tuning

- **Stutter while moving**: lower `uploadsPerFrame`, raise `workerThreads`.
- **Pop-in**: raise `loadRadius` / `terrainLodSteps` / `objectLodSteps`.
- **Too many triangles far away**: lower `objectLodRatio`, raise `objectLods`, lower `drawDistance` of small kinds.
- **Draw calls**: fewer, bigger chunks (`chunksPerSide`) = fewer calls but coarser culling.

Reference (preset world, 380 m, 64 chunks): 5.9 M triangles at LOD 0 → 1.2 M at LOD 2;
building all chunks takes ~14 s of CPU in total (max ~0.6 s per chunk), spread over the workers.
