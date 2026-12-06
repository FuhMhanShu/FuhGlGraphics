# FuhGlGraphics

**Eine prozedurale Echtzeit-Welt-Engine für C++17** — ganze Welten aus einem Seed rendern, erzeugen,
simulieren und bearbeiten. Aufgebaut auf [FuhGLCore](https://github.com/FuhMhanShu/FuhGLCore)
(OpenGL, Fenster, Mathe), Qt-frei, ohne Drittanbieter-Abhängigkeiten.

![Eine Welt aus einem Seed](docs/images/g31_worldgen_panorama.png)

> 🇬🇧 **English version:** [README.md](README.md) · Deutsche Tutorials: [docs/de/tutorials/](docs/de/tutorials/README.md)

## Warum FuhGlGraphics?

Die meisten Render-Bibliotheken hören bei „zeichne dieses Mesh“ auf. FuhGlGraphics geht weiter:

- **Ein Seed, eine Welt.** `procedural::generateWorld()` baut Gelände, Flüsse, Biome, eine Stadt,
  Dörfer, Straßen, Brücken, Vegetation, Kleinkram und Umgebungsleben in einer gestuften Pipeline, die pro
  Seed und Parametern deterministisch ist und jede Stufe mit einem Welt-Hash fingerprintet.
- **Ein echter Renderer.** Ein Deferred-PBR-Renderer mit 34 registrierten Effekten auf einem
  Frame-Render-Graph mit Pass-Zeiten und VRAM-Buchhaltung.
- **Die Welt lebt.** Wetter, Bodenfeuchte, Vegetationswachstum und Feuer sind auf einem gemeinsamen Gitter
  gekoppelt und wirken auf das Bild zurück (nasse Straßen, Brandnarben, Flammen).
- **Alles ist ein Command.** Editor, MCP-Server und Code laufen durch dasselbe undo-fähige Command-System —
  deshalb kann ein LLM die Engine per MCP steuern.

## Die fünf Säulen

| Säule | Inhalt | Module |
| --- | --- | --- |
| **RENDER** | Deferred-Renderer, Wasser, Feuer, Glas, Nebel, Partikel, Animation | `render/ water/ particles/ anim/ probes/ shader/` |
| **GENERATE** | Gelände, Biome, Städte, Häuser, Straßen, Vegetation, Kreaturen | `procedural/` |
| **SIMULATE** | Wetter, Bodenfeuchte, Vegetation, Feuer | `weather/ world/ gpu/sim_fields` |
| **BUILD** | Szenengraph, Assets, Streaming, Commands | `scene/ io/ assets/ gpu/ command/` |
| **CONTROL** | Editor und MCP-Server (49 Tools) | `tools/editor mcp/ tools/mcp_server` |

Die Architektur im Detail (gemessener Modulgraph, bekannte Layering-Ausnahmen):
[docs/concepts/architecture.md](docs/concepts/architecture.md); die Lebenszyklen (Frame, Welt, Editor, MCP):
[docs/concepts/engine-overview.md](docs/concepts/engine-overview.md).

## Quick Start

Voraussetzungen: C++17-Compiler, CMake ≥ 3.20, OpenGL ≥ 3.3 (GL 4.3 aktiviert GPU-Partikel,
GPU-Skinning und GPU-Culling). FuhGLCore wird automatisch geholt.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure -L unit      # keine GPU nötig

# eine erzeugte Welt als PNG rendern (headless: FUHGL_BACKEND=surfaceless)
./build/examples/fuhglgraphics_worldgen_screenshot --prefix my_world --mode world --seed 7

# den Editor öffnen
./build/tools/editor/fuhglgraphics_editor
```

Eine Welt im Code erzeugen (reine CPU, kein GL-Kontext nötig):

```cpp
#include <fuhglgraphics/procedural/worldgen.hpp>
using namespace fuhglgraphics::procedural;

WorldGenParams p = worldPresetParams(/*seed=*/7);   // Stadt + Dörfer + Weiler + Straßen
GeneratedWorld world = generateWorld(p);
std::string fingerprint = worldHash(world).hex();   // gleicher Seed + Parameter => gleicher Hash
```

Als CMake-Paket einbinden:

```cmake
find_package(FuhGlGraphics REQUIRED)
target_link_libraries(your_app PRIVATE FuhGlGraphics::fuhglgraphics)
```

FuhGLCore wird in dieser Reihenfolge aufgelöst: `-DFUHGLGRAPHICS_FUHGLCORE_DIR=<Pfad>` → `find_package(FuhGLCore)`
→ FetchContent von GitHub. Vollständige Anleitung: [docs/getting-started/installation.md](docs/getting-started/installation.md).

## Dokumentation

Die Dokumentation ist englisch; die Tutorials gibt es auch auf Deutsch.

| Ich möchte … | Lesen |
| --- | --- |
| installieren und etwas sehen | [Getting started](docs/getting-started/installation.md) |
| einem geführten Weg folgen | [Journey-Tutorials](docs/tutorials/README.md) (6 Schritte: Szene → Welt → Simulation → KI) |
| die Engine verstehen | [Engine-Überblick](docs/concepts/engine-overview.md) · [Architektur](docs/concepts/architecture.md) |
| einen Render-Effekt nachschlagen | [docs/rendering/](docs/rendering/deferred-renderer.md) |
| einen Weltgenerator nachschlagen | [docs/world/](docs/world/world-generation.md) |
| ein Feature im Detail lernen | [Feature-Tutorials (deutsch)](docs/de/tutorials/README.md) · [G-Nummern-Index](docs/project/feature-index.md) |
| beitragen | [docs/developer/](docs/developer/development.md) |
| den Plan sehen | [Roadmap](docs/project/roadmap.md) · [Changelog](CHANGELOG.md) |

Alle Seiten: [docs/README.md](docs/README.md). Die frühere Statustabelle „G1–G11 … G47“ ist in den
[G-Nummern-Index](docs/project/feature-index.md) umgezogen.

## Showcase

[docs/showcase.md](docs/showcase.md) zeigt die Engine als Szenarien — ein Seed wird zur Welt, ein Frame
durchläuft den Render-Graph, ein Gewitter wird zum Flächenbrand. Alle fünf Demos rendert
`tools/render_showcase.sh`.

## Entwicklung

```sh
cmake -S . -B build -DFUHGLGRAPHICS_BUILD_TESTS=ON
ctest --test-dir build -L unit                 # reine CPU-Tests (kein GL-Kontext)
ctest --test-dir build -L gl_context           # headless GL-Smoke-Tests (Mesa llvmpipe reicht)
python3 tools/check_layering.py                # Modul-Abhängigkeitswächter
python3 tools/check_doc_links.py               # Dokumentations-Links
```

Optionen: `-DFUHGLGRAPHICS_FUHGLCORE_DIR=<Pfad>`, `-DFUHGLGRAPHICS_BUILD_EXAMPLES=OFF`,
`-DFUHGLGRAPHICS_BUILD_TOOLS=OFF`, `-DFUHGLGRAPHICS_ENABLE_HARDENING=OFF`. Konventionen, Aufbau, CI:
[docs/developer/development.md](docs/developer/development.md).

Sicherheitslücke gefunden? Bitte privat melden — siehe [SECURITY.md](SECURITY.md).

## Roadmap

Der Plan ist Integration, nicht Feature-Anzahl: den Pfad Streaming → GPU-getriebenes Rendering abschließen,
die Spezialmaterialien (Wasser, Glas, Feuer, Gelände) auf den gemeinsamen Material-Block bringen und
Simulation und Weltgenerierung über das Command-System zugänglich machen, damit MCP sie steuern kann.
Siehe [docs/project/roadmap.md](docs/project/roadmap.md).

## Lizenz

MIT — siehe [LICENSE](LICENSE).
