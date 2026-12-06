# 2 — Load a glTF model

**Goal:** bring an existing 3D model into the scene graph and render it with the same pipeline as in step 1.

## What you need to know

`io::loadGltf()` parses a `.gltf` / `.glb` file into plain CPU data (no GL context needed).
`io::instantiateGltf()` then creates one scene node per glTF node — with transform, a mesh entry per
primitive, materials and textures — under a parent node you choose. That step needs a GL context.
Skins and animation clips end up in `GltfGpuResources` (`player`, `skeletons`) — see the
[G4](../en/tutorials/g4_gltf_loader.md) and [G6](../en/tutorials/g6_animation.md) tutorials.

## Get a model

The repository ships no model. Any `.glb` works, for example a CC0 model from Kenney.nl. You can also
make one yourself: build a scene in the [editor](../editor/scene-editor.md) with *Add → Box / Sphere*
and use *File → Export glTF (.glb)…* (only meshes the editor created are exported).

## The code

Add to the program of step 1, after the scene graph is built and a GL context exists:

```cpp
// <fuhglgraphics/io/gltf.hpp> is part of <fuhglgraphics/graphics.hpp>

io::GltfAsset asset;
std::string err;
if (!io::loadGltf("model.glb", asset, &err)) {          // pure CPU
    std::fprintf(stderr, "loadGltf: %s\n", err.c_str());
    return 1;
}
std::printf("%zu meshes, %zu materials, %zu images\n",
            asset.meshes.size(), asset.materials.size(), asset.images.size());

scene::Node& model = scene.root().createChild("model");
model.translation = {0.f, 0.f, 0.f};
io::GltfGpuResources gpu;                                // owns the GL meshes/textures: keep alive
if (!io::instantiateGltf(asset, scene, gpu, &model, &err)) {
    std::fprintf(stderr, "instantiateGltf: %s\n", err.c_str());
    return 1;
}
```

`gpu` must outlive the scene — it owns the GL objects the nodes point to. External image files are
resolved relative to the model file (keep `Textures/` next to it).

The finished tool is `examples/gltf_demo/main.cpp`:

```sh
./build/examples/fuhglgraphics_gltf_demo --model model.glb --out model.png --size 4 --azimuth 35
```

## Result

The model stands at the origin, lit by the sun and sky. Skinned models can be animated:
`gpu.player.update(dt)` per frame ([G6](../en/tutorials/g6_animation.md)).

## Limits

glTF compression extensions, point/line primitives and alpha BLEND are not supported (BLEND renders
opaque) — see the header comment in `include/fuhglgraphics/io/gltf.hpp`.

Next: [3 — A living scene](03-living-scene.md).
