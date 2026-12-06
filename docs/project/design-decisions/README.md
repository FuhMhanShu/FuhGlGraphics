# Design decisions

Short records of decisions that shape the code. Each entry: decision, reason, consequence.

| Decision | Reason | Consequence |
| --- | --- | --- |
| **One static library**, 19 modules inside | simple consumption (`FuhGlGraphics::fuhglgraphics`) | module boundaries are enforced by convention and by `tools/check_layering.py`, not by the build system |
| **Build on FuhGLCore** (GL loader, window, math, render graph) | no own windowing / loader / math | engine code stays small; FuhGLCore changes can break it |
| **C++17**, no C++20 | portability ([CLAUDE.md](../../../CLAUDE.md)) | no concepts / ranges / modules |
| **Qt-free** (since 2026-12) | one stack for editor, tests and CI | own UI layer (G41) instead of Qt Widgets ([editor roadmap](../editor-roadmap.md)) |
| **Deferred renderer**, one pass graph per frame | many lights, screen-space effects | transparent items (water, glass, fire, particles) are forward passes over the lit HDR image |
| **Everything is a command** | undo, edit log, one path for UI / console / MCP | state changes bypassing commands are bugs |
| **World generation on the CPU, per seed, no GL** | testable, streamable, reproducible | determinism is a tested property only within the limits in [Procedural worlds](../../concepts/procedural-worlds.md#determinism) |
| **`-ffp-contract=off` + `math::dmath`** | no fused-multiply-add differences between compilers | slightly slower generation maths; golden hashes in `test_worldgen_determinism` |
| **Layering baseline file** | prevent new cycles without a big-bang refactor | existing edges are allowed; new ones fail CI |
| **Docs migrated, not deleted** | links and history stay valid | G-numbers live on in the [feature index](../feature-index.md) |
