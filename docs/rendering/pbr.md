# PBR

Physically based shading: surfaces are described by albedo, metalness and roughness and lit with a
microfacet BRDF under real light units. *(History: G3.)*

## Why does it exist?

PBR makes materials behave consistently under any light — sun, lamp, fire, overcast sky — so scenes
generated procedurally do not need per-light tuning.

## How it works

- Per pixel the lighting pass reads albedo, metallic, roughness, AO and emission from the G-buffer
  and evaluates direct light from FuhGLCore `Light`s (directional, point, spot) plus image-based
  lighting from a prefiltered environment (`fuhgl::render::Environment`, built from a cubemap).
- Extensions in the same pass: SH light probes (diffuse indirect), subsurface wrap diffuse for thin
  materials (`MeshEntry::subsurface`, `Effect::Subsurface`), parallax occlusion mapping in the
  G-buffer pass, procedural sky for background pixels.
- HDR in, tonemapped out: the lit image is RGBA16F; exposure and the tonemap operator are applied at
  the end ([Post-processing](post-processing.md)).
- The material model is documented in [Materials](../concepts/materials.md).

## Usage

```cpp
scene::MeshEntry& e = node.attach<scene::MeshComponent>().addMesh(&mesh);
e.albedo = {0.83f, 0.66f, 0.24f};  e.metallic = 1.f;  e.roughness = 0.22f;   // gold
e.normalMap = &normalTex;                                                    // optional
scene.root().effects.enable(render::Effect::Ibl);
frame.view.env = &environment;                                               // IBL source
```

## Example

[G3](../en/tutorials/g3_deferred_renderer.md) (metal sphere + torus in the demo scene),
[G9](../en/tutorials/g9_scene_graph.md), [G7 light probes](../en/tutorials/g7_light_probes.md).

## Performance considerations

Lighting cost scales with lights per pixel (≤ 64 on the default path; clustered lighting beyond).
IBL is a texture fetch, cheap; probes add a 3D-texture lookup.

## Limitations

No clearcoat or anisotropy; subsurface is a single factor. See the gaps listed in
[Materials](../concepts/materials.md).

## Related systems

[Lighting](lighting.md) · [Materials](../concepts/materials.md) · [Deferred renderer](deferred-renderer.md)

## Source / Implementation

`shaders/deferred/lighting/pbr.glsl`, `main.glsl`, `render/material_block.hpp`.
