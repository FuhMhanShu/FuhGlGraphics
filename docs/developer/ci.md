# Continuous integration

`.github/workflows/ci.yml` defines three jobs.

| Job | Platforms | What it does |
| --- | --- | --- |
| `build-and-test` | ubuntu, windows, macos | **layering check** and **documentation link check** (Linux only: `python3 tools/check_layering.py`, `python3 tools/check_doc_links.py`), configure, build, `ctest -L unit`, MCP server stdio smoke test |
| `gl-smoke` | ubuntu + Mesa EGL (llvmpipe) | build with `-DFUHGL_LINUX_BACKEND=EGL`, `ctest -L unit`, then `FUHGL_BACKEND=surfaceless ctest -L gl_context` |
| `docs-screenshots` | ubuntu + Mesa EGL | builds the screenshot tools and renders the reference images used by the docs |

## Layering check

`tools/check_layering.py` maps every `#include` (relative or `<fuhglgraphics/…>`) to a module and compares
the module graph with `tools/layering_baseline.json`. A **new** module-to-module edge fails the check; a
removed one is reported so you can tighten the baseline with `--update`. Options: `--report` (summary),
`--dot` (Graphviz), `--public` (headers only). See [Architecture](../concepts/architecture.md).



## Run locally

```bash
python3 -I tools/check_layering.py
```

## Related

[Testing](testing.md) · [Showcase](../showcase.md) (regenerating screenshots)

## Source / Implementation

`.github/workflows/ci.yml`, `tools/check_layering.py`, `tools/layering_baseline.json`.

## Documentation link check

`tools/check_doc_links.py` fails when a relative markdown link or `#anchor` does not resolve; it runs in the
`build-and-test` job next to the layering check.
