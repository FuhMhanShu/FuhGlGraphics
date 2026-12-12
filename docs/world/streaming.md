# World streaming (G42 + C3a/C3c + C4)

Status: terrain, vegetation, props, buildings **and cities** are streamed. Cities are opt-in
(`StreamParams::streamCities`, see the C4 section at the end); without the flag they attach
as before (city-local meshes at once).

`world::WorldStreamer` (`include/fuhglgraphics/world/streaming.hpp`) keeps large
`procedural::generateWorld()` worlds fluid: only the chunks around the camera live on the GPU,
everything is built on worker threads, and every chunk carries LOD levels.

## Opt-in streaming quality knobs (`StreamParams`, C3a/C3c)

| Parameter | Default | Effect |
|---|---|---|
| `uploadBudgetMs` | 0 (off) | chunks are uploaded one LOD level per step until the GL-thread budget is spent; a chunk is attached to the scene only when complete (no partial pop-in). Worst `update()` frame: 19 → 9 ms in the reference world. |
| `cacheBytes` | 0 (off) | CPU data of resident chunks is kept and moved into an LRU region cache on unload; re-entering a chunk skips the worker rebuild. Reference: return visit 883 → 195 ms (8 of 10 chunks from cache). |
| `instancedVegetation` | false | prototype plants (set `WorldGenParams::vegetationVariants`) are no longer baked into the chunk meshes; the streamer keeps one culled LOD `InstanceBatch` per prototype over all resident chunks (`instanceBatches()` → `DeferredRenderer::setInstanceBatches()`, `setBatchSetup()` for materials). `buildChunk` 395 ms/25.8 MiB → 2 ms/0.3 MiB; settle after a camera jump 869 → 21–35 ms. |
| `batchBuildings` | false | buildings are merged per chunk into ONE mesh per part and material (walls per facade, roofs per covering, all details, all glass; per-house tint baked into the vertex colors). Details and glass get one LOD level (they vanish at their draw distance). Plauen geo import, 4942 buildings, 81 chunks: 19191 → 839 building meshes (draw calls), all chunks built in 9.8 → 3.5 s, max 273 → 93 ms per chunk, same triangles. `EntrySetup` receives one house of the batch as `building` (same material). |
| `streamCities` (C4) | false | the cities (`GeneratedWorld::cities`) join the same chunk pipeline: static slabs are cut per chunk, buildings/bushes/landmarks are placed by position. See the C4 section below. |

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
| Buildings | Individual (facade/roof textures per house), parts walls/roof/detail/glass each with an LOD chain; with `batchBuildings` merged per part and material. |

## Frame loop

```cpp
#include <fuhglgraphics/world/streaming.hpp>

procedural::GeneratedWorld world = procedural::generateWorld(procedural::worldPresetParams(1));
world::StreamParams sp;            // chunksPerSide = 8, loadRadius = 160, unloadRadius = 200
sp.workerThreads = 3;              // CPU chunk builds run in the background
sp.uploadsPerFrame = 1;            // GPU upload budget per frame (avoids hitches)
world::WorldStreamer streamer(world, scene.root().createChild("world"), sp);
streamer.setEntrySetup([&](scene::MeshEntry& e, world::ChunkMeshKind kind, int building,
                           int city, int cityBuilding) {
    if (kind == world::ChunkMeshKind::Terrain) e.roughness = 0.9f;            // splat textures etc.
    if (kind == world::ChunkMeshKind::BuildingWalls) e.albedoTexture = facadeFor(world.buildings[building]);
    // C4 city kinds carry city/cityBuilding instead of building:
    if (kind == world::ChunkMeshKind::CityWalls) e.albedoTexture = cityFacadeFor(world.cities[city], cityBuilding);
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

## C4 — streamed cities (`streamCities`)

Opt-in: set `StreamParams::streamCities = true` before constructing the `WorldStreamer`.
The streamer then cuts every city **once** at setup (`prepareCityChunks()`, triangle-centroid
cut of the static slabs, placement of buildings/bushes/landmarks by world position) and hands
the result to the chunk scheduler as read-only shared data — workers read it from any thread,
nothing is re-cut per chunk build.

Per chunk the city parts become regular streamed content:

| Part | Chunk mesh kinds |
|------|------------------|
| Static slabs (ground, roads, pavements, districts, walls) | `CityGround`, `CityRoads`, `CityPavements`, `CityDistricts`, `CityWalls` — world-space meshes cut to the chunk rectangle |
| Buildings | `BuildingWalls`/`BuildingRoof`/`BuildingDetail`/`BuildingGlass` with city tags |
| Bushes | `Bushes` (batched with the chunk's own bushes) |
| Landmarks | `BuildingWalls`/`BuildingRoof` LOD chains with city tags |

`ChunkMeshData` carries `city` (index into `GeneratedWorld::cities`) and `cityBuilding`
(index into the `PlacedCity` list) for these meshes; `buildChunk()` without the city parts
map produces no city meshes (the opt-in is the caller's decision). The new kinds extend
`ChunkMeshKind` (12 → 17) and their `drawDistance` presets.

Reference (preset world, 1 city: 98 buildings, 12 bushes, 3 landmarks, 24 chunks around it):
all parts land in the correct chunks — every slab triangle exactly once, all placed objects
accounted for, second preparation bit-identical (determinism, `tests/test_world_streaming.cpp`).

## Tuning

- **Stutter while moving**: lower `uploadsPerFrame`, raise `workerThreads`.
- **Pop-in**: raise `loadRadius` / `terrainLodSteps` / `objectLodSteps`.
- **Too many triangles far away**: lower `objectLodRatio`, raise `objectLods`, lower `drawDistance` of small kinds.
- **Draw calls**: fewer, bigger chunks (`chunksPerSide`) = fewer calls but coarser culling.
- **Towns with thousands of houses**: `batchBuildings = true` (one mesh per material and chunk instead of four per house).

Reference (preset world, 380 m, 64 chunks): 5.9 M triangles at LOD 0 → 1.2 M at LOD 2;
building all chunks takes ~14 s of CPU in total (max ~0.6 s per chunk), spread over the workers.
