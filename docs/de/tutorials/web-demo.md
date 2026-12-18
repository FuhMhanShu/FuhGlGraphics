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
liegt auf einem noch nicht gemergten FuhGLCore-Branch; nach dem Merge auf den Merge-Commit setzen.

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

## Gefundene Fehler

WebGL ist strenger als Desktop-GL. Drei Fehler sind im Renderer für alle Plattformen behoben:

| Problem | Lösung |
| --- | --- |
| G-Buffer-Pass zeichnete nichts: Texturen des letzten Frames hingen noch an Sampler-Units und gleichzeitig am G-Buffer-FBO (WebGL-Feedback-Loop) | `releaseTextureUnits2D()` löst die 2D-Units vor dem G-Buffer-Pass |
| Alle Effekte aus: `gl::version()` ist auf ES/WebGL 0.0 | `effectGlLevel()` behandelt ES 3.0+ (WebGL 2) beim Effekt-Gating wie GL 3.3; `effectSupported(e, DeviceInfo)` nutzt bei ES die API |
| Dummy-Schatten-Cubemap abgelehnt: `DEPTH_COMPONENT24` mit `GL_FLOAT` | Upload-Typ `GL_UNSIGNED_INT` |
| Decals lasen den G-Buffer, in den sie schrieben (WebGL-Feedback-Loop) | auf GLES / WebGL Kopien lesen (WG1) |

GPU-Skinning (braucht GL 4.3) bleibt im Browser aus; der Renderer gibt dazu eine Warnung aus.
