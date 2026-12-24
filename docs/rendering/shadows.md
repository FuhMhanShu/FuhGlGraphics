# Shadows

Directional (single or cascaded), point-light cube and screen-space contact shadows, with a
selectable filter. *(History: G3, F45/F46 shadow kit of FuhGLCore.)*

![PCSS contact-hardening shadows](../images/g9_landscape_shadowkit_pcss.png)

## Why does it exist?

Shadows ground objects and carry the time of day. A world that is hundreds of metres wide needs
cascades; a campfire needs a point-light shadow; small props need contact shadows.

## How it works

The `shadows` pass runs before the G-buffer; the lighting pass samples the maps.

| Kind | Enable | Notes |
| --- | --- | --- |
| single depth map | `enableShadows(size)` | for small scenes |
| cascaded (CSM) | `enableCsmShadows(size, cascades)` | `shadowSnapToTexels` (texel-snapped cascades, less swimming), `shadowCascadeBlend` (cross-fade at splits) |
| point light (cube) | `enablePointShadow(lightIndex, size)` | one light; with clustered lighting the light is addressed by its global index, so lights beyond 64 can cast shadows |
| several lamps | `enableLampShadows(lamps, size)` | the nearest point lights with a range up to 60, at most 8; not together with VSM |
| contact | `contactShadowsEnabled = true` | screen-space ray march: `contactShadowStrength/MaxDist/Thickness/Steps` |

**Filters** (`setShadowFilter`): `Pcf3x3`, `Poisson`, `Pcss` (contact-hardening, `shadowLightSize`),
`Vsm` (`shadowMinVariance`). Bias: `shadowNormalOffset`, `shadowPcfRadius`.

The fitted scene bounds are set with `setShadowSceneBounds(center, radius)`; in a scene the same
values live in `EffectParams` (`shadowCenter`, `shadowRadius`, `shadowZNear/ZFar`, `shadowStrength`).
Meshes opt out with `MeshEntry::castShadow = false`; `InstanceBatch` keeps *all* transforms for the
shadow pass so off-screen casters still cast. `Effect::ShadowCulling` (P5, off by default) drops
the instances whose shadow cannot reach the view ([GPU culling](gpu-culling.md)).

## Usage

```cpp
renderer.enableCsmShadows(2048, 4);
renderer.setShadowFilter(fuhgl::render::ShadowFilter::Pcss);
renderer.shadowLightSize = 0.8f;
renderer.contactShadowsEnabled = true;
renderer.enablePointShadow(/*lightIndex=*/-1, 1024);    // first point light
renderer.enableLampShadows(6, 256);                      // lanterns and torches around lampShadowFocus
```

## Example

Landscape with all four filters: `fuhglgraphics_landscape_screenshot --shadow-filter pcss --light-size 0.8`
(CI renders `pcf3x3`, `pcss`, `vsm` and a lamp scene with point + contact shadows). Tutorial:
[G9](../en/tutorials/g9_scene_graph.md).

## Performance considerations

Shadow maps are redrawn every frame from the scene; cascades multiply the depth work. Use 1024–2048
and 3–4 cascades; PCSS and VSM cost more than PCF. Water never casts shadows; glass casts none.

**Lamp shadows** share one depth array (six layers per lamp) and the texture unit of the VSM moments, so no
extra unit is needed. `lampShadowUpdates` (default 2) maps are drawn again per frame, the oldest first: with six
lamps a moving shadow lags by up to three frames. Casters out of reach and those beside a cube face are skipped.
`lampShadowNear` leaves out what is close to the flame, e.g. the lantern itself.

## Limitations

One shadow-casting directional light, one cube-shadowed point light and up to 8 lamps. No virtual shadow maps
(deferred). Shadow maps are not aliasing candidates in the render graph.

## Related systems

[Lighting](lighting.md) · [Reflections](reflections.md) · [Renderer](../concepts/renderer.md)

## Source / Implementation

`include/fuhglgraphics/render/deferred_renderer.hpp` (shadow members), `shaders/deferred/lighting/shadow_kit.glsl`,
FuhGLCore `ShadowMap` / `CascadeShadowMap` / `CubeShadowMap`.
