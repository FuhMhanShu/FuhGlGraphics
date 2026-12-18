# Web demo (W3b): FuhGlGraphics in the browser

`examples/web_demo` renders the G3 demo scene (terrain, PBR props, sunset sky + IBL, sun with
CSM shadows, point lights, TAA + tonemapping) in the browser with WebGL 2. It uses the same
`render::DeferredRenderer` and the same scene code as the native screenshot tool
(`examples/screenshot/demo_scene.hpp`). The browser window and GL loader come from FuhGLCore's
web SDK (Core W3a); FuhGlGraphics adds no browser code to the library.

![G3 demo scene in Chromium (WebGL 2)](../../images/web_demo_webgl2.png)

## Build

Requires the Emscripten SDK (CI pins 4.0.10).

```bash
source /path/to/emsdk/emsdk_env.sh
emcmake cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release
cmake --build build-web --parallel
python3 -m http.server 8000 --directory build-web/examples/web_demo
# open http://127.0.0.1:8000/fuhglgraphics_web_demo.html
```

Under Emscripten only the library and `examples/web_demo` are built; unit tests and tools stay
native. The browser smoke test is `tests/web/demo-smoke.mjs` (Playwright, workflow
`.github/workflows/web.yml`). It needs the page served at `http://127.0.0.1:8000/` and fails on
any WebGL error in the console.

## Pinned FuhGLCore revision

The web build fetches FuhGLCore at `FUHGLGRAPHICS_FUHGLCORE_WEB_GIT_TAG` (a tested commit with
the web SDK). Native builds keep using `FUHGLGRAPHICS_FUHGLCORE_GIT_TAG`. To move the pin forward:
build and run the smoke test against the new commit, then change the cache default in
`CMakeLists.txt`. Override it for one build with `-DFUHGLGRAPHICS_FUHGLCORE_WEB_GIT_TAG=<sha>`.
The current pin lives on a FuhGLCore branch that is not merged yet; move it to the merge commit
once the web SDK is on `main`.

## What the page checks

At frame 16 the demo checks the image: mean luminance > 40, less than 10 % black pixels, and sky
present. It writes the result to `document.documentElement.dataset` (`result`, `api`, `glError`,
`meanLum`, `sky`, `firstImageMs`, `frames`). After that the camera orbits the scene.

Local result in headless Chromium (SwiftShader): mean luminance 179, sky RGB 111/165/211, first
checked image after about 9 s, no WebGL errors. On a real GPU the first image is much faster.

## Fixes found by the browser port

WebGL is stricter than desktop GL. The port found three issues that are fixed in the renderer
for all platforms:

| Problem | Fix |
| --- | --- |
| G-buffer pass drew nothing: textures from the previous frame were still bound to sampler units while attached to the G-buffer FBO (WebGL feedback loop) | `releaseTextureUnits2D()` unbinds the 2D units before the G-buffer pass |
| All effects were off: `gl::version()` is 0.0 on ES/WebGL | `effectGlLevel()` treats ES 3.0+ (WebGL 2) as GL 3.3 for effect gating; `effectSupported(e, DeviceInfo)` uses the API when it is ES |
| Dummy shadow cube map rejected: `DEPTH_COMPONENT24` with `GL_FLOAT` | upload type `GL_UNSIGNED_INT` |

GPU skinning (needs GL 4.3) stays off in the browser; the renderer prints one warning for it.
