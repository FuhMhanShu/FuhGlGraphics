# Reflections

Four reflection sources, used where each one is cheap and correct: environment (IBL), screen space
(SSR), planar (water) and the dedicated glass lookup. *(History: G3, G13, G16, G45.)*

![SSR on](../images/g16_ssr_on.png)

## Why does it exist?

Wet roads, metal, water and glass are recognised by what they reflect. No single technique covers
all of them.

## How it works

| Source | Used for | How |
| --- | --- | --- |
| IBL (`Ibl`) | rough/curved surfaces, ambient reflection | prefiltered `fuhgl::render::Environment` from a cubemap, sampled in the lighting pass |
| SSR (`Ssr`, G16) | smooth surfaces, wet ground | post pass after lighting/GI: ray march against the G-buffer depth, Fresnel × roughness × screen-edge mask. `ssrMaxSteps/Thickness/MaxDist/Strength`; `ssrWetnessBoost` couples it to wetness |
| Planar (`Water`, G13) | water | scene re-rendered from the mirrored camera into `refl` (RGBA16F, `waterReflectionScale`), clipped at the water plane; cheap lighting, no shadows |
| Glass (`Glass`, G45) | glass | sky cube + a screen-space lookup of the lit scene |

SSR falls back to the environment where the ray leaves the screen. Wetness raises SSR strength on
wet surfaces so puddles mirror their surroundings.

## Usage

```cpp
scene.root().effects.enable(render::Effect::Ssr);
scene.root().effects.params.ssrStrength = 0.8f;
// water: Effect::Water on + a scene::WaterComponent (see Water)
```

## Example

[G16 SSR](../en/tutorials/g16_ssr.md) · [G13 water](../en/tutorials/g13_water.md) ·
`fuhglgraphics_worldgen_screenshot --mode world --wet` (cobble streets mirror the sky).

## Performance considerations

SSR is a full-resolution ray march (`ssrMaxSteps`); the planar reflection re-renders geometry at a
reduced resolution — lower `waterReflectionScale` first.

## Limitations

SSR only sees what is on screen (no reflections of off-screen or back-facing geometry). The planar
reflection is per water plane, one surface per frame, and omits shadows.

## Related systems

[Water](water.md) · [Glass](glass.md) · [Lighting](lighting.md)

## Source / Implementation

`render/ssr.hpp`, `shaders/deferred/ssr_body.frag`, `reflection*.frag`, `render/deferred_renderer.hpp`.
