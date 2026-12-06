# Fire

Volumetric fire whose colour is its temperature, plus the heat haze above it.
*(History: G44, 12e simulation integration.)*

![Fire in a cave](../images/g44_zombie_cave_fire.png)

## Why does it exist?

Fire is the bridge between simulation and picture: the coupled simulation produces burning cells,
and this is how they look, light the scene and distort the air.

## How it works

- **`render::FireSource`** (position, radius, height, `temperature` in K, intensity, turbulence, soot,
  `plumeHeight`, `hazeStrength`, seed) on a **`scene::FireComponent`**; `fc.update(dt)` advances its
  animation and flickering light, `fillFrame` collects the fires into `frame.fires`.
- **Flames** (`Effect::Fire`, pass `fire` after particles): ray-marched flame tongues in a turbulent,
  upward-advected temperature field. Emission is **Planck blackbody radiance** integrated over the CIE
  colour-matching functions (`render::blackbodyRgb(T)`), so a cooler fire is red and a hot one yellow-white;
  cooled soot above the flame absorbs.
- **Heat haze** (`Effect::HeatHaze`, pass `haze`): refraction by the hot plume — Gladstone–Dale
  n(T) and a Morton–Taylor–Turner plume decay integrated along the ray; `hazeStrength = 1` is the
  physical deflection. It distorts only what is *behind* the plume. `FireSource::visible = false`
  makes an invisible heat source (exhaust, hot stone).
- **Light and particles**: a flickering blackbody point light (`FireComponent::lightIntensity`), embers
  cooled by blackbody temperature (`EmitterConfig::temperature`), and fire glow in the volumetric fog
  (`volumetricPointLights`).
- **From the simulation**: `SimulationRuntime` creates `FireComponent` nodes ("simfire0", …) for burning
  cell blocks (`maxFires`, `fireBlock`, `fireLights`).

## Usage

```cpp
auto& fc = scene.root().createChild("campfire").attach<scene::FireComponent>();
fc.fire.radius = 0.3f;  fc.fire.height = 1.25f;  fc.fire.temperature = 1550.f;
fc.lightIntensity = 6.f;
scene.root().effects.enable(render::Effect::Fire);
scene.root().effects.enable(render::Effect::HeatHaze);
// per frame
fc.update(dt);
scene.fillFrame(frame, nullptr, w, h);
renderer.setFires(&frame.fires);          // fires are not part of the G-buffer
renderer.render(frame.view, &frame.materialIds, &frame.castShadow);
```

## Example

[G43–G45 tutorial](../en/tutorials/g43_g45_sea_fire_glass.md) · `fuhglgraphics_zombie_cave_screenshot` ·
wildfire: `fuhglgraphics_worldgen_screenshot --mode wildfire` ([g46_wildfire.png](../images/g46_wildfire.png)).

## Performance considerations

Each fire is a ray-marched volume over its screen area; `maxFires` and `fireLights` bound the cost for
simulation-driven fires. Haze reads the HDR image once.

## Limitations

Smoke is only an optional G5 particle emitter, not part of the fire volume or the simulation (the
plume has soot absorption). A `FireComponent` does not ignite anything by itself — burning is a
simulation-grid concept.

## Related systems

[Simulation](../concepts/simulation.md) · [Volumetrics](volumetrics.md) · [Glass](glass.md)

## Source / Implementation

`render/fire.hpp`, `src/render/fire.cpp`, `scene/component.hpp` (`FireComponent`),
`world/sim_runtime.hpp`; tests `test_fx_physics`, `gl_smoke_fx`, `gl_smoke_flame`.
