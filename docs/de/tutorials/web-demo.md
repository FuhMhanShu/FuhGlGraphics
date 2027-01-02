# Web-Demo (W3b): FuhGlGraphics im Browser

`examples/web_demo` rendert die G3-Demoszene (Terrain, PBR-Objekte, Abendhimmel + IBL, Sonne
mit CSM-Schatten, Punktlichter, TAA + Tonemapping) im Browser mit WebGL 2. Es nutzt denselben
`render::DeferredRenderer` und denselben Szenencode wie das native Screenshot-Tool
(`examples/screenshot/demo_scene.hpp`). Browserfenster und GL-Loader kommen aus dem Web-SDK
von FuhGLCore (Core W3a); die Bibliothek bekommt keinen Browser-Code.

![G3-Demoszene in Chromium (WebGL 2)](../../images/web_demo_webgl2.png)

## Bauen

Braucht das Emscripten-SDK (CI pinnt 4.0.10).

```bash
source /pfad/zu/emsdk/emsdk_env.sh
emcmake cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release
cmake --build build-web --parallel
python3 -m http.server 8000 --directory build-web/examples/web_demo
# http://127.0.0.1:8000/fuhglgraphics_web_demo.html öffnen
```

Unter Emscripten werden nur die Bibliothek und `examples/web_demo` gebaut; Unit-Tests und Tools
bleiben nativ. Der Browser-Test ist `tests/web/demo-smoke.mjs` (Playwright, Workflow
`.github/workflows/web.yml`). Er erwartet die Seite unter `http://127.0.0.1:8000/` und schlägt
bei jedem WebGL-Fehler in der Konsole fehl.

## Gepinnte FuhGLCore-Revision

Der Web-Build holt FuhGLCore auf `FUHGLGRAPHICS_FUHGLCORE_WEB_GIT_TAG` (ein getesteter Commit mit
Web-SDK). Native Builds nutzen weiter `FUHGLGRAPHICS_FUHGLCORE_GIT_TAG`. Pin vorziehen: gegen den
neuen Commit bauen und den Smoke-Test laufen lassen, dann den Cache-Default in `CMakeLists.txt`
ändern. Für einen einzelnen Build: `-DFUHGLGRAPHICS_FUHGLCORE_WEB_GIT_TAG=<sha>`. Der aktuelle Pin
ist `a7428f9` (FuhGLCore PR #88: Karten und Ausschnitt von `Material`).

## Was die Seite prüft

In Frame 16 prüft die Demo das Bild: mittlere Helligkeit > 40, unter 10 % schwarze Pixel, Himmel
sichtbar. Das Ergebnis steht in `document.documentElement.dataset` (`result`, `api`, `glError`,
`meanLum`, `sky`, `firstImageMs`, `frames`, `gbufferPasses`, `decalPixels`). Danach kreist die
Kamera um die Szene. Ein rotes Decal auf dem Terrain prüft den Decal-Pass (`decalPixels` zählt
seine Farbe im G-Buffer-Albedo).

## WG1: Geräte mit vier Draw-Buffern

Der G-Buffer hat sechs Farb-Targets. WebGL 2 garantiert nur vier Draw-Buffer und
Farb-Attachments. Meldet das Gerät weniger als sechs (`GL_MAX_DRAW_BUFFERS`,
`GL_MAX_COLOR_ATTACHMENTS`), zeichnet der Renderer die Geometrie zweimal: Pass 0 schreibt Albedo,
Normale, PBR und Emissive; Pass 1 schreibt Bewegung und Material-ID in einen zweiten Framebuffer,
mit Tiefentest gegen Pass 0 und ohne Tiefenschreiben. MSAA ist auf diesem Pfad aus. Alle späteren
Passes lesen dieselben Texturen wie vorher, das Bild ist also gleich
(`tests/gl_smoke_gbuffer_split.cpp` vergleicht beide Pfade: Bild, Material-IDs und Bewegung sind
exakt gleich).

- Fallback erzwingen: `renderer.setMaxGBufferDrawBuffers(4)` vor `create()`, oder `?gbuffer=4` in
  der URL der Web-Demo. `renderer.gBufferPasses()` meldet 1 oder 2.
- Kosten: Der Fallback zeichnet die Geometrie zweimal (Vertex-Arbeit und Shading von Pass 1).
- Float-Render-Targets: GLES / WebGL 2 brauchen `EXT_color_buffer_float`. Ohne die Erweiterung
  schlägt `create()` fehl und `createError()` nennt den Grund; die Web-Demo zeigt dann
  "unsupported".
- Decals lesen Albedo, Normale und Tiefe und schreiben gleichzeitig Albedo und Normale. Auf
  GLES / WebGL und im Fallback lesen sie stattdessen Kopien (`glBlitFramebuffer`), weil WebGL
  Zeichenaufrufe verwirft, die dieselbe Textur lesen und schreiben.

Lokal in Headless-Chromium (SwiftShader): Helligkeit 179, Himmel RGB 111/165/211, erstes
geprüftes Bild nach etwa 9 s, keine WebGL-Fehler. Auf einer echten GPU geht es deutlich schneller.

## WG1b: Referenzszenen

`examples/web_scenes` rendert vier Referenzszenen mit demselben Renderer; `?scene=` wählt eine
(`terrain`, `dungeon`, `character`, `props`), `&gbuffer=4` schaltet zusätzlich den WG1a-Fallback ein.

![WebGL-2-Referenzszenen: Terrain, Dungeon, Figur, Props](../../images/web_scenes_webgl2.png)

| Szene | Inhalt | Was die Seite prüft |
| --- | --- | --- |
| `terrain` | G20-`TerrainComponent` mit vier LOD-Stufen, Kisten, 600 Felsen in einem `InstanceBatch`, CSM-Sonne | die Felsen nutzen den CPU-Culling-Pfad (WebGL 2 hat keine Compute-Shader) und nur ein Teil wird gezeichnet (`visibleInstances`), `lodLevel` |
| `dungeon` | `generateDungeonLevel` (sechs Räume): Böden, Wände, Zierleisten, Epochen-Props, 26 Lichter (Clustered Lighting) | Props vorhanden, `items`, `lights` |
| `character` | generierter Mensch (`humangen`, Haare) läuft auf der Stelle: Gangpose, Rig, `anim::skinMeshCpu` in jedem Frame | das geskinnte Mesh bewegt sich (`skinDelta` > 5 cm) |
| `props` | acht generierte mittelalterliche Props mit ihren Licht-Hinweisen, CSM-Sonne | mindestens sechs Props |

Jede Szene prüft außerdem die mittlere Helligkeit, die Geometrie-Abdeckung (Pixel mit Material-ID
im G-Buffer) und GL-Fehler. `tests/web/scenes-smoke.mjs` lässt alle vier Szenen auf beiden
G-Buffer-Pfaden laufen und schlägt bei jedem WebGL-Fehler in der Konsole oder schwarzem Canvas fehl.

Lokal in Headless-Chromium (SwiftShader), auf beiden G-Buffer-Pfaden dieselben Werte:

| Szene | Aufbau | Erstes geprüftes Bild | Abdeckung | Szenenwerte |
| --- | --- | --- | --- | --- |
| terrain | 0,2 s | 6,6 s | 68 % | 325 von 600 Felsen sichtbar, LOD 0 |
| dungeon | 0,2 s | 6,5 s | 31 % | 217 Draw-Items, 26 Lichter |
| character | 2,7 s | 9,3 s | 53 % | 54 558 Vertices, skinDelta 0,49 m |
| props | 0,1 s | 5,9 s | 64 % | 8 Props, 3 Lichter |

Der Aufbau der Figur (Marching-Cubes-Oberfläche, Skin-Gewichte) ist in WebAssembly der langsamste
Schritt. Partikel behalten ihren CPU-Pfad (G5, nativ `gl_smoke_particles`); sie sind nicht Teil
dieser Szenen.

Die Browser-Tests verwenden zusätzlich `capture=1`: 25 echte Frames werden gerendert
(einschließlich der bisherigen Prüfungen in Frame 16 und der Animation), dann wird die
GL-Warteschlange einmal geleert. Canvas und Kontext bleiben erhalten, ohne weitere
Render-Aufträge abzugeben. Der Test prüft Frame-Nummer und GL-Status vor und nach dem
Compositor-Screenshot; dafür gelten maximal 120 Sekunden. So konkurriert SwiftShader
nicht ständig mit der Aufnahme. Normale URLs bleiben animiert. Fehlende Screenshots
und fehlgeschlagene Bild-/GL-Prüfungen werden nicht akzeptiert. Unit-Tests prüfen die
Aufnahmeregeln und die Weitergabe von Fehlern.

## WG2a: die nativen Effekt-Tests im Browser

WG2 bringt die Effekte nacheinander in den Browser. Der erste Schritt prüft alle auf einmal: Die
nativen `gl_smoke_*`-Tests (je Effekt oder Subsystem einer) werden ein zweites Mal mit Emscripten
gebaut, eine Seite pro Test (`tests/web_gl_smoke`), und laufen in Chromium auf WebGL 2. Es sind
dieselben Quellen mit denselben Prüfungen; `tests/gl_smoke_support.hpp` ersetzt nur zwei
Desktop-GL-Annahmen (`glAtLeast33()` statt `gl::version()`, das auf WebGL 0.0 ist, und
`readTexture()` statt `glGetTexImage`, das WebGL nicht hat).

```sh
emcmake cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release   # FUHGLGRAPHICS_BUILD_WEB_TESTS=ON
cmake --build build-web --target fuhglgraphics_web_gl_smoke
python3 -m http.server 8001 --bind 127.0.0.1 --directory build-web/web_gl_smoke &
node tests/web/gl-smoke-suite.mjs build-web/web_gl_smoke http://127.0.0.1:8001/ build-web/artifacts
```

Jede Seite führt `main()` synchron aus und meldet den Exit-Code. Die Suite vergleicht jedes
Ergebnis mit `tests/web/gl-smoke-expected.json` und schlägt bei jedem WebGL-Fehler in der Konsole
fehl. Sie schreibt `gl-smoke-results.json` / `.md` (Ergebnis und Zeit je Test); `web.yml` führt sie aus.

Ergebnis in Chromium (SwiftShader, 19.12.2026): **48 von 52 Tests bestehen, 4 überspringen sich**.

| Ergebnis | Tests |
| --- | --- |
| bestanden (48) | anim, atmosphere, bloom, ca, clusters, comic, decals, flame, flare, fx, g10, gbuffer_split, gi, gltf, gpu_assets, gpu_resources, hair_cloth, hbao, instancing, lighting, material_permutations, materials, parallax, particles, picking, probes, procedural, profiler, render, scan_asset, scene, serialize, shader_library, sim_fields, ssao, ssr, sss, streaming, surface_layers, temporal, terrain, tonemap, ui, vegetation, volumetric, water, weather, wetness |
| übersprungen (4), brauchen GL-4.3-Compute | culling (Hi-Z), gpu_skin (SSBO-Palette), shader_variants (Compute-Varianten), voxel_gi |

`gl_smoke_pi5` wird nicht gebaut (misst Raspberry-Pi-5-Treiber). Die ganze Suite dauert etwa
6 Minuten; am langsamsten sind `shader_library` (43 s, kompiliert jeden Shader), `streaming`
(21 s) und `gbuffer_split` (15 s). Diese Zeiten stammen von einem Software-Renderer und sind kein
Frame-Zeit-Budget; das misst WG2 gesondert.

Der Port fand außerdem zwei Testfehler, behoben in den Testquellen: `gl_smoke_scene` lud seine
Normal-Map hoch, ohne sie zu binden (auf Desktop-GL überschrieb das still eine Renderer-Textur;
WebGL lehnte es ab, weil diese Textur unveränderlich ist), und `gl_smoke_clusters` verlangte ein
Helligkeitsverhältnis nach dem Tonemapping von 1,2, das nativ bei 1,21 lag; jetzt prüft er, dass
der UBO-Pfad exakt den ersten 64 Lichtern entspricht und die übrigen 236 Licht beitragen.

## Gefundene Fehler

WebGL ist strenger als Desktop-GL. Diese Fehler sind für alle Plattformen behoben:

| Problem | Lösung |
| --- | --- |
| G-Buffer-Pass zeichnete nichts: Texturen des letzten Frames hingen noch an Sampler-Units und gleichzeitig am G-Buffer-FBO (WebGL-Feedback-Loop) | `releaseTextureUnits2D()` löst die 2D-Units vor dem G-Buffer-Pass |
| Alle Effekte aus: `gl::version()` ist auf ES/WebGL 0.0 | `effectGlLevel()` behandelt ES 3.0+ (WebGL 2) beim Effekt-Gating wie GL 3.3; `effectSupported(e, DeviceInfo)` nutzt bei ES die API |
| Dummy-Schatten-Cubemap abgelehnt: `DEPTH_COMPONENT24` mit `GL_FLOAT` | Upload-Typ `GL_UNSIGNED_INT` |
| Decals lasen den G-Buffer, in den sie schrieben (WebGL-Feedback-Loop) | auf GLES / WebGL Kopien lesen (WG1) |
| MSAA legte Multisample-Texturen an, die GLES / WebGL 2 nicht haben (GL-Fehler, schwarzes Bild) | MSAA ist auf GLES / WebGL mit Meldung aus; das Bild gleicht dem ohne MSAA (WG2a) |
| Asset-Laden, World-Streaming und die Thread-Pools der Generatoren starten `std::thread`; ohne pthreads bricht die Seite ab | `threading.hpp`: ohne Threads läuft alles im aufrufenden Thread (Streaming im synchronen Modus, `loadAsync` liefert eine fertige Future) (WG2a) |

GPU-Skinning (braucht GL 4.3) bleibt im Browser aus; der Renderer gibt dazu eine Warnung aus.
