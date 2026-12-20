# Procedural worlds

A world is **data generated from a seed and a parameter struct** — not an asset someone modelled.
`procedural::generateWorld(WorldGenParams)` is the entry point; everything else on this page
explains what it builds, in which order, and what you can rely on.

## Why does it exist?

Hand-placed worlds do not scale and cannot be edited by an algorithm or an LLM. A generated world is
small to store (a seed plus parameters), reproducible, and can be regenerated at any scale or era.

## How it works

`generateWorld` is a pure-CPU pipeline (no GL, deterministic per seed) in explicit stages
(`WorldStage`, `procedural/worldgen.hpp`):

| Stage | Builds |
| --- | --- |
| `Terrain` | height field from fBm noise (continents, mountains, lake basin), spline relief |
| `Hydrology` | hydraulic + thermal erosion, terracing, rivers and ponds, flow map |
| `Climate` | splatmap, temperature and humidity maps, Whittaker biomes |
| `Settlements` | settlement sites, cities, **organic road network** (A* least-cost paths, bridges), houses with road-facing placement, road props |
| `Vegetation` | trees and bushes (ecophysiological generator, optional prototype pools), rocks |
| `Life` | causal ground clutter and ambient-life zones |
| `City` | `Mode::City`: the whole WFC city in one stage |

`WorldGenParams::mode` selects the shape of the result:

| Mode | Result |
| --- | --- |
| `Landscape` | terrain + hamlets + roads + vegetation |
| `City` | a wave-function-collapse city on a ground plate (street-facing procedural houses) |
| `World` | "aus einem Guss": one terrain, a walled WFC city on a levelled plate with a street gate, villages and hamlets with road-facing houses on pads, one road network over all of them. Start from `worldPresetParams(seed)` |

`WorldGenParams::era` (`Modern`, `Medieval`, `Antique`) is a rule layer on top: period materials, no
high-rises in the past, cobbled or Roman paved roads, wood or stone bridges, civic buildings
(church, market hall, temples, basilica), city walls, and a castle on a hill near the main settlement
([Eras](../world/eras.md)). Climate matters too: no stone houses in the tropics.

The building blocks are usable on their own and are what the pipeline is made of:
`Noise` (value / Perlin / simplex, fBm, ridged, domain warp), marching cubes, L-systems, WFC,
Voronoi, SDF + Mandelbulb, `VegetationGenerator`, `RoadGenerator`, `BridgeGenerator`,
`CityGenerator`, `HouseGenerator`, creature and human generators. See the
[feature tutorials](../en/tutorials/README.md) (G24–G31, G37–G39).

The output, `GeneratedWorld`, is **plain CPU data**: heightmap, splatmap, rivers, biomes, roads,
settlements, buildings, vegetation spots, clutter, life zones, cities. Turning it into GL objects is
the job of the [streamer](../world/streaming.md) or of the app.

### Hooks and partial runs

`WorldGenParams::stopAfter` runs the pipeline up to a stage; hooks run right after a stage with the
shared data (add a lake after Hydrology, mark a quarry before Vegetation). Stages are not re-run, so
an edit after `Climate` does not retroactively change `Hydrology`.

## Determinism

> **Seed + World Parameters → Deterministic World**

```
Seed ─┐
      ├─► generateWorld() ─► GeneratedWorld ─► worldHash()  ─► 16 hex chars
Params┘                      stage 1 hash, stage 2 hash, …   (quantized + exact)
```

What the code guarantees, and how it is checked:

- **Same seed + same parameters ⇒ same world.** `tests/test_worldgen_determinism.cpp` compares
  heightmaps and splatmaps bitwise, per-stage hashes and the full `worldHash` of two runs, and
  checks that another seed changes the hash.
- **Same result across machines**, not only across runs: the generators use `math::dmath`
  (`math/deterministic.hpp`), a libm-free layer of sin/cos/exp/log/pow/… with fixed-order
  polynomials, instead of `std::` transcendentals, and the whole tree compiles with
  `-ffp-contract=off` (plus `#pragma fp_contract(off)` for MSVC in the deterministic headers). A
  **golden hash** of a fixed landscape is pinned in the test; if a platform diverges, the test prints
  its own hash and the exact hash after every stage so the first differing stage is visible.
- **`WorldHash`** has an `exact` value (bit patterns, same binary/platform) and a `quantized` value
  (floats rounded to `quantum`, tolerates last-bit differences, still catches a moved tree or a
  different road) and `parts`: one hash per stage. `hex()` gives the 16-character form of the
  quantized hash.
- **Simulation** is deterministic too: fixed steps, hash-based randomness, `WorldSimulation::hash()`
  and bit-identical serialization (`serialize`/`deserialize`).

What it does **not** cover:

- The creature/human asset generators (not part of the world hash; their transcendental calls are
  not yet on `dmath`).
- Anything the GPU renders — images can differ between drivers; only the CPU data is fingerprinted.
- A world is reproducible for the same parameters **and the same world version**
  (`procedural::kWorldVersion`, currently 3). A change to a generator changes the hash (that is what
  the golden hash is for); in the same change the version is bumped and the golden hash re-pinned
  deliberately. The version only says *that* the world of old params changed, not how: there is no
  migration of old seeds to the new generator.
- There is no separate world file: a world *is* its `WorldGenParams`, saved as JSON together with the
  version (see [Saving a world](#saving-a-world)). Scene content, simulation state and edits made after
  generation are not part of it (simulation state has its own `sim_save` / `sim_load`).

## Usage

```cpp
#include <fuhglgraphics/procedural/worldgen.hpp>
using namespace fuhglgraphics::procedural;

WorldGenParams p = worldPresetParams(1234);
p.era = Era::Medieval;                 // castle, wall, cobbled roads
WorldGenReport report;
GeneratedWorld w = generateWorld(p, &report);

for (const WorldStageRecord& s : report.stages)      // per-stage time + cumulative hash
    std::printf("%s %.1f ms %016llx\n", worldStageName(s.stage), s.ms,
                static_cast<unsigned long long>(s.hash));
std::printf("world %s\n", worldHash(w).hex().c_str());
```

## Saving a world

`procedural/worldgen_json.hpp` writes and reads the whole `WorldGenParams` as JSON — including the
nested `roads` / `bridges`, `clutterParams` and `wind` — together with `kWorldVersion`:

```cpp
#include <fuhglgraphics/procedural/worldgen_json.hpp>

std::string text = worldGenParamsToString(p);          // {"format": "fuhglgraphics.worldgen", "worldVersion": 3, "params": {...}}

WorldGenParams q = worldPresetParams(1);                // a partial file overrides this preset
int version = 0;
std::string err;
if (!worldGenParamsFromString(text, q, &err, &version)) /* err names the key, q is untouched */;
if (version != kWorldVersion) /* written by an older generator: the seed may give another world */;
```

- The round trip is **bit-exact** (floats are stored as shortest-exact numbers): the loaded params give
  the same `worldHash`, which `tests/test_worldgen_json.cpp` checks against the golden hash.
- Loading is **strict**: an unknown key, a wrong type, a fraction in an integer member or an unknown
  enum name (`"era": "medievel"`) is an error that names the key (`params.roads.bridges.techLevel: …`).
  Members that are missing keep their value in the argument, so `{"params": {"seed": 99}}` on top of a
  preset changes only the seed.
- A file with a **newer** `worldVersion` than the engine is rejected; an older one loads and reports its
  version so the caller can warn.
- Not saved (runtime-only): `progress`, `cancel`, `stageHooks`, and the imported data
  (`importedTerrain`, `geoFeatures`; their knobs such as `importedWaterMeters` are saved).
- **Over MCP**, `procedural_worldgen` takes the same data as `params` (the whole file or just its
  `params` object) and returns it with `returnParams: true`; the result always carries `worldHash` and
  `worldVersion`. `params` replaces the individual arguments (it starts from the `WorldGenParams`
  defaults, not from the tool's argument defaults), and mixing the two is an error.

## Example

`fuhglgraphics_worldgen_screenshot --prefix out --mode world --seed 7 [--era medieval]` renders the
world from above, a vista, the road entering the city gate and a village
([screenshots](../showcase.md#1--generate)). Tutorial:
[Generate a world](../tutorials/04-generate-a-world.md).

## Performance considerations

A 65×65 test landscape generates in about 60 ms; the `worldPresetParams` world is larger (380 m,
city, villages) and takes correspondingly longer — generation runs on the CPU, so do it on a worker
thread or at load time. Vegetation can run on several threads (stage `11b`) without changing the
result. Use `vegetationVariants` / `cityHouseVariants` to pool prototype meshes (C3b/C5) instead of
one unique mesh per tree or house.

## Limitations

- Worlds are bounded (`worldSize`, a single heightmap grid) — "infinite" worlds are not supported;
  streaming loads chunks of a finite world.
- The terrain is a 2.5D heightmap (caves come from the marching-cubes tools, not the world pipeline).
- Stages run once; editing the result later does not re-run dependent stages.

## Related systems

[World generation](../world/world-generation.md) · [Roads](../world/roads.md) ·
[Vegetation](../world/vegetation.md) · [Streaming](../world/streaming.md) ·
[Simulation](simulation.md) · [Engine overview](engine-overview.md)

## Source / Implementation

`include/fuhglgraphics/procedural/worldgen.hpp`, `src/procedural/worldgen.cpp`,
`include/fuhglgraphics/procedural/worldgen_json.hpp`, `src/procedural/worldgen_json.cpp`,
`include/fuhglgraphics/math/deterministic.hpp`, `tests/test_worldgen_determinism.cpp`,
`tests/test_worldgen_json.cpp`, `tests/test_procedural_worldgen.cpp`. Determinism background:
[developer/architecture.md](../developer/architecture.md) §10.
