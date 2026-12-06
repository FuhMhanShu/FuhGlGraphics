# Glass

Dispersive refractive glass with exact Fresnel and absorption. *(History: G45.)*

![Crystal ball in the cave](../images/g45_zombie_cave_glass.png)

## Why does it exist?

Windows, bottles, lamps and lenses are everywhere in generated cities, and a flat alpha blend does
not look like glass at all. Glass is a physical material, so it gets a physical model.

## How it works

`render::GlassMaterial` on a `scene::GlassComponent` (`mesh`, `material`) is drawn in a **forward pass over
the lit HDR image** (`glass`, after fire and haze, before volumetric fog) — it is not part of the
G-buffer, so the renderer needs `setGlass(&frame.glass)`.

- exact dielectric **Fresnel** (s + p polarisation, total internal reflection);
- **dispersion**: per-channel IOR from the Cauchy equation fitted to `ior` (d-line) and the Abbe
  number (`cauchyIor`; `abbe ≤ 0` disables it);
- **thin shells** (`solid = false`: windows, bottle walls — exit ray parallel, shifted) vs. **solid
  bodies** (`solid = true` — a second refraction at the back, so a crystal ball shows the scene upside
  down);
- **Beer–Lambert** absorption (`transmittanceColor` after `transmittanceDistance`);
- **frosted** glass via `roughness` (disk blur + wide GGX lobe);
- reflections from the sky cube plus a screen-space lookup; GGX highlights of the sun and point
  lights (the glass pass uses the clustered light lists when clustering is on).

Presets such as `render::crystalGlass()` (n 1.70, Abbe 30, solid) are in `render/glass.hpp`.

## Usage

```cpp
auto& g = scene.root().createChild("ball").attach<scene::GlassComponent>();
g.mesh = &sphereMesh;                    // smooth normals matter
g.material = render::crystalGlass();
g.material.thickness = 0.26f;            // diameter of the solid body
scene.root().effects.enable(render::Effect::Glass);
// per frame: scene.fillFrame(frame, ...); renderer.setGlass(&frame.glass);
```

## Example

[G43–G45 tutorial](../en/tutorials/g43_g45_sea_fire_glass.md) · `fuhglgraphics_zombie_cave_screenshot`.

## Performance considerations

One forward draw per glass item over its screen area plus a refraction lookup into the HDR image.

## Limitations

Glass behind glass is not seen through glass; particles and flames *in front of* a glass item are
covered by it; glass casts no shadow.

## Related systems

[Reflections](reflections.md) · [Fire](fire.md) · [Materials](../concepts/materials.md)

## Source / Implementation

`render/glass.hpp`, `src/render/glass.cpp`, `shaders/deferred/glass.frag`, `glass.vert`;
tests `test_fx_physics`, `gl_smoke_fx`.
