# Lighting

Direct lights, indirect light and everything that modulates the lit image per pixel: ambient
occlusion, light probes, screen-space GI, subsurface, wetness and weathering.
*(History: G3, G7, G15, G22, G31, G33, G34.)*

![Wetness off / on](../images/g22_wetness_wet.png)

## Why does it exist?

Direct light alone looks flat. These terms add contact, colour bleeding and surface state — and
wetness/weathering are what make the simulation visible.

## How it works

| Term | Effect | What it does |
| --- | --- | --- |
| Direct lights | — | FuhGLCore lights; ≤ 64 in the UBO loop, `lighting.clusteredLights` for more (CPU-binned clusters, glass uses them too) |
| Ambient occlusion | `Ssao` (G15), `Hbao` (G31, preferred) | hemisphere kernel / horizon-based AO from normal + depth, sampled by the lighting pass. Params: `ssaoRadius/Intensity/Bias/Samples`, `hbaoRadius/Bias/Directions/Steps/Power` |
| Light probes | `LightProbes` (G7) | SH L2 grid baked on the CPU (`probes::LightProbeGrid`), 3D-texture sampling → diffuse colour bleeding. `LightProbeComponent` |
| Screen-space GI | `Gi` (G34) | cone march against the lit HDR buffer after lighting. `giStrength/Cones/Steps/MaxDist/Thickness` |
| Subsurface | `Subsurface` (G33) | wrap diffuse + back-lit translucency from `pbr.a` (leaves, wax, skin) |
| Wetness | `Wetness` (G22) | roughness and albedo modulation with a noise puddle mask on up-facing surfaces + SSR boost. `wetnessAmount/Puddle/NoiseScale`; `wetnessFromSimField` reads the simulation's surface-wetness channel per pixel |
| Weathering | `Weathering` (G31) | moss/lichen on north and up faces, soil splash in the lowest ~2 m, rain streaks; gated by material id |
| Sky | `Sky` (G38) | procedural sky for background pixels, driven by the weather uniform block |

Pure CPU twins of the wetness, tonemap, volumetric and sky math live in `render/wetness.hpp` etc.
and are unit-tested without a GL context.

## Usage

```cpp
scene.root().effects.enable(render::Effect::Hbao);
scene.root().effects.enable(render::Effect::Wetness);
scene.root().effects.params.wetnessAmount = 0.9f;
// rain-driven: scene::WeatherComponent sets the wetness lag for you
```

## Example

[G15 SSAO](../en/tutorials/g15_ssao.md) · [G22 wetness](../en/tutorials/g22_wetness.md) ·
[G7 probes](../en/tutorials/g7_light_probes.md) · [weather](../en/tutorials/g38_weather.md)

## Performance considerations

AO and GI are full-resolution passes over the G-buffer; HBAO costs more than SSAO. Wetness and
weathering are branches inside the lighting shader and cost nothing when off.

## Limitations

Screen-space terms cannot see off-screen geometry. Wetness has no per-material porosity yet
([Materials](../concepts/materials.md#duplicates-and-gaps-found)).

## Related systems

[Shadows](shadows.md) · [PBR](pbr.md) · [Simulation](../concepts/simulation.md) · [Weather](../world/weather.md)

## Source / Implementation

`shaders/deferred/lighting/` (`main.glsl`, `ssao.glsl`, `probes.glsl`, `wetness.glsl`,
`weathering.glsl`, `sky.glsl`), `shaders/deferred/gi.frag`, `render/wetness.hpp`, `probes/light_probes.hpp`.
