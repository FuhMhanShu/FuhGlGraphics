# Tutorial G37 — ecophysiological vegetation generator

> 🇩🇪 **Deutsche Version:** [docs/de/tutorials/g37_vegetation.md](../../de/tutorials/g37_vegetation.md)

**Goal:** grow biologically plausible plants from *environmental parameters* — the same
`temperature`/`humidity` values the G31 world generator computes per terrain cell, plus wind
exposure and stand density. `procedural::VegetationGenerator` (`procedural/vegetation.hpp`)
runs the Space Colonization Algorithm toward light attractors, applies climate-to-geometry
rules, sizes branch radii by the Da Vinci pipe model and bakes leaf/bark tints into the vertex
colors. Design doc: [docs/VEGETATION_GENERATION.md](../../VEGETATION_GENERATION.md).

## Usage

```cpp
#include <fuhglgraphics/procedural/vegetation.hpp>

using namespace fuhglgraphics::procedural;

// 1. environment — same parameter space as the G31 terrain/buildings climate maps
EcoEnvironment eco;
eco.temperature   = 0.85f;            // [0,1]: 0 cold/snowy .. 1 warm/frost-free
eco.humidity      = 0.90f;            // [0,1]: 0 dry .. 1 very wet (tropics)
eco.windExposure  = 0.2f;             // [0,1]: 0 sheltered .. 1 coast/peak
eco.windDir       = {1.f, 0.f, 0.f};  // direction the wind blows toward
eco.standDensity  = 0.1f;             // [0,1]: 0 lone tree .. 1 dense forest
eco.season        = 0.f;              // [0,1]: 0 summer .. 1 late autumn (leaf colors)
eco.seed          = 42u;

// 2. generate (pure CPU, deterministic per seed)
VegetationGenerator gen;
VegetationParams p = VegetationGenerator::randomParams(eco, eco.seed);
p.scale = 1.2f;
const VegetationMesh plant = gen.generate(p);
// plant.branches / plant.leaves: MeshData (11 floats/vertex; uv.x = age/radius,
// uv.y = wet-side factor, vertex colors = baked tints); plant.material = shader params;
// plant.height, plant.form (the derived GrowthForm: leaf morphology, crown, droop, ...)

// 3. upload + place (needs a GL context); leaves as their own entry get G33 SSS backlighting
fuhgl::render::Mesh branchMesh, leafMesh;
branchMesh.setMeshData(plant.branches);
leafMesh.setMeshData(plant.leaves);
scene::Node& n = scene.root().createChild("tree");
n.translation = {x, terrain.heightAt(x, z), z};
scene::MeshEntry& be = n.attach<scene::MeshComponent>().addMesh(&branchMesh);
be.roughness = 0.9f;
scene::MeshEntry& le = n.attach<scene::MeshComponent>().addMesh(&leafMesh);
le.roughness = 0.75f;
le.subsurface = plant.material.sss;   // thin leaves glow when backlit (Effect::Subsurface)
```

## What the environment changes

| Input | Effect |
|---|---|
| `standDensity` → 1 | light attractors concentrate at the top → tall straight trunk, lower branches self-prune, small top crown (rainforest); at 0 → broad spreading crown (old oak) |
| `humidity` > 0.72 | huge thin leaves with drip tips (rain runs off) |
| `humidity` < 0.28 | small thick waxy leaves; < 0.12 warm → thorns / succulent fat trunk, no leaves |
| `temperature` < 0.32 | needle tree, conical crown, drooping branches (snow slides off) |
| `windExposure` → 1 | constant wind vector on the growth direction, max height −55%, crooked flagged tree / flat ground cover |
| `season` → 1 (or very dry) | chlorophyll ramp in the leaf tint: green → yellow → orange → red-brown |

The Space Colonization stage (`spaceColonization`) and the pipe model (`applyPipeModel`,
R² = Σ rᵢ² per fork) are also usable standalone on a `GrowthForm` from `deriveGrowthForm(eco)`.

## Life forms, species, foliage and grass

The environment vector does not only bend one tree — it decides **what** grows:

- **Life form** (`VegetationParams::habit`, `PlantHabit`): `Tree`, `Shrub` (multi-stemmed bush
  from the root stock, 0.4–2.5 m, dome crown; dwarf conifer in the cold, thorn scrub when dry,
  lush broadleaf when wet, lanky + open in canopy `shade`) and `Palm` (curved unbranched trunk
  with ring scars + a crown of arching fronds). A `Tree` in the wet tropics next to water
  (`EcoEnvironment::waterProximity`) becomes a palm.
- **Species family / crown architecture** (`GrowthForm::crown`, `CrownShape`), picked from
  climate + seed so one zone is a *mix*: cold → conical spruce / columnar pine; dry + hot →
  umbrella acacia / round olive; at the water → weeping willow; wet tropics → emergent giants /
  round / oval; temperate → round (oak), oval (lime), columnar (poplar). Each family has its own
  attractor envelope (cone, column, flat umbrella top, ellipsoid, hemisphere) and a species tint
  (`leafHue`).
- **Classic space colonization** (fixed): every light attractor picks its nearest node within the
  influence radius, every node that is picked grows one step towards the mean direction of its
  attractors, attractors within the kill distance are consumed; branching emerges where light
  is. (The old loop let a tip eat one attractor per iteration *without growing* — narrow crowns
  stalled at a handful of nodes — and pruned a stem node that a side branch had overtaken, which
  killed the whole tree.)
- **Full foliage**: leaves sit in clusters (`leavesPerTwig`, 2 dry … 5 lush) on all young twigs
  (`foliageReach`), not only on the very tips, and every leaf / needle / thorn is double-sided
  (the renderer culls back faces — single-sided leaves made half of every crown invisible).
- **Grass** (`procedural/grass.hpp`): `makeGrassTuft(GrassKind)` builds a tuft of curved,
  tapered, double-sided blades (meadow with flowers, lush tall dark green, short straw-yellow
  dry, short blue-green alpine; `grassKindFor(eco)` picks the kind), `scatterGrass(world, params)`
  places tufts on the world's grassland (splatmap grass weight, above water, off roads / pads /
  plates, thinned under tree crowns, size from humidity) inside focus discs and returns one
  layer per kind — draw each with ONE instanced call via `scene::InstanceLayout::Explicit`
  (`Instancing::transforms`).

In the G31 world the inputs come from the world itself: climate maps, the world's prevailing
wind (`WorldGenParams::wind`) + exposure from slope/altitude, the *local* stand density
(neighbours of the tree scatter), water proximity and canopy shade (shrubs under/next to
crowns); `WorldGenParams::season` colors the whole world autumnal. Bushes (landscape: grassland,
forest edges, understory, road rims; city parks) are `PlantHabit::Shrub` plants.

## Demo + result

`examples/vegetation_showcase` — the plant zoo on a G24-noise terrain: trees (temperate round /
oval, dense forest, boreal conifer, willow at the water, savanna umbrella, rainforest, shore palm,
autumn), shrubs (temperate, dwarf conifer, thorn scrub, tropical, autumn) and carpets of the four
grass kinds (instanced tufts); low sun, CSM shadows, sky cubemap + IBL, `Effect::Subsurface`:

```bash
cmake --build build --target fuhglgraphics_vegetation_showcase
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_vegetation_showcase \
    --prefix docs/images/g37_vegetation --width 1280 --height 720 --frames 16
# -> docs/images/g37_vegetation_wide.png, g37_vegetation_driptip_closeup.png
```

Unit tests: `tests/test_procedural_vegetation.cpp` (climate→geometry rule table, open vs.
dense competition, pipe-model identity, wind lean, determinism, mesh validity, classic SCA growth
of every crown shape, species variety per climate, shrubs/palms, double-sided foliage, grass tufts
+ scatter).

![G37 vegetation showcase — trees, shrubs and grass kinds from different environments](../../images/g37_vegetation_wide.png)

![Tropics closeup: rainforest crown, palm, lush shrub and grass (G33 SSS)](../../images/g37_vegetation_driptip_closeup.png)
