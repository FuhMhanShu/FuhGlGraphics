# Installation

## Requirements

- A C++17 compiler (GCC, Clang, MSVC), CMake ≥ 3.20, Git (to fetch FuhGLCore).
- An OpenGL ≥ 3.3 context at run time. GL 4.3 additionally enables GPU particles, GPU skinning and GPU
  culling; below that the engine uses CPU fallbacks.
- No other dependencies: GL loading, window and math come from FuhGLCore; image decoding, JSON and glTF
  parsing are part of the library. The repository is Qt-free.

## Build

```sh
git clone https://github.com/FuhMhanShu/FuhGlGraphics.git
cd FuhGlGraphics
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

FuhGLCore is resolved in this order: `-DFUHGLGRAPHICS_FUHGLCORE_DIR=<path>` (local checkout) →
`find_package(FuhGLCore)` (installed) → FetchContent from GitHub
(`-DFUHGLGRAPHICS_FUHGLCORE_GIT_TAG=<ref>`, default `main`).

| Option | Default | Effect |
| --- | --- | --- |
| `FUHGLGRAPHICS_BUILD_TESTS` | ON | unit tests and GL smoke tests |
| `FUHGLGRAPHICS_BUILD_EXAMPLES` | ON | the screenshot / demo tools in `examples/` |
| `FUHGLGRAPHICS_BUILD_TOOLS` | ON | editor and MCP server in `tools/` |
| `FUHGLGRAPHICS_ENABLE_HARDENING` | ON | compiler / linker hardening flags (GNU / Clang) |
| `FUHGL_LINUX_BACKEND` | `X11` | Linux window backend (FuhGLCore): `X11` or `EGL` — use `EGL` for headless rendering |

## Verify

```sh
ctest --test-dir build -L unit --output-on-failure     # CPU tests, no GPU needed (takes minutes)
FUHGL_BACKEND=surfaceless ctest --test-dir build -L gl_context --output-on-failure
```

GL smoke tests report *skipped* when no context can be created. For headless Linux (CI, containers)
configure with `-DFUHGL_LINUX_BACKEND=EGL` and install a Mesa EGL implementation (Debian/Ubuntu:
`libegl1 libgl1 libgl1-mesa-dri libegl-mesa0`); `FUHGL_BACKEND=surfaceless` then selects it at run time.

## Use it from your project

```cmake
# installed package
find_package(FuhGlGraphics REQUIRED)
target_link_libraries(your_app PRIVATE FuhGlGraphics::fuhglgraphics)

# or as a subdirectory / FetchContent
add_subdirectory(FuhGlGraphics)
target_link_libraries(your_app PRIVATE FuhGlGraphics::fuhglgraphics)
```

Install with `cmake --install build --prefix <dir>`. One include covers the library:
`#include <fuhglgraphics/graphics.hpp>`; the procedural generators and world / simulation headers are
included separately where used (`<fuhglgraphics/procedural/worldgen.hpp>`, …).

## Next

[First render](first-render.md) · [Journey tutorials](../tutorials/README.md)
