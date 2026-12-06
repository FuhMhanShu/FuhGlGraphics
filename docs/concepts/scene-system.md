# Scene system

`scene::Scene` is the engine's central data structure: a tree of nodes with components. The
renderer, the editor, the serializer, picking and the MCP tools all work on it.

## Why does it exist?

The renderer only knows flat draw items. Something has to own transforms, hierarchy, lifetimes and
the *meaning* of "this node is a lake / a campfire / the weather". The scene graph is that owner, and
`fillFrame()` is the seam to the renderer.

## How it works

- **Node** (`scene/node.hpp`): local TRS + cached world transform, children, a polymorphic list of
  components, per-node `Effects` and an `instancing` property (grid / random layouts, one instanced
  draw call per node).
- **Components** (`scene/component.hpp`):

| Component | Role |
| --- | --- |
| `MeshComponent` | several `MeshEntry` per node: mesh, material fields, textures, LOD, shadow flag, material id |
| `LightComponent`, `CameraComponent` | lights and the view |
| `ParticleEmitterComponent`, `AnimationComponent` | GPU particles; animation player + skeleton |
| `LightProbeComponent`, `DecalComponent` | SH probe grid; deferred decal boxes |
| `WaterComponent`, `FireComponent`, `GlassComponent` | water surface, volumetric fire, glass items |
| `WeatherComponent` | a `weather::WeatherSystem` that drives sky, fog, rain, lightning |
| `TerrainComponent` | LOD terrain mesh + `heightAt()` for placing objects |

- **Runtime view** (`scene/runtime_view.hpp`): a flat, pre-order array of node records rebuilt when
  the graph structure changes and updated linearly per frame. `fillFrame` and the MCP scene queries
  read it instead of recursing through the tree (measured −56 % instructions on the hot path; the
  super-linear 100k-node scaling is gone). Change tracking is opt-in.
- **`Scene::fillFrame(frame, camera, w, h, cull)`** updates world transforms and AABBs, frustum-culls
  and fills `FrameData`: the `SceneView` for the renderer plus parallel `materialIds` / `castShadow`
  arrays, merged `Effects`, decals, water, fires, glass, skins, weather and instance batches.
- **Picking** (`scene/picking.hpp`): `scene::pick()` casts a camera ray, culls on world AABBs, and runs
  Möller–Trumbore on `MeshEntry::meshData`.
- **Serialization** (`scene/serialize.hpp`): Scene ↔ JSON (`saveScene` / `loadScene`); GL objects are
  stored as references (primitive spec or file path) and re-created on load. This is the `.fasset`
  format of the editor.

## Usage

```cpp
scene::Scene scene;
scene.root().effects.enable(render::Effect::Tonemap);
scene::Node& hero = scene.root().createChild("hero");
scene::MeshEntry& e = hero.attach<scene::MeshComponent>().addMesh(&mesh);
e.albedo = {0.9f, 0.4f, 0.2f};  e.roughness = 0.4f;
scene.root().createChild("sun").attach<scene::LightComponent>().light =
    fuhgl::render::Light::directional({-0.6f, -1.f, -0.4f}, {1.f, 0.9f, 0.8f}, 3.f);
```

Tutorial: [G9 scene graph](../en/tutorials/g9_scene_graph.md).

## Performance considerations

Use `Node::instancing` or an `InstanceBatch` for many copies; keep `cull = true` in `fillFrame`;
`updateWorldTransforms()` is incremental on the runtime view.

## Limitations

- One `WaterComponent` surface and the first `WeatherComponent` win per frame.
- GL-owning data (meshes, textures) is owned by the application or a resolver, not by the scene.
- A second scene graph is deliberately not planned (see [roadmap](../project/roadmap.md)).

## Related systems

[Renderer](renderer.md) · [Serialization tutorial](../en/tutorials/g19_serialization.md) ·
[Editor](editor.md) · [Assets](assets.md)

## Source / Implementation

`include/fuhglgraphics/scene/`, `src/scene/`, tests `test_scene`, `test_scene_runtime`,
`test_serialize`, `test_picking`.
