# Water

A Gerstner-wave water surface with planar reflection, refraction, foam and a physically derived
"sea state". *(History: G13, G43.)*

![Water](../images/g13_water_1280x720.png)

## Why does it exist?

Water is the one surface that is neither opaque nor a simple transparent: it reflects, refracts and
moves. It also sets the mood of a coast or lake world.

## How it works

- **`water::WaterSurface`** is a grid mesh displaced by a set of Gerstner (trochoidal) waves; the CPU
  function `water::evalGerstner()` mirrors the shader and is unit-tested without GL
  (`test_water`). `sampleHeight(xz, &normal)` gives height and normal for buoyancy.
- **Rendering** (`Effect::Water`): the water mesh is kept out of the G-buffer (so the lit HDR is the
  refraction background) and never casts shadows. A planar reflection pass renders the scene from the
  mirrored camera; the `water` post pass then mixes reflection and refraction by Fresnel, adds crest
  foam from the wave height (`foamCrestStart`), shore foam from the depth below the fragment
  (`shoreFoamWidth`), a sun glint and fog. It runs after SSR so water shades the SSR result.
- **Sea state** (G43, `water/sea_state.hpp`): `applySeaState(surface, SeaState)` derives the waves from
  physics — wind speed (Beaufort or m/s), fetch, depth, swell → CEM/JONSWAP growth (Hs, Tp, fully
  developed cap), a log-band JONSWAP spectrum with finite-depth dispersion, Mitsuyasu directional
  spreading, up to 32 trochoidal components, whitecaps from the folding Jacobian (Monahan coverage)
  and the Douglas sea code. Returns `SeaStateStats` (`significantHeight`, `peakPeriod`,
  `whitecapCoverage`, `douglas`).
- **Scene**: `scene::WaterComponent` owns the surface; `fillFrame()` puts it into `FrameData::water`.
- **Planar reflection alpha** (Water 2.0): the reflection target stores alpha 0 for sky and 1 for
  reflected geometry. `water.frag` mixes the cubemap sky with the reflected geometry by that alpha, so
  the sky is no longer counted twice. `reflection.frag` lights the mirrored geometry with a
  hemispheric sky term, so shore trees stay green in the lake.

## Usage

```cpp
auto& wc = scene.root().createChild("water").attach<scene::WaterComponent>();
wc.surface.create(160, 220.f);                  // GL context required (grid, world size)
wc.surface.setDefaultWaves();
scene.root().effects.enable(render::Effect::Water);

water::SeaState ss;
ss.windSpeed = water::beaufortToWindSpeed(7.f);
ss.fetchKm = 300.f;
water::SeaStateStats st = water::applySeaState(wc.surface, ss);   // overrides the waves
```

## Example

[G13 water](../en/tutorials/g13_water.md) · [G43–G45 sea, fire, glass](../en/tutorials/g43_g45_sea_fire_glass.md) ·
`fuhglgraphics_water_screenshot`, `fuhglgraphics_sea_state_screenshot --beaufort 9`
([Beaufort 9](../images/g43_sea_beaufort9.png)). MCP: `water_set_params`, `water_set_sea_state`.

## Performance considerations

The planar reflection re-renders the scene at `waterReflectionScale` of the internal size — the main
cost. The grid resolution (`create(resolution, size)`) sets vertex cost.

## Limitations

One wave surface per frame. It is a flat plane displaced by waves. Running water
(rivers, rapids, waterfalls) is a separate system: see
[rivers and waterfalls](../world/rivers.md) (Water 2.0, `water/river.hpp` and the
flow-water pass). The code has no underwater pass and no object interaction (wakes,
splashes). Buoyancy is possible via `sampleHeight()`.

## Related systems

[Rivers and waterfalls](../world/rivers.md) · [Reflections](reflections.md) · [Weather](../world/weather.md) · [Materials](../concepts/materials.md)

## Source / Implementation

`include/fuhglgraphics/water/water_surface.hpp`, `water/sea_state.hpp`, `src/water/`,
`shaders/deferred/water.frag`, `water.vert`, `reflection*.frag`; tests `test_water`, `test_fx_physics`.
