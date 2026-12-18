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
`meanLum`, `sky`, `firstImageMs`, `frames`). Danach kreist die Kamera um die Szene.

Lokal in Headless-Chromium (SwiftShader): Helligkeit 179, Himmel RGB 111/165/211, erstes
geprüftes Bild nach etwa 9 s, keine WebGL-Fehler. Auf einer echten GPU geht es deutlich schneller.

## Gefundene Fehler

WebGL ist strenger als Desktop-GL. Drei Fehler sind im Renderer für alle Plattformen behoben:

| Problem | Lösung |
| --- | --- |
| G-Buffer-Pass zeichnete nichts: Texturen des letzten Frames hingen noch an Sampler-Units und gleichzeitig am G-Buffer-FBO (WebGL-Feedback-Loop) | `releaseTextureUnits2D()` löst die 2D-Units vor dem G-Buffer-Pass |
| Alle Effekte aus: `gl::version()` ist auf ES/WebGL 0.0 | `effectGlLevel()` behandelt ES 3.0+ (WebGL 2) beim Effekt-Gating wie GL 3.3; `effectSupported(e, DeviceInfo)` nutzt bei ES die API |
| Dummy-Schatten-Cubemap abgelehnt: `DEPTH_COMPONENT24` mit `GL_FLOAT` | Upload-Typ `GL_UNSIGNED_INT` |

GPU-Skinning (braucht GL 4.3) bleibt im Browser aus; der Renderer gibt dazu eine Warnung aus.
