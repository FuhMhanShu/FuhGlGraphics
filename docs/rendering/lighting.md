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
| Terrain layers | `TerrainLayers` (P2) | the terrain material id becomes grass / dirt / rock / mud by slope, height above `mudLevel`, moisture (sim field or noise) and noise patches; height blend along the layer relief, detail normal fading with distance, triplanar rock. `DeferredRenderer::terrainLayers`, scene params `terrainLayer*` |
| Surface wear | `SurfaceWear` (P2) | edge wear on convex edges (curvature from G-buffer normals + depth), grime in concave corners and occluded cavities, moss and dust on upward faces, for the material ids in `surfaceWear.materialMask`. Scene params `wear*` |
| Sky | `Sky` (G38) | procedural sky for background pixels, driven by the weather uniform block |
| Atmosphere | `Atmosphere` (P3) | single-scattering Rayleigh + Mie + ozone sky (analytic Chapman transmittance, approximate multiple scattering) for background pixels, aerial perspective on the geometry (distant hills fade into blue haze), directional lights tinted by the transmitted sun (warm, dim low sun), ambient from the sky hemisphere, volumetric-cloud colours from the sun transmittance. `DeferredRenderer::atmosphere`, scene params `atmosphere*` |
| Cloud shadows | `CloudShadows` (P3) | the sun light marches the volumetric cloud slab from each surface point toward the sun; needs `Sky` with volumetric clouds (a weather system). `cloudShadowStrength` |

Pure CPU twins of the wetness, tonemap, volumetric, sky, terrain-layer and wear math live in
`render/wetness.hpp`, `render/surface_layers.hpp` etc.
and are unit-tested without a GL context.

## Usage

```cpp
scene.root().effects.enable(render::Effect::Hbao);
scene.root().effects.enable(render::Effect::Wetness);
scene.root().effects.params.wetnessAmount = 0.9f;
// rain-driven: scene::WeatherComponent sets the wetness lag for you

// P2: terrain material layers + material wear
scene.root().effects.enable(render::Effect::TerrainLayers);
scene.root().effects.params.terrainLayerMaterialId = 1;     // TerrainComponent default id
scene.root().effects.params.terrainLayerMudLevel = 2.f;     // world y of the wet low ground
scene.root().effects.enable(render::Effect::SurfaceWear);
scene.root().effects.params.wearMaterialMask = 1 << 2;      // only props with material id 2
```

![P2: plain (top) vs terrain layers + surface wear (bottom)](../images/p2_surface_compare.png)

```cpp
// P3: physical atmosphere + cloud shadows (clouds need Effect::Sky and a weather system)
scene.root().effects.enable(render::Effect::Atmosphere);
scene.root().effects.enable(render::Effect::CloudShadows);
scene.root().effects.params.atmosphereHaze = 1.5f;        // Mie haze multiplier
scene.root().effects.params.atmosphereAerialScale = 4.f;  // air metres per world metre
```

![P3: gradient sky (left), atmosphere + cloud shadows at noon (middle), evening (right)](../images/p3_atmosphere_compare.png)

| HBAO (G31) | Screen-space GI (G34) | Subsurface (G33) |
| --- | --- | --- |
| ![HBAO in a courtyard of crates](../images/postfx_hbao.png) | ![Red bounce light from a sunlit wall on a white box](../images/postfx2_gi.png) | ![A thin backlit panel glows on the camera side](../images/postfx2_sss.png) |

Rendered by `fuhglgraphics_postfx_screenshot --prefix postfx` and `fuhglgraphics_postfx2_screenshot --prefix postfx2`
(each also writes the effect-off shot). All lighting demos: [tech demos](../demos.md#renderer-lighting-shadows-global-illumination).

## Example

[G15 SSAO](../en/tutorials/g15_ssao.md) · [G22 wetness](../en/tutorials/g22_wetness.md) ·
[G7 probes](../en/tutorials/g7_light_probes.md) · [weather](../en/tutorials/g38_weather.md)

## Performance considerations

AO and GI are full-resolution passes over the G-buffer; HBAO costs more than SSAO. Wetness and
weathering are branches inside the lighting shader and cost nothing when off. Terrain layers
evaluate ~30 value-noise lookups per terrain pixel (three times the layer relief for the detail
normal; the detail part stops beyond `detailFadeDistance`); surface wear reads four extra depth
and normal samples per worn pixel. The atmosphere integrates `skySteps` (16) samples per sky
pixel and `aerialSteps` (6) per lit pixel (each with two Chapman transmittances, no LUT, because
the lighting pass has no free texture unit); cloud shadows cost `CloudShadowSettings::samples`
(4) noise lookups per lit pixel for the sun only.

## Limitations

Screen-space terms cannot see off-screen geometry. Terrain layers and wear are procedural
(value noise, no texture sets yet) and change only the lighting inputs: SSAO, SSR and the
G-buffer normal do not see the detail normal. Wear curvature is screen-space, so very thin
edges far away lose their wear. The atmosphere is single scattering with an approximate multiple-scattering term,
and `aerialScale` exaggerates the distance on purpose (game-sized worlds); reflections (SSR
fallback, water, probes) still use the gradient sky. Since P3 the volumetric clouds are anchored
in the world (camera height counts). Wetness has no per-material porosity yet
([Materials](../concepts/materials.md#duplicates-and-gaps-found)).

## Related systems

[Shadows](shadows.md) · [PBR](pbr.md) · [Simulation](../concepts/simulation.md) · [Weather](../world/weather.md)

## Source / Implementation

`shaders/deferred/lighting/` (`main.glsl`, `ssao.glsl`, `probes.glsl`, `wetness.glsl`,
`weathering.glsl`, `surface_layers.glsl`, `atmosphere.glsl`, `sky.glsl`), `shaders/deferred/gi.frag`,
`render/wetness.hpp`, `render/surface_layers.hpp`, `render/atmosphere.hpp`, `probes/light_probes.hpp`.
Screenshot tools: `fuhglgraphics_surface_layers_screenshot`, `fuhglgraphics_atmosphere_screenshot`.
