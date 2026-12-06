# Render graph

The whole frame — reflection, shadows, G-buffer and the post chain — is a set of passes of one
`fuhgl::render::RenderGraph`. The graph class lives in FuhGLCore; FuhGlGraphics declares the passes.

## How it works

`DeferredRenderer` declares passes with named input and output resources. The graph compiles an
execution order, pools transient textures (FuhGLCore transient aliasing: resources with
non-overlapping lifetimes share a texture) and bypasses disabled *passthrough* passes (their output
then aliases input 0). Feedback passes (TAA) may read their own previous output.

`renderer.postGraphInfo()` returns a `RenderGraphInfo` snapshot: declared resources (size, format,
VRAM), passes with inputs / outputs, whether each ran last frame, averaged CPU / GPU times, the compiled
order and aliasing statistics. `frameGraphInfo()` is identical (kept for API compatibility). The
snapshot feeds the MCP tool `render_graph_info`, the editor **Profiler** tab, and can be exported with
`renderGraphToDot()` / `renderGraphToJson()`.

Custom passes: `DeferredRenderer::addPostPass()` ([Post-processing](../rendering/post-processing.md)).
The pass order is in [Deferred renderer](../rendering/deferred-renderer.md).

## Usage

```cpp
render::RenderGraphInfo info = renderer.postGraphInfo();
for (int i : info.order) std::printf("%s  gpu %.2f ms\n", info.passes[i].name.c_str(), info.passes[i].gpuMs);
```

## Limitations

Pass declarations are fixed when the renderer is created or resized; adding a post pass rebuilds the
GL resources (same path as `resize()`).

## Source / Implementation

`include/fuhglgraphics/render/render_graph_info.hpp`, `deferred_renderer.hpp`, `src/render/deferred_renderer.cpp`.
