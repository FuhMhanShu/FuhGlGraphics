# G42–G44: sea state, physically based fire + heat haze, glass

Three additions to the G3 deferred renderer that make water, fire and transparent objects
behave physically: a sea-state model for the G13 water surface (G42), a volumetric
blackbody fire with a refracting hot plume (G43) and a glass pass (G44). All math lives in
pure CPU functions (unit-tested headless); the GLSL mirrors it.

## G42 — sea state ("Seegang")

```cpp
#include <fuhglgraphics/water/sea_state.hpp>

water::SeaState ss;
ss.windSpeed = water::beaufortToWindSpeed(7.f); // or U10 in m/s directly
ss.windDirection = {0.3f, -1.f};                // direction the wind blows TO
ss.fetchKm = 300.f;                             // open water upwind
ss.depth = 0.f;                                 // 0 = deep water
ss.swellHeight = 1.5f;                          // optional distant swell
water::SeaStateStats st = water::applySeaState(waterComponent.surface, ss);
// st.significantHeight (Hs), st.peakPeriod (Tp), st.peakWavelength,
// st.whitecapCoverage, st.douglas + water::douglasName(st.douglas)

// buoyancy: surface height + normal at a fixed position (inverts the Gerstner drift)
fuhgl::math::Vec3 n;
float h = waterComponent.surface.sampleHeight({x, z}, &n);
```

The pipeline:

1. **Growth** (CEM/JONSWAP): `g·Hs/U² = 0.0016·√X`, `g·Tp/U = 0.286·X^(1/3)` with the
   dimensionless fetch `X = g·F/U²`, capped at the fully developed sea (`X = 2.2·10⁴`);
   in shallow water `Hs ≤ 0.6·h`.
2. **Spectrum**: JONSWAP (γ = 3.3) in log-spaced frequency bands from 0.7 ωp to 6 ωp (or the
   shortest wave the mesh can resolve, 4 grid cells), amplitudes `a = √(2 S Δω)` rescaled so
   that `Σa²/2 = Hs²/16`. In the saturation range every band carries the same slope, so the
   short, steep wind waves that shape the look of a rough sea are present.
3. **Dispersion**: `ω² = g k tanh(k h)` (Newton) gives wavelength and phase speed — swell
   overtakes the chop.
4. **Directions**: Mitsuyasu `cos^2s` spreading, narrowest at the peak.
5. **Trochoids**: every component is a Gerstner wave with horizontal factor Q
   (`choppiness`, 0.55 + 0.05·Beaufort by default).
6. **Breaking**: the shader computes the Jacobian of the horizontal displacement; where it
   folds (J → 0) the crest breaks into whitecaps, scaled by the Monahan coverage
   `W = 3.84·10⁻⁶ U^3.41`.

Opt-in shading parameters (`applySeaState` sets them, defaults keep the old G13 look):
`sssStrength` (sun shining through crests), `bottomlessDepth` (open sea without seabed),
`detailFadeDistance` (no ripple moiré far out), `pointLightGlitter` (lanterns/fires on the
water). MCP: `water_set_sea_state {beaufort, fetchKm, depth, swellHeight, ...}`.

| Beaufort 3 (Hs 0.5 m) | Beaufort 6 (Hs 3.4 m) | Beaufort 9 (Hs 6.3 m, 16 % whitecaps) |
| --- | --- | --- |
| ![](../../images/g42_sea_beaufort3.png) | ![](../../images/g42_sea_beaufort6.png) | ![](../../images/g42_sea_beaufort9.png) |

`fuhglgraphics_sea_state_screenshot --out sea.png --beaufort 9 [--fetch 300] [--depth 0] [--swell 0]`

## G43 — fire and heat haze

```cpp
scene::Node& n = scene.root().createChild("campfire");
n.translation = {0.f, 0.06f, 1.f};
auto& fc = n.attach<scene::FireComponent>();
fc.fire.radius = 0.3f;          // fuel bed
fc.fire.height = 1.25f;         // flame height
fc.fire.temperature = 1550.f;   // K, wood fire
fc.fire.plumeHeight = 2.4f;     // hot plume above the flames (heat haze)
fc.lightIntensity = 6.f;        // flickering blackbody point light
scene.root().effects.enable(render::Effect::Fire);
scene.root().effects.enable(render::Effect::HeatHaze);
scene.root().effects.params.volumetricPointLights = 1.f; // fire glow in the fog (optional)
// per frame:
fc.update(dt);
scene.fillFrame(frame, ...);
renderer.setFires(&frame.fires);
renderer.render(frame.view, ...);
```

- **Color = temperature.** `render::blackbodyRgb(T)` integrates the Planck spectrum against
  the CIE 1931 color-matching functions (multi-lobe fit) and converts to linear sRGB;
  `blackbodyLuminance(T)` gives the relative radiance. The flame's soot glows from ~1000 K
  (dim red edges) to the core temperature (yellow-white) — a 1800 K core is ~6× brighter
  than 1500 K. The fire light, the flame sprites and the embers use the same curve
  (`EmitterConfig::temperature`: sparks cool to 45 % of their start temperature and darken
  physically).
- **Flame volume** (`Effect::Fire`): a fullscreen raymarch of a temperature field made of
  several swaying flame tongues over the fuel bed, eroded by upward-advected turbulence;
  emission = blackbody radiance × soot density, cooled soot above the tips absorbs.
- **Heat haze** (`Effect::HeatHaze`): hot air has a lower refractive index (Gladstone–Dale,
  `n − 1 = 2.93·10⁻⁴ · 288 K / T`). Above the flames a Morton–Taylor–Turner plume
  (excess temperature ∝ z^-5/3, radius ∝ 0.12 z) with intermittent turbulent interfaces
  rises; the pass integrates the gradient of n perpendicular to every camera ray and shifts
  the background by the resulting deflection angle. `hazeStrength = 1` is the physical
  value — at a few meters this is about one pixel, i.e. mostly visible in motion; the haze
  screenshot below uses `--haze 6`.

| wide (fire light, embers, glow in the fog) | through the hot plume (`--haze 6`) | flame close-up |
| --- | --- | --- |
| ![](../../images/g43_zombie_cave_wide.png) | ![](../../images/g43_zombie_cave_haze.png) | ![](../../images/g43_zombie_cave_fire.png) |

## G44 — glass

```cpp
auto& g = scene.root().createChild("ball").attach<scene::GlassComponent>();
g.mesh = &sphereMesh;                    // smooth normals matter (lathe/UV sphere)
g.material = render::crystalGlass();     // n 1.70, Abbe 30, solid
g.material.thickness = 0.26f;            // diameter of the solid body
scene.root().effects.enable(render::Effect::Glass);
renderer.setGlass(&frame.glass);         // glass is not part of the G-buffer
```

- Exact dielectric **Fresnel** (s + p polarization, total internal reflection).
- **Dispersion**: per-channel IOR from the Cauchy equation fitted to `ior` (d-line) and the
  Abbe number.
- **Thin shells** (`solid = false`: windows, bottle walls): the exit ray is parallel to the
  entry ray, only shifted; absorption counts both walls. **Solid bodies** (`solid = true`):
  the refracted ray crosses the body (chord around the object center) and is refracted again
  at the back — a crystal ball shows the fire and the zombie upside down.
- **Beer–Lambert** absorption (`transmittanceColor` after `transmittanceDistance`),
  **frosted** glass via `roughness` (disk blur + wide GGX lobe), reflections from the sky
  cube + a screen-space lookup of the lit scene, GGX highlights of the sun and point lights.
- Limits: glass behind glass is not seen through glass, particles/flames *in front of* a
  glass item are covered by it, glass casts no shadow.

![](../../images/g44_zombie_cave_glass.png)

## Showcase

`fuhglgraphics_zombie_cave_screenshot --prefix g43_zombie_cave --shot 0|1|2|3 [--haze 1]
[--no-fire] [--no-haze] [--no-glass]` — a wet cave lit only by the campfire: zombie behind
the flames, a second one lurking in the tunnel, lantern (glass chimney + candle fire),
bottle, crystal ball, bones, a puddle mirroring the fire, horror grade as a G40 post pass.

## Tests

- `tests/test_fx_physics.cpp` — dispersion, JONSWAP, fetch growth, energy conservation of
  the discretization, sampleHeight/Jacobian, blackbody colors/luminance, plume + haze
  deflection, flicker, Fresnel/Cauchy/Beer–Lambert/Snell, components → FrameData.
- `tests/gl_smoke_fx.cpp` — fire makes the fire region bright and warm, haze moves only
  pixels behind the plume, glass changes only the glass region, sea-state water renders.
