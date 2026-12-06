# 4 — Generate a world

**Goal:** turn a seed into a complete world — terrain with rivers, a city, villages, roads, vegetation —
and prove that it is reproducible. This step needs **no GL context**: world generation is pure CPU.

## What you need to know

`procedural::generateWorld(WorldGenParams)` runs staged passes (terrain → hydrology → climate →
settlements → vegetation → life) over one shared `GeneratedWorld`. `worldPresetParams(seed)` is a ready
configuration: a 380 m world with a lake, rivers, one walled city, villages, hamlets and one road
network. Background: [Procedural worlds](../concepts/procedural-worlds.md),
[World generation](../world/world-generation.md).

## The code

```cpp
#include <fuhglgraphics/procedural/worldgen.hpp>
#include <chrono>
#include <cstdio>
using namespace fuhglgraphics::procedural;

int main() {
    WorldGenParams p = worldPresetParams(/*seed=*/7);   // city + villages + hamlets + one road network
    p.era = Era::Medieval;                               // optional: Modern (default), Medieval, Antique

    WorldGenReport report;                               // per-stage timing + hash
    auto t0 = std::chrono::steady_clock::now();
    GeneratedWorld w = generateWorld(p, &report);
    double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    std::printf("world %.0f x %.0f m, heightmap %dx%d, generated in %.1f s\n", w.sizeX, w.sizeZ, w.gridW, w.gridH, s);
    std::printf("settlements %zu, buildings %zu, trees %zu\n", w.settlements.size(), w.buildings.size(), w.trees.size());
    for (const auto& r : report.stages)
        std::printf("  %-12s %7.1f ms  hash %016llx\n", worldStageName(r.stage), r.ms, (unsigned long long)r.hash);

    WorldHash h = worldHash(w);
    std::printf("fingerprint %s\n", h.hex().c_str());
    std::printf("reproducible: %s\n", worldHash(generateWorld(p)).quantized == h.quantized ? "yes" : "NO");
}
```

Link with `FuhGlGraphics::fuhglgraphics`, build with `-ffp-contract=off` (the library's CMake target sets it).

## Result

Output of this program (seed 7, medieval; timings vary per machine, the vegetation stage dominates):

```
world 380 x 380 m, heightmap 193x193, generated in 8.2 s
settlements 8, buildings 62, trees 520
  terrain         90.4 ms  hash 79fb28d92ab7c0a4
  hydrology       12.4 ms  hash 133b134298b4e869
  climate         17.8 ms  hash 518d25789c5ab368
  settlements    669.4 ms  hash 78262808ca97724b
  vegetation    3825.0 ms  hash aa56e1fbc6311d37
  life            55.9 ms  hash 282c63fe34430471
fingerprint 282c63fe34430471
reproducible: yes
```

The stage hashes are cumulative: if two runs ever differ, the first stage whose hash differs is where they
diverged (`WorldGenReport::firstDivergence`). Same seed and parameters give the same world on the same
build; across compilers and platforms the *quantized* hash is the contract (see the
[determinism section](../concepts/procedural-worlds.md#determinism) for exactly what is and is not guaranteed).

## Look at it

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix my_world --mode world --seed 7
```

writes top-down and street-level renderings (`--era modern|medieval|antique` selects the era). To put the world into a scene, use the streamer
([Streaming](../world/streaming.md), `world::WorldStreamer`), or `procedural_worldgen` with `attach:true`
in the editor ([step 6](06-control-with-ai.md)).

## Try next

- Change `p.worldSize`, `p.erosionDroplets`, `p.riverCount` and compare fingerprints.
- `p.stopAfter = WorldStage::Climate;` for a fast terrain-only preview.
- Landscape mode: `WorldGenParams p; p.seed = 5;` ([Terrain](../world/terrain.md)).

Next: [5 — Simulate the world](05-simulate-the-world.md).
