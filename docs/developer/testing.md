# Testing

Two kinds of tests, selected by CTest label. No external test framework.

## How it works

| Label | Binary | Needs GL | Contents |
| --- | --- | --- | --- |
| `unit` | `fuhglgraphics_tests` (one binary) | no | CPU twins of shader math, procedural generators, streaming logic, serialisation, MCP catalog, determinism |
| `gl_context` | one `fuhglgraphics_gl_smoke_*` per area | yes | create a context, render a few frames, check pixels / counters |

- **Framework**: `tests/test_framework.hpp` provides `CHECK(cond)` and `CHECK_NEAR(a, b, eps)`; `tests/main.cpp`
  calls every `run…Tests()` function (declared in `tests/tests.hpp`) and returns non-zero on any failure.
- **GL smoke tests** return **77** when no context can be created; CTest treats that as *skipped*
  (`SKIP_RETURN_CODE 77`). `FUHGL_BACKEND=surfaceless` selects the headless backend; in CI on Linux the
  library is built with `-DFUHGL_LINUX_BACKEND=EGL` and Mesa llvmpipe.
- **Determinism**: `test_math_deterministic.cpp` and `test_worldgen_determinism.cpp` pin golden hashes of a
  generated world ([Procedural worlds](../concepts/procedural-worlds.md#determinism)).

## Usage

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build -L unit --output-on-failure
FUHGL_BACKEND=surfaceless ctest --test-dir build -L gl_context --output-on-failure
```

Add a unit test: create `tests/test_<area>.cpp` with a `void run<Area>Tests()`, declare it in
`tests/tests.hpp`, call it from `tests/main.cpp` and add the file to `tests/CMakeLists.txt`.
Add a GL smoke test: new `gl_smoke_<area>.cpp`, `add_executable`, `add_test` and
`set_tests_properties(... LABELS "gl_context" SKIP_RETURN_CODE 77)`.

## Limitations

The unit binary is a single process: a crash in one area hides the results of later ones. Pixel tests
under llvmpipe check coarse properties, not exact images.

## Related

[CI](ci.md) · [Development](development.md)

## Source / Implementation

`tests/`, `tests/CMakeLists.txt`.
