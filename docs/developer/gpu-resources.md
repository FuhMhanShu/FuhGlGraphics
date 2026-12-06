# GPU resources

One registry knows every GPU allocation of the engine. *(Milestone A4.)*

## How it works

`gpu::GpuResourceRegistry` (`gpu/gpu_resources.hpp`) records for each resource a debug name, category
(`GBuffer`, `PostGraph`, `Shadow`, `Reflection`, `Output`, `Probe`, `Particle`, `Skinning`, …), kind,
lifetime, format / size and estimated bytes, with per-category totals and peaks. It is layered on the
FuhGLCore RAII wrappers: the code keeps owning its `Texture` / `Renderbuffer` / `Buffer` and holds a
`TrackedResource` next to it. The handle registers on creation, labels the GL object (KHR_debug) and
unregisters on destroy or reset, so registration lifetime follows the resource.

- Thread-safe (one mutex), so streaming and upload threads can register too.
- `GpuResourceRegistry::shared()` is the process-wide default; own registries are possible for tests.
- Sizes are **estimates** from format × extent; drivers may pad or compress.

`gpu/gpu_assets.hpp` is the neighbouring stage that turns derived assets into GL meshes and textures,
deduplicated by key and tracked in the registry ([Asset pipeline](asset-pipeline.md)).

## Source / Implementation

`include/fuhglgraphics/gpu/gpu_resources.hpp`, `src/gpu/`.
