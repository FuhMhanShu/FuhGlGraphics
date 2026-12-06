# Coding guidelines

The rules that apply to code in this repository. Detailed conventions (layout, naming, CI) are in
[Development](development.md); working rules for contributors using an AI assistant are in
[CLAUDE.md](../../CLAUDE.md).

## Language and style

- **C++17** — do not raise the standard to C++20.
- No exceptions in the library: fallible functions return `bool` and, where useful, an error string
  (`std::string* err`).
- Comments and API docs are English, Doxygen style (`/// @brief`).
- Namespaces: `fuhglgraphics::<module>`; the module is the directory name under `include/fuhglgraphics/`.
- GL resources: RAII wrappers from FuhGLCore, registered with the [GPU resource registry](gpu-resources.md).

## Modules and layering

Include only downwards in the module graph ([Architecture](../concepts/architecture.md)).
`python3 tools/check_layering.py` fails CI on any new module-to-module edge; fix the include rather than
extending the baseline. Pure CPU modules (procedural generators, weather, simulation, `math/`) must not
include GL headers.

## Determinism

Code in the world-generation path uses `math::dmath` instead of `<cmath>` transcendental functions and
seeded generators — never `std::rand`, time or addresses. The golden hashes in
`tests/test_worldgen_determinism.cpp` must change only deliberately
([Procedural worlds](../concepts/procedural-worlds.md#determinism)).

## Characters

Characters are built in a fixed order, and every change starts at the earliest layer it touches:

1. **Joints / bones** for animation (`buildHumanSkeleton`: positions, lengths, bind pose) — proportions
   come from here first.
2. **Skeleton** (bone tissue, `addHumanAnatomy`: skull, spine, ribs, pelvis, limb bones).
3. **Muscles** (muscle layer on the bones).
4. **Skin** (fat and skin hull, face features, paint).
5. **Hair** last.

A shape problem is fixed on the layer that causes it (a wrong limb length in the joints, not by padding
the skin).

## Tests and docs

New behaviour comes with a unit test ([Testing](testing.md)). A documentation page that names a function,
parameter or file is checked against the code before it is merged; run `python3 tools/check_doc_links.py`.
