# Image → 3D scene ("photo to scene") — Requirements

Status: **planned** (draft 2026-12-12, not yet agreed with maintainer). Language of this document: English.
IDs `IS-*` (FuhGlGraphics) and `F58`–`F63` (FuhGLCore, planned) are new and imply no shipped feature.

## 1. Goal

From a single photo (PNG/JPEG), the editor builds an editable 3D scene:

- a camera that matches the photo (intrinsics + pose, gravity-aligned),
- the environment (ground/terrain, walls/floor indoors, sky/environment light, sun),
- **every recognised object as its own asset** in the project (asset browser, `AssetDatabase`)
  and as a node in the scene graph, placed at the right position, orientation and size,
- full editability afterwards: every result is created through commands (undo/redo), objects can be
  re-classified, replaced by another asset, re-reconstructed or deleted.

The same pipeline is reachable from the editor UI, the MCP catalog (`AI -> MCP -> Command -> Engine`)
and headless (CLI / tests).

## 2. Non-goals

- No photogrammetry from many images in v1 (multi-view is a later extension, see §9).
- No real-time video / AR tracking.
- No pixel-exact reproduction of the photo; the goal is a plausible, editable, game-ready scene.
- No new mandatory third-party library in `fuhglgraphics` or `fuhglcore` (N1 stays): ML models run
  through an optional, exchangeable backend (IS-3). No model weights vendored (N7).
- Gameplay semantics (collision rules, interactions) stay outside FuhGlGraphics.

## 3. Pipeline overview

```
Photo (PNG/JPEG + EXIF)
   ↓ IS-1  Import + normalisation (orientation, sRGB→linear, downscale to analysis size)
   ↓ IS-4  Camera estimation (EXIF focal length / vanishing points / horizon / user override)
   ↓ IS-5  Depth estimation (relative → metric via scale anchors)
   ↓ IS-6  Segmentation: semantic (ground, wall, sky, water, vegetation, …) + instances
   ↓ IS-7  Object recognition → class + confidence → asset taxonomy
   ↓ IS-8  Per object: point cloud → oriented 3D box (OBB), size, yaw, contact with ground
   ↓ IS-9  Asset strategy: library match │ parametric generator │ reconstructed proxy │ placeholder
   ↓ IS-10 Environment: ground/terrain, room planes, sky/env map, inpainting of occluded areas
   ↓ IS-11 Light + material estimation (sun direction, ambient, albedo de-lighting)
   ↓ IS-12 Scene assembly as one undoable macro command + assets written to the project
ImageSceneResult (CPU data) → Editor / MCP / serialization
```

Every stage reads only what earlier stages produced (like `generateWorld`). Stages run on the CPU,
without a GL context (PA-4 pattern); only preview and GPU acceleration need GL.

## 4. Functional requirements — FuhGlGraphics

### 4.1 Core library (new module `vision/`, namespace `fuhglgraphics::vision`)

| ID | Requirement | Acceptance |
| --- | --- | --- |
| IS-1 | **Image import + normalisation**: PNG/JPEG via existing `io/png`, `io/jpeg`; new EXIF reader in `io/` (APP1: orientation, focal length, 35 mm equivalent, sensor size if present, make/model); apply orientation; sRGB→linear; configurable analysis resolution (default long edge 1024 px) while textures keep full resolution; reject > `maxTextureSize` gracefully (bool + log, no exceptions) | EXIF fixtures (all 8 orientations, missing EXIF, broken APP1); round-trip test against known pixels |
| IS-2 | **Data model** `vision::ImageSceneResult` (plain CPU data): `CameraEstimate`, depth map (float, + confidence), semantic label map, `DetectedObject[]` (id, class, confidence, 2D box, mask, 3D OBB, chosen asset strategy, asset ref, provenance), environment description, light estimate; versioned; stage-by-stage invalidation (changing the scale re-runs IS-8 onwards, not depth) | Serialization round-trip; invalidation test per stage |
| IS-3 | **Exchangeable vision backend** `vision::Backend` (interface: `estimateDepth`, `segment`, `detect`, optional `estimatePose2D`, `inpaint`) with three implementations: **(a) `ClassicBackend`** — zero-dependency, always available: vanishing points / Manhattan layout, ground-plane assumption, colour/edge superpixels + GrabCut-like segmentation from user boxes/scribbles, no class recognition without user input; **(b) `ExternalBackend`** — out-of-process, stdio JSON-RPC (same transport as `mcp/jsonrpc`), reference implementation in `tools/vision_backend/` (Python, models chosen by the user, e.g. monocular depth + open-vocabulary detection + promptable segmentation); images passed as files/shared temp dir, never uploaded by the library; **(c) `NativeBackend`** (later phase, IS-17) — in-house inference runtime. Backend name + model ids + versions are recorded in the result (provenance) | Contract tests with a mock backend; ClassicBackend runs in CI without network; ExternalBackend timeout/crash → clean error, editor stays usable |
| IS-4 | **Camera estimation**: focal length from EXIF, else from ≥ 2 orthogonal vanishing points, else default 60° vertical FOV; principal point (default image centre); camera height + pitch/roll from horizon / ground plane; user override in the UI (FOV, horizon line drag, camera height); output = view + off-centre projection (uses FuhGLCore F58) | Synthetic test: render a known scene with the engine, estimate camera → FOV error < 3°, pitch/roll < 2° |
| IS-5 | **Depth + metric scale**: relative depth from the backend (or plane-based depth from ClassicBackend); metric scale from anchors in priority order: user ruler (draw a line in the photo + enter length) → known object sizes per class (taxonomy table, IS-7) → camera height (default 1.6 m) | Synthetic scenes: median relative depth error < 15 % with a mocked ideal backend; scale from ruler exact to 1 % |
| IS-6 | **Segmentation**: semantic classes at minimum `sky, ground, road, water, vegetation, wall, floor, ceiling, building, object, person, animal`; instance masks for objects; masks stored as 8-bit PNG per instance; edge refinement (guided filter) for clean texture projection | Mask IoU ≥ 0.9 on rendered fixtures with ideal backend; per-instance mask files exist |
| IS-7 | **Recognition + asset taxonomy**: data-driven mapping table (JSON in repo) `detector label → asset category → generator/library query`, with typical size range per category (for IS-5 and plausibility checks); categories cover the existing generators: vegetation (tree/bush/grass — `VegetationGenerator`), rocks (`scan_asset`), houses/buildings (`house`, `footprint_building`), props (`prop_asset`, `medieval_props`, `period_props`, `game_assets`), persons (`humangen`), animals (`creaturegen`), water (`water/`); unknown labels → `object` (generic) | Every category in the table resolves to a valid generator or library query; unknown label → placeholder, no crash |
| IS-8 | **3D placement per object**: back-project masked pixels with depth (F58 unproject) → point cloud → robust outlier removal → ground contact via RANSAC ground plane → yaw from PCA of the footprint (F59 eigen-decomposition) → OBB (centre, half-extents, yaw); occlusion-aware size completion (visible part + class prior); objects never float/intersect the ground (snap to ground with tolerance) | Synthetic scenes: position error < 5 % of distance, size error < 10 %, yaw < 10° for boxy objects |
| IS-9 | **Asset strategy per object** (automatic choice, user-overridable): **(1) library match** — search `AssetDatabase` / prop catalogue by category + size + dominant colours; **(2) parametric generator** — derive generator params from the OBB and colours (e.g. tree height/crown width, house footprint/floors/roof type, prop dimensions); **(3) reconstructed proxy** — mesh from depth: front relief from the depth map + plausible back (mirror/extrude to OBB depth), then the existing `scan_asset` chain (QEM simplification via `render::simplifyMesh`, UV unwrap, bake, de-lighting) with the photo projected as albedo; **(4) placeholder** — OBB box with average colour. Each object becomes a **separate asset** (`.fasset`/prop asset + textures + LODs) under `<project>/image_scenes/<name>/assets/` and an `AssetDatabase` record with a stable `AssetId` | Each strategy produces a finite, valid mesh; AssetDatabase lists every object asset after the build; reload of the project keeps meshes (no `mesh: null`) |
| IS-10 | **Environment**: outdoor — ground as plane or heightfield terrain from the ground-depth (G20 terrain component), water areas as `water::WaterSurface`; indoor — floor/wall/ceiling planes from the layout; sky region → environment: either an equirect env map extended from the photo (inpainted) or the nearest `weather::WeatherSystem` preset; hidden areas behind objects inpainted (backend `inpaint`, Classic: diffusion / patch-based) so removing an object does not leave a hole in the ground texture | Removing any object leaves no transparent/black hole; env map seamless at the wrap seam |
| IS-11 | **Light + materials**: sun direction from shadow directions / brightest sky region (fallback: user drag of the sun in the viewport), sun and ambient colour from sky; per-object albedo de-lighting (`delightAlbedo`), roughness/metalness priors per category; result as directional light + environment + material params | Synthetic scenes with known sun: azimuth error < 20°, elevation < 15° |
| IS-12 | **Persons and animals (character rule, CLAUDE.md)**: a detected person is built with `humangen` in the project's layer order: **joints first** — body height and proportions (and, if the backend delivers 2D keypoints, the pose) are set on the rig joints in `buildHumanSkeleton` (positions, lengths, bind pose); then skeleton, muscles, skin (clothing colour from the mask), hair last. No shape correction by padding the skin. Animals analogously via `creaturegen`/`creature_rig` | Detected person → character whose joint height matches the estimated height ±5 %; layer order checked by test |
| IS-13 | **Scene assembly**: one macro command `ImportImageSceneCommand` (single undo step) creates: root node `ImageScene:<name>`, groups `Camera`, `Environment`, `Lights`, `Objects`; per object a node with the asset and a new `scene::ImageSourceComponent` (source image, object id, class, confidence, 2D box, mask path, strategy, backend provenance); a matched camera node (`scene::CameraComponent` holding a `cam::FixedCamera`, F58) | Undo restores the previous scene exactly; redo rebuilds identically |
| IS-14 | **Serialization + cache**: `.fasset` stores the new components; analysis cache next to the project (`<name>.imgscene.json` + depth as 16-bit PNG + masks) so rebuilding / changing strategy does not re-run the backend; cache keyed by image hash + backend id + settings | Changed settings re-run only affected stages; deleted cache → full re-run, same result |
| IS-15 | **Determinism**: same image + settings + backend version → same scene (hash test like the worldgen benchmark); all random choices seeded | Hash test in CI with ClassicBackend and mock backend |
| IS-16 | **Async jobs**: analysis runs on a worker thread with progress per stage, cancel, and bounded memory; GL uploads (textures, meshes) are published on the GL thread (PA-4 pattern) | Cancel at every stage leaves no half-built scene; UI stays responsive (frame time < 50 ms during analysis) |
| IS-17 | **Native inference runtime** (later phase, optional build flag `FUHGLGRAPHICS_WITH_NATIVE_VISION`): minimal tensor runtime in C++17 (conv, matmul, activations, resize, softmax), CPU path + optional GL 4.3 / GLES 3.1 compute path (`gpu/`); loads a documented subset of ONNX (own parser, no protobuf dependency) or an own weight format produced by a converter script; weights are downloaded by the user, licence recorded in provenance | Bit-tolerant equality (≤ 1e-3) to the reference backend on test tensors; Pi 5 runs at reduced resolution |

### 4.2 Editor (`tools/editor/`)

| ID | Requirement | Acceptance |
| --- | --- | --- |
| IS-E1 | **Entry points**: menu `File → Import image as scene…`; asset browser context/double-click on `.png/.jpg` → "Build scene from image"; drag & drop of an image file into the viewport (if the window backend supports file drops, see F62) | All three paths open the wizard |
| IS-E2 | **Import wizard / panel "Image scene"** (G41 UI widgets): (1) image preview + backend choice (Classic / External, with status), analysis resolution; (2) **camera step**: FOV, draggable horizon line, camera height, vanishing-point overlay; (3) **scale step**: ruler tool (two clicks + length field); (4) **objects step**: list of detections (class, confidence, strategy, asset) with masks as coloured overlays on the photo, toggle on/off, re-classify via combo box, choose replacement asset from the asset browser, add a missed object by drawing a box / scribble (ClassicBackend segmentation), merge/split masks; (5) **build**: progress bar per stage + cancel | Every step reachable by keyboard + mouse; en/de strings (`--lang`) |
| IS-E3 | **Camera match view**: viewport mode "Photo overlay" — the photo as background plate behind the scene (F60) with opacity slider and a toggle to "look through" the matched camera; optional shadow catcher on the ground (F61) so inserted objects cast shadows onto the photo | Screenshot test: overlay at opacity 0.5 aligns object silhouettes with the photo (mean contour distance < 2 % of image width on fixtures) |
| IS-E4 | **Depth / point-cloud preview**: toggle to show the back-projected point cloud (F63) and the depth map as false colour; per object the OBB as gizmo wireframe | Visible in screenshot test |
| IS-E5 | **Inspector for `ImageSourceComponent`**: shows class, confidence, strategy, provenance; buttons "Replace asset…", "Re-reconstruct", "Switch strategy", "Snap to ground", "Show in photo" (highlights the mask) — every button is a command | Undo/redo per button |
| IS-E6 | **Asset browser**: generated assets appear in `image_scenes/<name>/assets/` with thumbnails (existing `asset_thumbnailer`), can be reused in other scenes / dragged into the viewport | Thumbnail exists for each object asset |
| IS-E7 | **Non-blocking + error UX**: backend missing/failed → clear message in the log tab + fallback offer to ClassicBackend; partial results usable (e.g. depth OK, detection failed → manual objects) | Fault-injection test with mock backend |

### 4.3 MCP / automation (`mcp/tool_catalog`, `tools/mcp_server/`)

| ID | Requirement | Acceptance |
| --- | --- | --- |
| IS-M1 | New tools (same catalog for console and stdio server): `image_scene_analyze` (path, backend, settings → analysis id + summary), `image_scene_list_objects`, `image_scene_set_camera`, `image_scene_set_scale` (two pixel points + metres), `image_scene_add_object` (2D box / label), `image_scene_set_object` (class, strategy, asset, enabled), `image_scene_build` (→ node ids), `image_scene_rebuild_object`, `image_scene_status` (progress, cancel) | Tool schema test; every mutating tool goes through the command stack (`command_undo` works) |
| IS-M2 | `tools/mcp_reference/` example: an LLM inspects the detection list and corrects classes/assets via the tools ("replace the generic object at x by a wooden barrel") | Offline stub test like the existing reference server |

## 5. Functional requirements — FuhGLCore (planned)

FuhGLCore keeps its non-goals ("no scene graph, no asset loading"): image decoding, EXIF, vision
and assets stay in FuhGlGraphics. Core only gets the generic, reusable math/render building blocks:

| ID | Requirement | Details | Used by |
| --- | --- | --- | --- |
| F58 | **Camera intrinsics + off-centre projection** | `math::Intrinsics {fx, fy, cx, cy, width, height}` (header-only, value type); `math::perspectiveFromIntrinsics(intr, near, far)` (off-centre frustum, OpenGL clip convention, also a reversed-Z variant if the renderer uses it); `math::fovFromFocal35mm`, `focalFromFov`; `math::unproject(pixel, depth, intr)` / `project(point, intr)`; `cam::FixedCamera` (`cam::Camera` subclass with explicit view + projection, `update()` no-op) so a matched camera can drive the existing renderers | IS-4, IS-8, IS-E3 |
| F59 | **Small dense linear algebra** | in `math/`: symmetric 3×3 eigen-decomposition (Jacobi), 3×3 SVD, small dense least squares / `solve(N×N)` (N ≤ 12, stack storage, no allocations), plane fit from points (least squares + returns normal/offset), homography from 4+ point pairs (DLT); `constexpr`/`noexcept` where possible; deterministic across x86-64/ARM64 within documented tolerance | IS-4 (vanishing points, homography), IS-8 (PCA/OBB, RANSAC plane), IS-11 |
| F60 | **Background plate pass** | render layer: optional full-screen textured background (`setBackgroundImage(texture, opacity, fit = Letterbox/Fill)`) drawn behind geometry in forward and deferred pipelines, colour-correct (sRGB texture, before tonemapping as "unlit") with an option to exclude it from post effects (bloom/TAA); works on GLES 3.0 | IS-E3 |
| F61 | **Shadow-catcher material** | material flag `shadowCatcher`: surface invisible except for received shadow/AO, multiplied onto the background plate; forward + deferred | IS-E3 |
| F62 | **File drop event on `Window`** | `onFileDrop(std::vector<std::string> paths)` callback: Win32 `WM_DROPFILES`, X11 XDND (minimal, `text/uri-list`), Cocoa `NSDraggingDestination`; EGL/headless: no-op; UTF-8 paths | IS-E1 |
| F63 | **Point / splat rendering** | `render::PointCloud` draw helper: positions + colours (+ optional size), `GL_PROGRAM_POINT_SIZE`, round splats, depth-tested; GLES-compatible (`gl_PointSize`); limit-aware via `Limits` | IS-E4 |
| — | **Float textures + readback (check only)** | verify/document that `Texture` covers `R16F/R32F/R16` upload and `gl::getTexImage` readback for depth/mask maps on GL 3.3 and GLES 3.0 (GLES: readback via FBO + `glReadPixels`); add missing format enums if any | IS-5, IS-17 |

No change to `fuhgl::App`, platform detection or the loader is required. The GPU inference path
(IS-17) uses the existing compute/SSBO wrappers (F9) and lives in FuhGlGraphics `gpu/`.

## 6. Non-functional requirements

| ID | Requirement | Details |
| --- | --- | --- |
| IS-N1 | Dependencies | C++17 only (no C++20); no new third-party library in either library; ExternalBackend is a separate optional process; Python reference backend lives in `tools/` and is never required to build or test |
| IS-N2 | Privacy | images are processed locally by default; the library never sends data over the network; an ExternalBackend that calls a remote service must be configured explicitly by the user and is shown as "remote" in the wizard |
| IS-N3 | Performance (desktop, 12 MP photo, analysis 1024 px) | ClassicBackend analysis < 5 s; scene build (≤ 30 objects, proxies with 3 LODs) < 10 s CPU; no allocations in the render path; memory < 1.5 GB peak |
| IS-N4 | Raspberry Pi 5 | building a scene from a cached analysis works; analysis with ClassicBackend at 512 px; viewing the result on GLES 3.1 |
| IS-N5 | Robustness | no exceptions for domain errors (bool + log), every stage bounded in time/iterations; corrupt images/EXIF/backend output never crash the editor (fuzz test for EXIF + backend JSON) |
| IS-N6 | Layering | `vision/` depends on `io`, `math` (Core), `procedural`, `assets`, `scene`; not on `editor`/`ui`; update `tools/check_layering.py` baseline |
| IS-N7 | Licensing | no model weights or photos with third-party rights in the repo; test images are engine renders (own generated fixtures); provenance records model licences |
| IS-N8 | Tests (per N5) | unit tests per stage with mock backend; **render round-trip test**: generate a scene with known objects → render headless → import the render → compare camera, object classes (with mock detector), positions and sizes against the ground truth; gl_smoke for F60/F61/F63; editor screenshot test of the wizard and the overlay |
| IS-N9 | Documentation | `docs/editor/image-to-scene.md` (user guide en + de), tutorial en/de, `docs/developer/vision-backend.md` (backend protocol), REQUIREMENTS/CHANGELOG/feature-index updated |

## 7. Implementation phases

1. **Foundation** — F58, F59 (Core); IS-1, IS-2, IS-3 interface + mock + ClassicBackend; IS-4; IS-15.
2. **Placement MVP** — IS-5, IS-6, IS-8, IS-9 strategies (3) placeholder + (4) proxy, IS-13, IS-14;
   editor IS-E1, IS-E2 (manual boxes), F60 + IS-E3. *Result: photo → matched camera + boxes/proxies,
   each object an asset.*
3. **Recognition** — ExternalBackend + reference Python backend, IS-7 taxonomy, IS-9 (1)+(2) library
   match and generators, IS-12 persons/animals, IS-M1/M2.
4. **Environment + look** — IS-10, IS-11, F61, F63, IS-E4…E7, F62.
5. **Native inference** (optional) — IS-17.

## 8. Open questions for the maintainer

- Which models the reference ExternalBackend should default to (licence check: commercial use?).
- Should IS-17 (native runtime) be done at all, or is the ExternalBackend enough?
- Target asset format for object assets: `.fasset` per object, `PropAsset`, or both?
- Should FuhGameEngine reuse the wizard (shared `AssetDatabase` catalogue, cf. PA-3)?

## 9. Later extensions (out of scope v1)

Multi-image reconstruction (structure from motion), video, panorama (360°) input, articulated
objects (doors/drawers), physics colliders from OBBs (`PropCollider`) for FuhGameEngine.
