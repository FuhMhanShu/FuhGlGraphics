# Asset pipeline

Source asset → import settings → dependency graph → derived asset (content-addressed cache) → GPU asset.
Qt-free; the database part has no GL.

## How it works

- **`assets::AssetDatabase`**: every source file under the project root gets a sidecar `<file>.fggmeta`
  (JSON: a stable 128-bit id plus import settings). The id survives renames as long as the sidecar moves
  with the file.
- **Change detection**: size + mtime fast path, FNV-1a 64 content hash otherwise.
- **Importers** per extension produce derived bytes and report dependencies. Built in: shaders (the
  `#include` graph), glTF (external URIs), and pass-through for textures, `.glb`, scenes and others.
- **Generated assets**: `content::registerGeneratedAssetImporter(db)` adds an importer for `.fgasset` files
  (asset definitions of the [generator catalog](../world/asset-catalog.md)); the derived bytes are the
  generated asset as a `.glb`. See [generated assets in a project](../world/asset-catalog.md#generated-assets-in-a-project).
- **Incremental import**: the derived key is the hash of importer name + version, content, settings and
  the content of every dependency. Unchanged assets are never re-imported; identical inputs share one
  entry under `<cacheDir>/derived/<key>.bin`. State is saved in `<cacheDir>/assetdb.json`.
- **Async loading**: `loadAsync()` reads derived bytes on a worker thread.
- **GPU stage** (`gpu::GpuAssets`): derived mesh pack (`FGGM`) and texture (`FGGT`) formats become GL
  objects on the GL thread, deduplicated by derived key and tracked by the GPU resource registry;
  `reloadIfChanged(id)` recreates only assets whose key changed.
- **Geometry validation**: the existing FGGM reader checks the primitive count and both
  payload lengths against the remaining bytes before allocating. Indices must reference
  a vertex in the same primitive. Truncated/corrupt geometry leaves the previous output
  untouched. The separate FGGX glTF extras reader validates trailer lengths, nested counts,
  strings and array payloads before allocation, checks image dimensions and image/material
  indices (minus one means absent), and atomically replaces output only after the entire
  payload is decoded. The existing binary format is unchanged. These checks do not
  authenticate the cache or impose a caller-specific geometry or material budget.
- **MCP**: `asset_list`, `asset_info`, `asset_import` — only in hosts that bind `ToolHost::assets`
  ([Automation](../editor/automation.md)).

## Limitations

Importers exist for the types listed above only; other file types pass through unchanged. The `.fgasset`
importer is not registered by `AssetDatabase::open()` itself (the `assets` module does not know the
generators); the host calls `registerGeneratedAssetImporter` before the first scan.

## Source / Implementation

`include/fuhglgraphics/assets/`, `include/fuhglgraphics/gpu/gpu_assets.hpp`, `src/assets/`.
