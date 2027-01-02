# Materials

How surfaces get their look today, how the pieces relate, and a proposal for one shared material
concept. This page is an **analysis of the existing code**; the proposal at the end is
explicitly a proposal, not an API.

## Why does it exist?

Water, glass, fire, terrain, vegetation, buildings and characters all need "material" data, and
over time each system grew its own. Knowing what exists is the precondition for sharing it.

## How it works today

There is a PBR core and several special-purpose models around it.

### 1. The PBR core — preset materials, `MeshEntry`, `MaterialBlock`

- A mesh on a scene node is a `scene::MeshEntry` with `albedo`, `metallic`, `roughness`, `ao`,
  `emissive`, `subsurface` (G33), `albedoTexture`, `normalMap`, `heightMap` (+ `parallaxScale`,
  `parallaxLayers` → parallax occlusion mapping), `materialId` and `simTint`. An explicit
  `fuhgl::render::Material` (FuhGLCore preset) wins over these fields.
- Such a `Material` may also carry the maps of an imported model: `surfaceMap` (R occlusion, G roughness, B metallic,
  multiplied with the factors), `emissiveMap` (multiplied with `emissive`, decoded from sRGB) and `alphaCutoff` (pixels of the
  albedo texture below it are cut out). glTF loading fills them. A registered `ScanMaterial` with its own ORM map wins over
  `surfaceMap`. Shadows keep the full shape; glTF `BLEND` is drawn opaque.
- `render::MaterialBlock` (Milestone B2a) is the GPU-side form: one 96-byte std140 block per
  material — base colour + opacity, emission, metallic / roughness / AO / parallax scale, texture
  flags, **transmission + IOR**, and four free `custom` floats. All materials of a frame go to the
  GPU in one UBO update; `MaterialInstance` is a base material plus overrides. The CPU side is
  pure and unit-tested (`test_material_block`).
- `materialId` is not a look parameter but a **mask**: it travels in the G-buffer and gates decals
  and the weathering effect to the surfaces they belong on.

### 2. Special models

| System | Where its "material" lives | Data |
| --- | --- | --- |
| Glass | `render::GlassMaterial` on `scene::GlassComponent` | IOR, Abbe number (dispersion), Beer–Lambert transmittance colour + distance, thickness, thin/solid, roughness, tint, emissive |
| Fire | `render::FireSource` on `scene::FireComponent` | temperature (K), ambient, intensity, turbulence, soot, plume height, haze strength — emission is blackbody radiance, not an albedo |
| Water | `water::WaterSurface` parameters (+ `SeaState`) on `scene::WaterComponent` | wave set, colours, foam, depth, Fresnel; one surface per scene |
| Terrain | splatmap (R grass / G rock / B sand / A snow) as albedo texture + `simTint` | biome-driven colours; the simulation tint is applied in the G-buffer pass |
| Vegetation | leaf and bark shader parameters baked into vertex data (age, autumn ramp, moss on the wet side); `subsurface` for leaves | produced by `procedural::VegetationGenerator` |
| Buildings | `procedural::MaterialTextureSet` per facade/roof material (albedo + height + normal, metric UVs) | brick, plaster, stone, timber, adobe, concrete; tile, slate, shingle, thatch, metal, gravel |
| Roads | `RoadSurface` + `roadSurfaceStyle()` (colour, uv scale; wet variant) | asphalt, cobble, paving, dirt |
| Characters | `character/character_shading.hpp`, `character_ssss.hpp` | skin and eye shaders, screen-space subsurface |

### 3. Environment state that acts like a material parameter

- **Wetness** is *not* stored per material. `Effect::Wetness` modulates roughness and albedo in the
  lighting pass from a global amount plus a noise puddle mask on up-facing surfaces; with
  `wetnessFromSimField` the amount comes per pixel from the simulation (surface-wetness channel).
- **Weathering** (moss, soil splash, rain streaks) is another lighting-pass modulation, gated by
  `materialId`.
- **Temperature** exists only inside `FireSource` and the simulation's `fire`/`char` fields.

## Duplicates and gaps found

- Three places carry "roughness + colour + emission": `MeshEntry`, `MaterialBlock`,
  `GlassMaterial`. `MaterialBlock` is the only one the shader library knows as a block; the special
  materials are **not yet mapped onto blocks** (status matrix, B2a).
- Transmission/IOR exist in `MaterialBlock.optics` but the G-buffer pass does not render
  transmission; glass is a separate forward pass with its own struct.
- Wetness has no per-material "porosity" — every up-facing surface wets the same way.
- No clearcoat or generic subsurface colour in the block (`subsurface` is a single float).

## Proposal: one `Material` concept, two kinds of data

```
Material (static look, per asset / per node)       World state (changes over time, per place)
  baseColor, metallic, roughness, normal, ao         wetness        ← weather + simulation
  emission                                           temperature    ← fire / climate
  transmission (+ ior, absorption)                   vegetation     ← simulation biomass
  clearcoat, subsurface                              char / burn    ← simulation
  porosity / wettability  (how it reacts)            snow, dust …   ← future
```

The rule of thumb for deciding where a datum belongs:

- **In `Material`**: it is a property of the *thing* and does not change when the weather does
  (colour, metalness, IOR, how strongly it darkens when wet).
- **In simulation / world state**: it is a property of the *place and time* (how wet is this cell
  now, is it burning, how much biomass grows here).

The renderer combines the two in the lighting pass: `material.porosity × state.wetness` →
roughness/albedo shift — which is already how `Effect::Wetness` works, only with a global constant
instead of a per-material factor.

Water, glass and fire can share the *optical* part (IOR, absorption, roughness, emission) while
keeping their own *shape* parameters (waves, thickness, flame volume). Terrain and vegetation can
map their baked colours onto `baseColor` + `subsurface`.

### Suggested first steps (none of these is implemented)

1. Map `GlassMaterial` and the water colour/absorption onto `MaterialBlock.optics` + `custom`.
2. Add a `porosity` channel (a `custom` float) and let `Effect::Wetness` read it per pixel.
3. Move `MeshEntry`'s PBR fields into a `Material` value that converts to `MaterialBlock`
   without copying textures.

Do this incrementally: the 7 reference scenes are byte-identical-tested against changes in the
G-buffer, so a refactor can be checked by the existing GL smoke tests.

## Limitations

- Everything above describes the code at the time of writing; the proposal changes nothing.
- The material block is only used by the renderer's preset-material path.

## Related systems

[Renderer](renderer.md) · [Glass](../rendering/glass.md) · [Fire](../rendering/fire.md) ·
[Water](../rendering/water.md) · [Simulation](simulation.md) · [Inspector / materials in the editor](../editor/materials.md)

## Source / Implementation

`include/fuhglgraphics/render/material_block.hpp`, `render/glass.hpp`, `render/fire.hpp`,
`scene/component.hpp` (`MeshEntry`), `procedural/building_materials.hpp`, `procedural/roadgen.hpp`
(`RoadSurface`), `tests/test_material_block.cpp`.
