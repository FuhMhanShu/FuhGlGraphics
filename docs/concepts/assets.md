# Assets

How models, textures and shaders get from files to the screen.

## Why does it exist?

Loading a glTF should not mean re-parsing it every start, and editing a shader include should only
rebuild what depends on it.

## How it works

Three layers, each usable alone:

1. **Loading** (`io/`): `io::loadGltf()` (glTF 2.0 `.gltf` / `.glb`), own PNG / JPEG decoders
   (`io/image.hpp`), a JSON parser (`io/json.hpp`). Pure CPU, no external libraries.
   `io::instantiateGltf()` maps a glTF scene onto the scene graph ([Journey 2](../tutorials/02-load-gltf.md)).
2. **Asset database** (`assets/`): stable ids per file (`.fggmeta` sidecars), content-hash change
   detection, importers, a content-addressed derived cache.
3. **GPU assets** (`gpu/`): derived meshes and textures become GL objects, deduplicated by derived key
   and tracked in the GPU resource registry.

The details are in [Asset pipeline](../developer/asset-pipeline.md) and
[GPU resources](../developer/gpu-resources.md). The editor's **Assets** tab browses a folder with
thumbnails; MCP offers `asset_list`, `asset_info`, `asset_import` in hosts that bind an asset database
([Automation](../editor/automation.md)).

## Usage

```cpp
io::GltfAsset asset;
std::string err;
io::loadGltf("model.glb", asset, &err);       // CPU only
```

## Limitations

Image decoders reject Adam7 PNG, progressive JPEG, arithmetic coding and CMYK with a message. glTF
compression extensions are not supported.

## Related

[Animation](animation.md) · [Scene system](scene-system.md)

## Source / Implementation

`include/fuhglgraphics/io/`, `assets/`, `gpu/`; tests `test_io_image`, `test_asset_database`, `test_gpu_assets`.
