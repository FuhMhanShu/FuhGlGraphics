# Profiling

## How it works

`render::GpuProfiler` (owned by `DeferredRenderer`, `renderer.profiler()`) records nested scopes per
frame with CPU time and, when the driver has timer queries and the renderer was created with GL, GPU time
from a ring of queries (`create(useGl, framesInFlight = 3)`). Results arrive a few frames late.
Each scope also opens a KHR_debug group, so passes are named in RenderDoc / Nsight.

- `latest()` — the most recent fully resolved frame (`FrameProfile`, with per-frame counters).
- `averages()` — a `ProfileAccumulator`: per-name moving averages and worst case over a window of 32 frames.
- `gpuTimingAvailable()` tells whether GPU numbers are real; otherwise `gpuMs == -1`.
- `flush()` blocks until all frames are resolved (tests, screenshots).

The editor's **Profiler** tab and the MCP tool `render_graph_info` show the same data: pass timings, frame
time, render-graph VRAM, temporal and cluster statistics. VRAM per category comes from the
[GPU resource registry](gpu-resources.md).

## Usage

```cpp
renderer.profiler().setEnabled(true);
// … render frames …
for (const auto& s : renderer.profiler().averages().scopes())
    std::printf("%s  cpu %.2f ms  gpu %.2f ms\n", s.name.c_str(), s.cpuMs, s.gpuMs);
```

## Limitations

GPU timing needs timer queries (not on every driver / not under every software rasteriser).

## Source / Implementation

`include/fuhglgraphics/render/gpu_profiler.hpp`, `src/render/gpu_profiler.cpp`, `tools/editor/profiler.*`.
