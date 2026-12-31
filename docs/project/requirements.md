# FuhGlGraphics — Requirements

Status: base requirements agreed with maintainer; planned PA track added 2026-12-10. Language of this document: English.
Code, comments and API docs are English.

## 1. Goal

FuhGlGraphics is a cross-platform 2D/3D graphics framework with an asset
importer, implemented as an application layer **on top of FuhGLCore**. Direct
dependencies: FuhGLCore (G1) only (Qt6, G2, was removed in 2026-12: the editor is Qt-free). On top of that it
adds a new deferred renderer (G3) plus the roadmap items 1–8 (G4–G11). It does
**not** implement its own GL loading, windowing or math — those come from
FuhGLCore. It provides reusable procedural game-content generators for authored, generated and hybrid levels; see the planned PA track below.

## 2. Non-goals

- No own GL loader, window system or math library — all of that comes from
  FuhGLCore.
- No audio, physics or networking.
- No vendored third-party sample assets (the glTF format itself is
  royalty-free, but most sample models are CC-BY → own generated fixtures
  instead; the JSON parser has no external dependency).
- The graphics editor provides reusable content-authoring tools (viewport, scene tree, inspector, asset browser and generator previews), not a full gameplay IDE. FuhGameEngine supplies project/Play mode and gameplay-specific editors. The library core remains Qt-free
  (there is no Qt dependency any more).

## 3. Functional requirements

| ID | Requirement | Details |
|----|-------------|---------|
| G1 | Direct FuhGLCore dependency | CMake resolution order: -DFUHGLGRAPHICS_FUHGLCORE_DIR=<path> (add_subdirectory) → find_package(FuhGLCore) → FetchContent fallback from github.com/FuhMhanShu/FuhGLCore (FUHGLGRAPHICS_FUHGLCORE_GIT_TAG, default main); link FuhGLCore::fuhglcore PUBLIC; installed config re-resolves via find_dependency |
| G2 | ~~Qt6 direct dependency (editors/tools)~~ **removed 2026-12** (Qt-free editor, [overview.md](../editor/overview.md)) | option FUHGLGRAPHICS_WITH_QT=ON (default): find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGLWidgets), AUTOMOC, define FUHGLGRAPHICS_WITH_QT=1; used by editor/ (QOpenGLWidget viewport, asset browser, inspector, scene tree, gizmos); core stays Qt-free, headless = OFF; CI: Linux with Qt, win/mac OFF |
| G3 | New deferred renderer | fuhglgraphics::render::DeferredRenderer on FuhGLCore (DeferredPipeline/RenderGraph/PostChain): extended G-buffer (albedo+normal, rough/metal/AO, emissive, motion vectors, material ID for decals), lighting reusing FuhGLCore lights/shadows/IBL, own post chain (TAA→upscaling→tonemap) with per-effect toggles; capability gating like FuhGLCore F39/F40 |
| G4 | glTF 2.0 asset loading (roadmap 1) | new io/ layer: fuhglgraphics::io::loadGltf(path) → list of FuhGLCore render::MeshData + materials (+nodes/skins for G6); glTF 2.0 core + textures + KHR_materials_pbrMetallicRoughness mapped onto FuhGLCore materials; accessors/bufferViews/buffers (embedded base64 data-URI + external .bin); images PNG/JPEG decoded to RGBA8 by the in-tree decoders (G2b; formerly Qt QImage when WITH_QT); samplers; primitives POSITION/NORMAL/UV/color/indices; own minimal JSON parser (no nlohmann); no vendored sample assets — own generated fixtures; composes with FuhGLCore F38 terrain + F41 LOD (loaded meshes as LOD stages; external models in showcase/examples instead of only procedural CSG); bool+log errors, no exceptions |
| G5 | GPU particle system (roadmap 2) | compute-based (GL 4.3, same pattern as FuhGLCore GpuCuller): emitter+integrate+render as ParticleSystem (PIMPL); SSBOs + instanced billboards/meshes; F39-gated ≥4.3 + toggle, CPU fallback; upgrades vol-fog/DoF shots (smoke, sparks, pollen) |
| G6 | Animation/skinning (roadmap 3) | skeletal animation (CPU or GPU skinning via SSBO/vertex texture ≥4.3) + simple keyframe AnimationPlayer (clips, time, loop/wrap, TRS channels); depends on G4 (glTF skins/animations); matrix palette in G3 with forward fallback |
| G7 | Light probes / lightmapping GI (roadmap 4) | next GI step after IBL (F29): SH-irradiance light-probe grid with shader interpolation (GL 3.3-capable) or CPU lightmap bake for terrain (F38); diffuse indirect light; toggleable |
| G8 | Decals / projected textures (roadmap 5) | deferred decals via G-buffer position+normal: decal box projects albedo/normal into G-buffer (material-ID/stencil from G3); footprints/bullet holes/markings on terrain; limited count, front-to-back, toggleable |
| G9 | Scene graph + components (roadmap 6) | FuhGLCore scene.hpp is a flat DrawItem list; add lightweight graph: Node with local/world transform, children, components (mesh, light, camera, decal, particle emitter, probe), optional LodMesh; world AABBs for culling (F34 at nodes); glTF node mapping (G4) |
| G10 | Smaller quickly-visible upgrades (roadmap 7) | MSAA wiring+test in G3 (DeferredRenderer has msaaSamples already), CSM contact hardening (penumbra), temporal upscaling (FSR1-style EASU+RCAS) after TAA, DoF bokeh shape instead of circular, CI screenshot perceptual diff (reference PNGs in docs/images/, PSNR/perceptual threshold), mini debug HUD (ImGui-like panel on FuhGLCore TextRenderer: fps, frame-time, effect toggles) |
| G11 | Engine infrastructure (roadmap 8) | on-disk asset cache keyed by content hash (imported meshes/textures + baked IBL/env persist; mesh-pack and glTF extras counts/strings/arrays bounded by available bytes before allocation, material/image and geometry indices checked, failed decode preserves output); JSON config system for F40 effect toggles/window/renderer (same minimal JSON parser as G4); minimal Qt editor (G2): gizmo+camera+scene tree+viewport |
| G12 | Asset creator (Qt tool replaced by the Qt-free `tools/editor`, 2026-12) | `tools/asset_creator/` executable `fuhglgraphics_asset_creator` (built with `FUHGLGRAPHICS_WITH_QT=ON` + new option `FUHGLGRAPHICS_BUILD_TOOLS`): create/load/edit assets with a data-structures panel (scene tree + inspector + asset browser), a viewport with editing tools on the G3 `DeferredRenderer`, and an LLM chat over MCP (stdio JSON-RPC 2.0, configurable server command). Project file = own `.fasset` JSON (`io::Json` + new `io::writeJson`, scene serialization in `scene/serialize.hpp`, MCP message helpers in `mcp/jsonrpc.hpp` — all Qt-free + unit tests). MVC, PIMPL, UI multilingual (English default, German first translation). Design: [docs/editor/overview.md](../editor/overview.md) |
| G14 | GPU skinning (GL >= 4.3) | `anim::GpuSkinner` (PIMPL): VAO with bind-pose vertices + JOINTS_0/WEIGHTS_0 float4 attributes (locations 5/6) + SSBO matrix palette (binding 0); G3 G-buffer pass skinning vertex shader (GLSL 430, `render::Effect::GpuSkinning`, capability-gated >= 4.3) draws the skinner instead of the plain mesh; CPU fallback (`skinMeshCpu`, G6) below 4.3 / when off; `FrameData::skins` parallel to `view.items` via `MeshEntry::gpuSkin`; glTF `instantiateGltf()` creates skinners for skinned primitives on GL >= 4.3 |
| G15 | SSAO | post pass before lighting from the G-buffer (normal+depth), hemisphere kernel + depth compare into an R16F target sampled by the lighting pass (`Effect::Ssao`, unit 6) |
| G16 | Screen-space reflections | post pass after lighting: raymarch the reflection vector against the G-buffer depth, sample the HDR scene, add with fresnel/roughness mask (`Effect::Ssr`) |
| G17 | Bloom | bright-pass (adjustable threshold) + blur + add in the HDR chain before TAA (`Effect::Bloom`) |
| G18 | Picking / ray-casting on the scene graph | pure math ray (camera -> pixel), AABB + Möller–Trumbore triangle tests against `MeshEntry::meshData`, nearest hit (node, entry, distance, point) |
| G19 | Scene serialization | `scene/serialize.hpp`: Scene <-> `io::Json` round-trip (nodes TRS, effects, instancing, mesh/light/decal/animation components, mesh resolver callback for GL meshes) + `io::writeJson`; `saveScene`/`loadScene` (.json files) |
| G20 | Terrain + LOD integration | `scene::TerrainComponent` (FuhGLCore F38 `HeightmapTerrain` + F41 `terrainLods`, `DrawItem::lod` in `fillFrame()`), LOD level selection by camera distance |
| G21 | Volumetric fog / clouds | post pass: raymarched 3D-noise volume (height falloff, henyey-greenstein phase, scene depth as march end) applied to the HDR chain (`Effect::VolumetricFog`) |
| G22 | Wetness / rain on PBR | lighting-pass modulation: roughness/albedo down, puddle mask from a noise texture, SSR boost (`Effect::Wetness`) |
| G23 | Tonemapping operators + bloom threshold | `render::TonemapOperator` (ACES / Reinhard / Uncharted2 / linear) selected per frame in the tonemap pass + pure CPU twins; bloom threshold in G17 |
| G13 | Realistic water (sea/lake) | new `water/` module: `water::WaterSurface` (Gerstner-wave grid mesh + shading params) as a G9 `WaterComponent` -> `FrameData::water` -> G3 `DeferredRenderer::render(..., water)` with `render::Effect::Water`: planar reflection pass (mirrored camera + clip plane at the water plane into an RGBA16F target at `waterReflectionScale`), water post pass in the HDR chain (Gerstner displacement + analytic wave normal in the vertex shader, fresnel mix of reflection/refraction, depth-based shore foam + crest foam, sun glint, fog); GL 3.3-capable, toggleable |
| G24 | Procedural noise module (CPU) | new `procedural/` module: `procedural::Noise` — seeded, deterministic value noise, Perlin (gradient) noise and Simplex noise in 2D + 3D, plus fBm and ridged variants built on them; shared by G25/G27/G28/G29 and usable for heightmaps (terrain carving), clouds and textures; pure CPU, unit-testable, no GL |
| G25 | Marching Cubes (voxel → mesh) | `procedural::marchingCubes(...)`: classic 33-case marching cubes over a sampled scalar volume (std::function field or float grid), linear edge interpolation, normals from the field gradient, output `fuhgl::render::MeshData` (11 floats/vertex); chunked variant `procedural::MarchingCubesChunks` for large volumes (one MeshData per chunk, seams welded by shared grid sampling); used by G29 |
| G26 | L-systems (Lindenmayer) → mesh | `procedural::LSystem`: axiom + production rules + iterations, 3D turtle interpretation (F/f draw/move, +/- roll, &/^ pitch, \\| yaw, [ ] push/pop) with radius taper per depth; output `MeshData` (tapered cylinders per segment, optional leaf quads); typical use: trees/corals as G9 mesh nodes or instanced |
| G27 | Wave Function Collapse (tiled) | `procedural::Wfc`: 2D tiled WFC over a grid with edge-tag tiles + 4 rotations, min-entropy cell selection, constraint propagation, seeded backtracking on contradiction; output = tile+rotation placement per cell, instantiated as G9 scene-graph nodes (instancing per tile); typical use: dungeons, cities, stations |
| G28 | Voronoi diagrams | `procedural::voronoi2d(...)`: seeded 2D Voronoi cells (polygon per seed point via half-plane clipping, robust for moderate n) + cell edges; `procedural::extrudeCells(...)` → `MeshData` prisms (cracked ground plates, city blocks, crystal shards); optional F1/F2 distance field helper |
| G29 | 3D fractals / SDF (e.g. Mandelbulb) | `procedural::Sdf`: distance-estimator SDFs — Mandelbulb (power 8), sphere/box/rounded-box, smooth-min combos; `procedural::meshFromSdf(...)` converts an SDF to `MeshData` via G25 marching cubes; typical use: emissive fractal sculptures rendered with bloom/god rays |
| G31 | World generator (whole world, landscape or city) | `procedural::generateWorld(WorldGenParams)` in `procedural/worldgen.hpp`: one params struct + one function; `Mode::World` (+ `worldPresetParams(seed)`) = the landscape pipeline + a settlement hierarchy on the same terrain: WFC cities on leveled plates (flatness/water/river-proximity site score, rounded-square blend ring `cityPadBlend`) with a street gate (`openCityGate`, on the side facing the other settlements with dry land outside), villages (softly leveled core) and hamlets, ONE G38 road network over all hubs (city plates = A* `RoadInput::keepOut`), road-facing non-overlapping houses on leveled pads, road geometry built on the final terrain, vegetation/clutter/props off every footprint, result in `GeneratedWorld::settlements` (`SettlementKind`) / `buildings` / `cities` (`PlacedCity`, city-local meshes + origin); `Mode::Landscape` = layered macro relief (domain warp + Minecraft-style spline-mapped continentalness (`Spline1D` in `procedural/noise.hpp`, knots contOcean/contCoast/contPlains) + erosion map blending fBm/ridged + peaks&valleys layer) + hydraulic droplet erosion (flowmap) + thermal erosion + optional terracing + rivers (gradient descent from mountain sources, V-carve, spill-filled ponds in `pondMask`) + climate maps (temperature/humidity) + Whittaker `biome` map + RGBA splatmap (R vegetation/G rock/B sand/A snow) + poisson-disk scattered G37 VegetationGenerator trees (climate-map driven)/PlantGenerator bushes/rocks + `heightAt()`; `Mode::City` = G27 WFC layout from `makeCityTiles()` as merged road slabs + per-block procedural houses (`HouseGenerator` in `procedural/house.hpp`) + optional G28 voronoi district plates/parks; plus `procedural::generateCityWorld(CityGenParams)` in `procedural/citygen.hpp` = full pipeline (terrain+zones → warped road graph → OBB lot subdivision → houses); result `GeneratedWorld`/`CityWorld` is pure CPU data (heightmap, splatmap, cells, MeshData, PlacedMesh) to attach to a G9 scene::Scene; deterministic per seed; typical use: demos, tests, quick prototypes. Extensions: `procedural/plant.hpp` = PlantGenerator (L-system Deciduous/Fir/Birch/Bush with per-kind rules + palettes); `procedural/house.hpp` HouseGenerator with selectable `FacadeMaterial` (Brick/Plaster/Stone), gutter, shutters, `glass` pane mesh, garage, balcony, wall jitter (`wallIrregular`); roads: `RoadSurface` Asphalt/Cobble/Paving/Dirt + `roadIrregularity` + `roadDamage` potholes + `wetRoads` + `allowPathCuts` (default: roads never interrupted — plaza tiles dropped + largest-road-component repair, `wfcRoadsConnected()` check; `PlacedMesh::glassMesh`/`facade` echo to the app; street slabs split from pavements (`roads`/`pavements`, `roadMesh`/`sidewalkMesh`) for per-surface textures incl. cobble POM; demo `examples/worldgen_screenshot` with `--surface`/`--wet` |
| G37 | Ecophysiological vegetation generator | new `procedural/vegetation.hpp`: `VegetationGenerator::generate(VegetationParams{EcoEnvironment, scale, ScaParams})` — `EcoEnvironment` = the same environmental parameters as terrain/buildings (G31 `temperature`/`humidity` maps + wind exposure/dir + stand density + season); `deriveGrowthForm()` maps climate to geometry (wet → drip-tip leaves, dry → waxy leaves/thorns/succulent, cold → needle tree with conical drooping crown, wind → lean vector + reduced height/ground cover, density → high crown base); `spaceColonization()` grows the skeleton toward light attractors (open tree → broad crown, dense stand → self-pruning lower branches, tall straight trunk, small top crown); `applyPipeModel()` = Da Vinci rule R^n = Σ r_i^n (n≈2) for branch radii; output `VegetationMesh{branches, leaves, material, form, height}` (11 floats/vertex, uv.x = age/radius, uv.y = wet-side factor, baked leaf-age/autumn/bark-crack/moss vertex tints + `VegetationMaterial` shader params incl. SSS strength for G33 `Effect::Subsurface`); G31 landscape trees are grown from the per-cell climate maps with it; deterministic per seed, pure CPU; design: [docs/world/vegetation.md](../world/vegetation.md); demo `examples/vegetation_showcase` |
| G30 | Procedural creatures (skeleton + SDF → mesh) | new `procedural/creature.hpp`: `Skeleton` graph (nodes = position/radius/`BodyPart`, finalized to world-space capsule+ellipsoid prims with broadphase AABBs), `creatureSdf()` = prims joined by G29 `sdf::smoothMin` + G24 simplex/worley noise modulation (scales/ribs/folds in the geometry); `meshCreature()` = G25 marching cubes + analytic gradient normals + per-vertex curvature (SDF Laplacian) stored in the vertex color channel (G-buffer multiplies vColor into albedo → creases darken automatically) + cylindrical UV unwrap; `bakeCreatureMaps()` bakes albedo + tangent normal map from 3D object-space noise (seamless); presets `makeQuadruped()`/`makeReptile()`; one PR with unit test + gl_smoke + example screenshot + tutorial en/de |
| G38 | Weather system (sun, sky, clouds, rain, thunderstorms) with time-based transitions | new `weather/` module: `weather::WeatherSystem` — pure CPU state machine (`WeatherType` Clear/PartlyCloudy/Overcast/Rain/Thunderstorm, presets per type, `setTarget(type, transitionSeconds)` + `update(dt)` = smoothstep time-based blends of all params, seeded auto-progression, time-of-day sun path driving sun direction/color/intensity + ambient, `applyTo(scene::EffectParams&)` mapping weather → renderer params). G3 deferred-renderer adaptation (explicitly in scope): new `render::Effect::Sky` + `Effect::Lightning` (kEffectCount 28 → 30), shared weather uniform block, procedural-sky branch in the lighting pass for background pixels (gradient + sun disc + fBm cloud layer; sky cubemap stays as fallback when off), G21 volumetric coverage driven by cloud coverage via `WeatherSystem::applyVolumetricParams()`, lightning = flash uniform + temporary point light + optional G26 L-system emissive bolt (`weather::makeLightningBolt`), rain = G5 particle emitter preset (`weather::rainEmitterConfig`/`makeRainEmitter`, spawn ∝ rainIntensity, wind) + G22 `wetnessAmount` coupling with decay tail. `scene::WeatherComponent` → `FrameData::weather` → `DeferredRenderer::render(..., weather)` + G19 serialization. Status: implemented (A2–A9, see [docs/world/weather.md](../world/weather.md)); CPU twins of the sky in `render/sky.hpp`. GL 3.3 baseline, per-effect toggles. Design + task list: [docs/world/weather.md](../world/weather.md) |
| G40 | Flexible custom post passes on the G3 deferred renderer + comic/cel look example | `DeferredRenderer::PostPass` registry (`addPostPass`/`removePostPass`/`setPostPassEnabled`/`postPass`/`postPassNames`): user-defined passes appended to the final chain of the post graph (`tonemap` -> [custom passes] -> `comic` -> `present`), ordered by resource dependencies; `"@chain"` input placeholder resolves to the previous enabled pass's output (runtime-safe fallback when a pass is disabled); structural changes rebuild the GL resources like `resize()` does, runtime toggles use `RenderGraph::setPassEnabled`. The `tonemap` pass now writes an `"ldr"` graph resource and a new no-output `"present"` pass copies the chain end into `output()` (fixes the LIFO ordering trap for no-output passes). Reuse of earlier stages: every named graph resource (`gAlbedo`..`gDepth`, `hdr`..`hdrF`, `taa`, `up`, `ca`, `dof`, `ssao`, `hbao`, ...) can be declared as pass input or read via `postGraph().texture(name)` / the typed accessors. Built-in example: `Effect::ComicLook` (kEffectCount 30 -> 31) — final pass after the tonemap: posterized cel colors + Sobel ink edges from the G-buffer normal/depth, params `comicLevels`/`comicEdgeStrength`/`comicEdgeThreshold`/`comicSaturation`/`comicInkColor` (also in `scene::EffectParams` + G19 serialization). Tests: `tests/test_postpass.cpp` (registry, no GL), `tests/gl_smoke_comic.cpp` (comic on/off + custom pass on/off pixels); example `examples/comic_screenshot` (docs/images/g40_comic_*.png); tutorial en/de |
| G41 | 2D engine / UI layer on top of FuhGLCore (new `ui/` module): `ui::Batch2D` batched quads/lines/text (one dynamic VBO, one shader, embedded 8x8 font atlas, SDF rounded rects, scissor stack), `ui::Font` metrics + word wrap, platform-neutral input `Event`s, Qt-free `Signal` / `Property<T>` + `bindTwoWay` for backend<->GUI data flow, widget tree (`Widget`/`Container`) with Free/HBox/VBox/Grid layouts + `Theme`, widgets Label/Button/Checkbox/RadioButton/Slider/ProgressBar/LineEdit/ListBox/Panel/Image, `TreeView` (Editor 2.0: expand/collapse, lazy children, keyboard + mouse, O(1) add, 100k rows), `TabView`, `SplitView`, `PropertyGrid` (inspector), `MenuBar`/`ContextMenu`, `TextArea`, `ui::UiRoot` (event dispatch, hover/press/capture/focus, layout pass, render); G3 integration: `ui::makeOverlayPass` (screen-space overlay as G40 post pass after the tonemap) and `ui::WorldSurface` + `WorldSurface::pickUv` (UI rendered into an offscreen texture bound as the albedo of a 3D screen mesh; G18 ray picks map to surface UV -> clicks reach the widgets). GL 3.3 baseline, Qt-free core |
| G42 | World streaming for big generated worlds | `world::WorldStreamer` / `ChunkScheduler` (`world/streaming.hpp`): chunked GeneratedWorld, worker-thread chunk builds, per-frame upload budget, load/unload hysteresis, terrain LOD + skirts, static batching per kind and chunk with FuhGLCore F47 LOD chains (low-poly far level), building LODs, per-kind draw distances, `EntrySetup` hook; tests `test_world_streaming.cpp`, `gl_smoke_streaming.cpp`; docs `docs/world/streaming.md` |
| G43 | Sea state ("Seegang") for G13 water | `water::SeaState` (U10 or Beaufort, wind direction, fetch, depth, spreading, JONSWAP gamma, choppiness, swell) → `seaStateStats()` (CEM fetch-limited Hs/Tp capped at the fully developed sea, peak wavelength with dispersion, Monahan whitecap coverage, Douglas code) → `generateSeaWaves()` (log-band JONSWAP discretization rescaled to m0 = Hs²/16, finite-depth dispersion, Mitsuyasu cos^2s spreading, random phases, trochoidal factor Q, mesh-resolution cutoff) → `applySeaState()`; `GerstnerWave::phase`, `WaterSurface::kMaxWaves` 32, `sampleHeight()` (buoyancy), `jacobianAt()`; shader: Jacobian whitecaps, crest transmission, point-light glitter, open-sea depth, ripple fade (all opt-in, legacy defaults); MCP `water_set_sea_state`; pure CPU twins unit-tested |
| G44 | Physically based fire + heat haze | `render::FireSource` (+ `scene::FireComponent`, `FrameData::fires`, `DeferredRenderer::setFires`): `Effect::Fire` fullscreen raymarch of a turbulent flame temperature field, emission = blackbody (Planck × CIE 1931 multi-lobe fit → linear sRGB, relative radiance) LUT, soot absorption; `Effect::HeatHaze`: Gladstone–Dale refractive index of air, Morton–Taylor–Turner plume (z^-5/3), intermittent turbulent interfaces, ray-bending integral perpendicular to the view ray, screen offset from the deflection angle (hazeStrength 1 = physical); `fireLight()` flickering blackbody point light; particles `EmitterConfig::temperature` (blackbody-cooled embers / flame sprites); volumetric fog point-light in-scatter (`volumetricPointLights`, opt-in); CPU twins `blackbodyRgb`, `blackbodyLuminance`, `airRefractiveIndex`, `plumeExcessTemperature`, `fireTemperatureAt`, `heatHazeDeflection`, `fireFlicker` |
| G45 | Glass / transparent dielectrics | `render::GlassMaterial` (IOR, Abbe number, transmittance color per distance, thickness, solid/shell, roughness, tint, emissive) + presets (window, bottle, crystal, frosted), `render::GlassItem`, `scene::GlassComponent` → `FrameData::glass` → `DeferredRenderer::setGlass`; `Effect::Glass` forward pass after particles/fire/haze: exact dielectric Fresnel, per-channel Snell refraction (Cauchy fit), thin shells (lateral pane shift) vs. solid bodies (chord + back-surface refraction), Beer–Lambert absorption, frosted disk blur, GGX highlights of sun + point lights, sky cube + screen-space reflection; documented limits: no glass-behind-glass, transparents in front are covered, no shadow; CPU twins `fresnelDielectric`, `cauchyIor`, `dispersionIors`, `glassTransmittance`, `refractDir`, `paneLateralShift` |

### 3.1 Procedural game-content extensions (planned)

New IDs are independent of historical G-numbers; none implies a shipped feature.

| ID | Requirement | Acceptance |
| --- | --- | --- |
| PA-1 | Standalone seeded dungeon/room/corridor layout and modular geometry; portal compatibility, connectivity, authored overrides, mesh/material outputs and sockets | Connected valid layout for a seed corpus; deterministic hash, bounded failure on impossible constraints, independent headless preview |
| PA-2 | Reusable standalone object families for existing Antique/Medieval/Modern profiles; extensible future era/style profiles, materials, dimensions, variants, sockets, LODs | Finite/valid mesh, era rule tests, original world behavior unchanged, representative preview lineup |
| PA-3 | Shared AssetDatabase catalog, parameter schema/version, preview controls, commands, serialization and supported export/import | Definition round-trip, validation, stable IDs and cache invalidation; same data in graphics host and game editor |
| PA-4 | CPU generation without GL, bounded budgets, portable deterministic paths, low-tier meshes, GL-thread publishing | GL-free tests, GL smoke, x86-64/ARM64 hashes and Pi 5 measurements; Pi 4 optional (very low priority) |

Detailed scope, staged implementation and ownership boundaries:
[procedural game assets](../world/procedural-game-assets.md).
Game rules (including loot/encounters, physics and networking) stay outside FuhGlGraphics.

## 4. Non-functional requirements

| ID | Requirement | Details |
|----|-------------|---------|
| N1 | Dependencies | FuhGLCore (direct, G1); Qt6 (G2) was removed in 2026-12; otherwise only the C++17 standard library; the JSON parser and test fixtures live in-repo |
| N2 | Performance | no allocations in the render path; GPU particles/skinning at GL 4.3 with CPU fallback (G5/G6); the asset cache avoids re-imports (G11) |
| N3 | Code style | like FuhGLCore: C++17, compact code, English comments/Doxygen, PIMPL by default for GL/Qt resource classes, no exceptions for domain errors (bool + log), namespace fuhglgraphics |
| N4 | Build | CMake ≥ 3.20, static library fuhglgraphics, install + export for find_package(FuhGlGraphics); options FUHGLGRAPHICS_BUILD_TESTS / FUHGLGRAPHICS_ENABLE_HARDENING / FUHGLGRAPHICS_FUHGLCORE_DIR / FUHGLGRAPHICS_FUHGLCORE_GIT_TAG; plus qmake via FuhGlGraphics.pro |
| N5 | Tests | mini test runner (no framework), labels unit + gl_context (headless EGL smoke); per feature: unit test + gl_smoke + tutorial en/de + CI screenshot + REQUIREMENTS/USER_GUIDE/README/CHANGELOG entries |
| N6 | Documentation | README.md + README.de.md, docs/ with language picker, REQUIREMENTS / USER_GUIDE / DEVELOPMENT / Doxyfile, tutorials en+de, images/ |
| N7 | Licensing | PolyForm Noncommercial 1.0.0 (commercial use needs a paid license, see [LICENSING.md](../../LICENSING.md)); glTF royalty-free; no CC-BY assets vendored |

## 5. Platforms / GL baseline

Same as FuhGLCore: OpenGL 3.3 core baseline (macOS ≤ 4.1); GL 4.3 gates G5 and
GPU skinning (G6); GL 4.5 DSA/bindless used opportunistically. Windows WGL /
Linux X11 + EGL / macOS Cocoa. The editor runs on all three.

## 6. Implementation status

- **G1** — implemented (CMake/qmake dependency wiring, skeleton commit).
- **G3** — implemented: `fuhglgraphics::render::DeferredRenderer` (extended G-buffer with
  motion vectors + material ID, PBR lighting on FuhGLCore lights/shadows/IBL, post chain
  TAA → FSR1-style upscale → ACES tonemap on `render::RenderGraph`, per-effect toggles with
  F39/F40-style gating). See `include/fuhglgraphics/render/`, `src/render/`,
  `tests/gl_smoke_render.cpp`, `examples/screenshot`, `docs/images/` and the
  [G3 tutorial](../en/tutorials/g3_deferred_renderer.md). Extensions: sky cubemap for
  background pixels (`setSkyCubemap`, unit 11) and occlusion-tested god rays in the
  tonemap pass (`renderer.godRays`, G-buffer depth as occluder) — demoed by
  `examples/landscape_screenshot` (`docs/images/g9_landscape_sky_sun_fog_rays.png`).
  Shadows run on the **FuhGLCore F45 shadow kit** (FuhGLCore >= `9fc991c`, PR #42):
  `ShadowMap`/`CascadeShadowMap` are thin wrappers over `ShadowTarget` there;
  `DeferredRenderer::setShadowFilter(ShadowFilter)` selects the sampling filter
  (legacy 3x3 PCF / poisson PCF / PCSS / VSM with RGBA32F moments attachment), the GLSL
  comes from `fuhgl/render/shadow_glsl.hpp` (`kSkFuncs`); cascade VPs are texel-snapped
  (`shadowSnapToTexels`, `snapLightVPToTexels`) with optional cross-fade at the splits
  (`shadowCascadeBlend`); `enablePointShadow()` adds a `CubeShadowMap` for one point light
  (Effect::PointShadows); `contactShadowsEnabled` raymarches the G-buffer depth in the
  lighting pass (Effect::ContactShadows). Sky cubemap moved to texture unit 16 (the kit
  occupies 11–15). New effects in `render::Effect`: `PointShadows`, `ContactShadows`;
  new `EffectParams` fields: `shadowFilter`, `shadowSnapToTexels`, `shadowCascadeBlend`,
  `shadowLightSize`, `shadowMinVariance`, `shadowNormalOffset`, `shadowPcfRadius`.
  Screenshots: `docs/images/g9_landscape_shadowkit_{pcss,vsm,pcf3x3,lamp}.png`.
- **G9** — implemented: `fuhglgraphics::scene::Scene` / `Node` / components
  (`include/fuhglgraphics/scene/`, `src/scene/`): local TRS + world matrices, children,
  polymorphic component list (`MeshComponent` with several `MeshEntry` meshes per node —
  each with local offset, material params, albedo/normal-map textures, `castShadow`,
  material ID; `LightComponent`; `CameraComponent`), per-node `Effects` (list of
  `render::Effect` + `EffectParams`, union-merged per frame, `applyTo(DeferredRenderer)`),
  per-node `instancing` property (grid/random), world AABBs + frustum culling in
  `Scene::fillFrame()` → `FrameData` → G3 `render()` (with per-item `castShadow`).
  G-buffer normal-map support added in G3's G-buffer pass (unit `kTextureUnitNormalMap`).
  See `tests/test_scene.cpp`, `tests/gl_smoke_scene.cpp`, `examples/scene_screenshot`,
  `docs/images/g9_*.png` and the [G9 tutorial](../en/tutorials/g9_scene_graph.md).
- **G4 — glTF 2.0 asset loading** (`fuhglgraphics::io`, `include/fuhglgraphics/io/`,
  `src/io/`): own minimal JSON parser + base64 (`io/json.hpp`), `io::loadGltf(path)` parses
  .gltf (JSON) and .glb (binary container) — buffers (external .bin, embedded base64
  data-URIs, GLB BIN chunk), bufferViews + accessors (all component types, normalized,
  strided, sparse), primitives (TRIANGLES/STRIP/FAN; POSITION/NORMAL/TEXCOORD_0/COLOR_0 +
  indices → FuhGLCore `render::MeshData`), materials via
  `KHR_materials_pbrMetallicRoughness` (factors + baseColor/normal textures, alphaMode,
  doubleSided), images (external/embedded, PNG/JPEG decoded to RGBA8 by the in-tree
  decoders `io/png.hpp` + `io/jpeg.hpp` since G2b — formerly via Qt QImage when
  `WITH_QT`, otherwise factors only), samplers, nodes (TRS + matrix decomposed to TRS),
  scenes. `io::instantiateGltf(asset, scene, gpu, parent)` maps the default scene onto the
  G9 scene graph with GL resources (one `render::Mesh` per primitive, preset materials with
  albedo/normal textures, one `MeshEntry` per primitive, `castShadow = true`, running
  material IDs). No vendored third-party assets — tests use generated fixtures
  (`tests/gltf_fixture.hpp`); demo asset is Kenney CC0 (see the
  [G4 tutorial](../en/tutorials/g4_gltf_loader.md)). See `tests/test_io.cpp`,
  `tests/gl_smoke_gltf.cpp`, `examples/gltf_demo`, `docs/images/g4_*.png` and the
  [G4 tutorial](../en/tutorials/g4_gltf_loader.md).
- **G5 — GPU particle system** (`fuhglgraphics::particles`, `include/fuhglgraphics/particles/`,
  `src/particles/`): `ParticleSystem` (PIMPL) with emitter + integrate compute shaders over
  an SSBO (GL >= 4.3, same pattern as FuhGLCore's GpuCuller — the SSBO is simultaneously the
  divisor-1 instance-attribute buffer) rendered as instanced camera-facing billboards in the
  G3 renderer's "particles" post pass (additive/alpha blend, soft-particle depth fade vs the
  G-buffer depth); on GL 3.3–4.2 the identical math runs on the CPU (`CpuSim`, unit-tested)
  and is streamed as instance data — F39-style fallback, toggle `render::Effect::Particles`.
  Context-local resource reuse: `ParticleSystem::reset(cfg)` retains shaders and
  buffers, clears every simulation slot and counter, and deterministically restarts
  the emitter without recompilation. Both paths enforce the per-system capacity;
  CPU uploads are bounded and the GPU counts recycled slots correctly. The real
  forward framebuffer smoke verifies reset, replay, and saturation. A caller-owned
  pool controls aggregate resource lifetime and budget.
  Optional validated `ParticleLifetimeCurve` size multiplier (2–16 normalized
  keys, empty = 1): the shared forward/deferred billboard shader samples each
  particle's actual age, without changing simulation or instance-buffer layout.
  Unit and real framebuffer smokes cover interpolation, hidden/visible size,
  default restoration and CPU/GPU paths. An independent optional
  `alphaOverLife` curve uses those same bounds and per-particle age, multiplying
  stored alpha in all billboard shading/blending modes while retaining existing
  fades and simulation. Unit, forward and deferred framebuffer smokes verify
  the independent curves, zero/partial/full alpha, reset/replay and restoration.
  Optional independent `colorOverLife` uses 2–16 normalized age/RGB keys
  (empty = white), applying a channel-wise multiplier after legacy shading
  without changing stored color, alpha or simulation. Unit, forward and
  deferred framebuffer tests cover age, shading modes, reset and restoration.
  Explicit one-shot integer births via `update(dt, burstCount)` supplement
  the continuous rate without modifying its fractional accumulator or restarting
  the emitter. CPU free-slot limits and GPU recycling bound the combined births;
  dropped counts are never queued. CPU tests and actual forward framebuffer
  smokes cover rate-zero bursts, combined rate, replay and expiration.
  Optional borrowed RGBA8 billboard texture: normalized UV modulation of shaded RGB
  and opacity before blending, with lazily reused forward/deferred shader variants.
  Reset clears the borrowed selection; no texture upload/ownership or simulation changes.
  Real CPU/GPU forward and deferred framebuffer smokes verify white, transparent,
  and split textures, state restoration and the legacy fallback.
  Bounded unlit ribbons/beams: `render::RibbonGeometry` builds a fixed-size
  camera-facing triangle strip from 2–128 world-space points; the context-local
  `RibbonRenderer` reuses a VBO and shader for Alpha/Additive draws into an
  existing color/depth target; the untextured forward draw has no sampler. Optional
  borrowed `FrameInputs::ribbons` (first 64 descriptors) use the existing
  Deferred HDR transparent pass before bloom and sample unattached opaque
  depth with matching jitter and internal pixel coordinates. Low ignores the
  list. No depth writes, history or new frame renderer; the shared guard
  restores state. Unit and real forward/deferred framebuffer smokes cover
  geometry, replay and occlusion, including split G-buffer after resize.
  Optional caller-owned RGBA8 ribbon textures modulate existing normalized UVs
  before blending, with lazy shader variants and restored unit-zero texture/sampler
  state. No geometry change or ownership transfer. Transparency sorting remains separate.
  G9 integration: `scene::ParticleEmitterComponent` → `FrameData::particleSystems` →
  `DeferredRenderer::render(..., &particleSystems)`. See `tests/test_particles.cpp`,
  `tests/gl_smoke_particles.cpp`, `examples/particles_screenshot`,
  `docs/images/g5_particles_*.png` and the [G5 tutorial](../en/tutorials/g5_particles.md).
- **G6 — animation/skinning** (`fuhglgraphics::anim`, `include/fuhglgraphics/anim/`,
  `src/anim/`): `AnimationClip`/`TrsChannel` (keyframe channels per node name, lerp +
  slerp sampling via `fuhgl::math::slerp`), `AnimationPlayer`
  (`play(name, LoopMode::Once|Loop|PingPong, speed)`, `update(dt)`, `applyTo(scene)` /
  node-map overload — writes TRS into the named nodes before `fillFrame()`), `Skeleton`
  (joint nodes + inverse bind matrices, `updatePalette()` → palette = jointWorld * IBM)
  and CPU skinning `skinMeshCpu()` (the requirement allows "CPU or GPU" — the CPU path
  is implemented; a GPU matrix-palette SSBO in the G3 G-buffer pass on GL >= 4.3 is future
  work). G4 extension: glTF `animations[]`/`skins[]` (incl. JOINTS_0/WEIGHTS_0) parsed into
  `GltfAsset::{animations, skins}` and mapped by `instantiateGltf()` onto
  `GltfGpuResources::{player, skeletons, nodePtrs, skinnedMeshes}`. G9:
  `scene::AnimationComponent` holds a player. See `tests/test_anim.cpp`,
  `tests/gl_smoke_anim.cpp` (fixture .glb with clip+skin; rendered frames at t=0 vs t=1
  differ), `examples/animation_screenshot`, `docs/images/g6_animation_*.png` and the
  [G6 tutorial](../en/tutorials/g6_animation.md).
- **G7 — light probes / SH irradiance GI** (`fuhglgraphics::probes`,
  `include/fuhglgraphics/probes/light_probes.hpp`, `src/probes/light_probes.cpp`):
  `LightProbeGrid` — a regular grid of SH L2 irradiance probes over an AABB
  (GL 3.3-capable: seven RGBA16F 3D textures on units 17–23, hardware-trilinear
  interpolation in the G3 lighting pass). CPU bake (`bake()`): fibonacci-sphere rays
  against a world-space triangle soup, one bounce (sky radiance via a
  `skyRadiance(dir)` callback + direct lights with shadow-ray occlusion), projected onto
  SH L2 (`shProject`/`shBasis`/`shIrradiance`, pure + unit-tested). The lighting pass
  replaces the diffuse ambient with `albedo/π * E(n)` from the probes when
  `Effect::LightProbes` is on (IBL keeps its specular part; `lightProbeStrength` scales
  it) — diffuse indirect light / color bleeding. G9: `scene::LightProbeComponent` →
  `FrameData::lightProbes` → `DeferredRenderer::render(..., lightProbes)` (lazy texture
  upload in render). See `tests/test_probes.cpp`, `tests/gl_smoke_probes.cpp`,
  `examples/probes_screenshot`, `docs/images/g7_probes_*.png` and the
  [G7 tutorial](../en/tutorials/g7_light_probes.md).
- **G8 — decals / projected textures** (`render::Decal` in
  `include/fuhglgraphics/render/decals.hpp`, decal pass in `src/render/deferred_renderer.cpp`
  + `kDecalVert/kDecalFrag` in `src/render/deferred_glsl.hpp`): oriented box decals
  projected into the G-buffer albedo + normal attachments between the geometry pass and
  the lighting pass — the MaterialId attachment gates the target surfaces
  (`materialIdMask`, "material-ID/stencil from G3"); box projection onto the dominant face
  axis of the surface normal, optional albedo texture + normal map, `opacity`, sorted
  back-to-front, limited to `render::kMaxDecals` = 16 (farthest dropped with a one-time
  warning); with MSAA the pass runs after the resolve. All modes read a separate snapshot of
  the geometry albedo, normal and depth (three tracked, lazily allocated textures; no
  attachment feedback). Incomplete copy targets omit decals until renderer recreation.
  Overlapping marks sample the original geometry, not an earlier mark. New `render::Effect::Decals`
  (kEffectCount = 12). Pure projection helper `render::decalProject()` (unit-tested).
  G9: `scene::DecalComponent` → `FrameData::decals` →
  `DeferredRenderer::render(..., &decals)`. See `tests/test_render.cpp` (decalProject),
  `tests/gl_smoke_decals.cpp` (mark appears only when enabled, material-ID mask gates it; full/split/MSAA paths and lazy resource tracking),
  `examples/decals_screenshot`, `docs/images/g8_decals_*.png` and the
  [G8 tutorial](../en/tutorials/g8_decals.md).
- **G10 — quick upgrades (roadmap 7)** — implemented: MSAA wiring+test in G3
  (`create(w, h, msaaSamples)`, MSAA G-buffer + resolve, gl_smoke_render), CSM contact
  hardening via the F45 shadow kit (PCSS penumbra, texel snap, cascade blend — PR #4),
  temporal upscaling (FSR1-style EASU+RCAS after TAA — G3), and now: **DoF bokeh**
  (`Effect::Dof`, post pass between upscale and tonemap, hexagonal bokeh gather, CoC from
  the G-buffer depth; `EffectParams::dofFocusDist/dofStrength/dofMaxCoC`), **mini debug
  HUD** (`render::DebugHud` on FuhGLCore's TextRenderer — fps, frame ms, per-effect
  on/off; `Effect::DebugHud`, drawn after the post graph; `hud().fps()` /
  `lastFrameMs()`), **CI screenshot perceptual diff** (`docs/screenshot_diff.py`, pure
  python3, PSNR threshold, run in the `docs-screenshots` job over `docs/images/ci/` vs
  `docs/images/`). kEffectCount = 14. See `tests/gl_smoke_g10.cpp`,
  `examples/dof_screenshot`, `docs/images/g10_*.png` and the
  [G10 tutorial](../en/tutorials/g10_upgrades.md).
- **G2/G11 — in progress:** `editor::GlViewportWidget` (G2 building block) is implemented;
  G11 got the on-disk asset cache (`io::AssetCache`, content-hash keyed) and the JSON
  render/effect config (`scene::effectsToJson`/`effectsFromJson`/`setEffectParam` in
  `scene/serialize.hpp`). Still open: full minimal Qt editor beyond the asset creator.
- **G13 — water rendering** (`fuhglgraphics::water`, `include/fuhglgraphics/water/`, `src/water/`, G3 renderer extension in `src/render/`): implemented — see `tests/test_water.cpp`, `tests/gl_smoke_water.cpp`, `examples/water_screenshot`, `docs/images/g13_water_*.png` and the [G13 tutorial](../en/tutorials/g13_water.md).
- **G14 — GPU skinning** (`fuhglgraphics::anim::GpuSkinner`, `include/fuhglgraphics/anim/gpu_skinner.hpp`,
  `src/anim/gpu_skinner.cpp`): implemented — see `tests/gl_smoke_gpu_skin.cpp`,
  `examples/gpu_skinning_screenshot`, `docs/images/g14_gpu_skinning_*.png` and the
  [G14 tutorial](../en/tutorials/g14_gpu_skinning.md).
- **G15 — SSAO** (`fuhglgraphics::render::ssao` pure helpers in `include/fuhglgraphics/render/ssao.hpp`
  + `src/render/ssao.cpp`, "ssao" post-graph pass + `Effect::Ssao` in the G3 renderer, AO
  sampled by the lighting pass on unit 6): implemented — see `tests/test_ssao.cpp`,
  `tests/gl_smoke_ssao.cpp`, `examples/ssao_screenshot`, `docs/images/g15_ssao_*.png` and the
  [G15 tutorial](../en/tutorials/g15_ssao.md).
- **G16 — screen-space reflections** (`include/fuhglgraphics/render/ssr.hpp` pure helpers,
  `kSsrFrag` + "ssr" post-graph pass in the G3 renderer, `Effect::Ssr`, output `hdrS` feeding
  the water/particles passes): implemented — see `tests/test_ssr.cpp`, `tests/gl_smoke_ssr.cpp`,
  `examples/ssr_screenshot`, `docs/images/g16_ssr_*.png` and the [G16 tutorial](../en/tutorials/g16_ssr.md).
- **G17 — bloom** (`include/fuhglgraphics/render/bloom.hpp` pure helpers, `kBloomFrag` +
  "bloom" post-graph pass after particles / before TAA (`hdrP` -> `hdrB`), `Effect::Bloom`,
  adjustable `bloomThreshold`): implemented — see `tests/test_bloom.cpp`,
  `tests/gl_smoke_bloom.cpp`, `examples/bloom_screenshot`, `docs/images/g17_bloom_*.png` and
  the [G17 tutorial](../en/tutorials/g17_bloom.md).
- **G18 — picking / ray-casting on the scene graph** (`include/fuhglgraphics/scene/picking.hpp`,
  `src/scene/picking.cpp`): implemented — `scene::pick()` (ray from screen pixel, world-AABB
  culling, Möller–Trumbore on `MeshEntry::meshData`), pure + unit-tested; see
  `tests/test_picking.cpp`, `tests/gl_smoke_picking.cpp`, `examples/picking_screenshot`,
  `docs/images/g18_picking_*.png` and the [G18 tutorial](../en/tutorials/g18_picking.md).
- **G19 — scene serialization** (`include/fuhglgraphics/scene/serialize.hpp`,
  `src/scene/serialize.cpp`, `io::writeJson`/`writeJsonFile` in `io/json.*`): implemented —
  Scene <-> `io::Json` round-trip (nodes TRS, effects list+params, instancing, mesh entries
  with a `MeshResolver` callback for GL meshes + `defaultShapeResolver` for box/quad specs,
  light/decal/animation components) plus `saveScene`/`loadScene` (.json files); see
  `tests/test_serialize.cpp`, `tests/gl_smoke_serialize.cpp`, `examples/serialization_screenshot`,
  `docs/images/g19_serialization_*.png` and the [G19 tutorial](../en/tutorials/g19_serialization.md).
- **G20 — terrain + LOD integration** (`scene::TerrainComponent` in `scene/component.hpp` +
  `src/scene/component.cpp`, FuhGLCore F38/F41 `terrainLods`/`LodMesh`/`resolveLodMesh`,
  `DrawItem::lod` in `Scene::fillFrame()`, terrain AABB in `Node::computeAabb`,
  `SceneView::lastLodLevel` propagated by `DeferredRenderer::render()`): implemented —
  `create()` builds a procedural heightmap + LOD levels (GL), `heightAt()` places objects,
  per-frame level selection by camera distance; see `tests/test_terrain_lod.cpp`,
  `tests/gl_smoke_terrain.cpp`, `examples/terrain_screenshot`,
  `docs/images/g20_terrain_*.png` and the [G20 tutorial](../en/tutorials/g20_terrain_lod.md).
- **G21 — volumetric fog / clouds** (`include/fuhglgraphics/render/volumetric.hpp` pure helpers
  — hash/noise/fBm, height-falloff density, Henyey–Greenstein, CPU raymarcher — plus
  `kVolumetricFrag` + "volumetric" post pass in the G3 renderer after particles / before bloom
  (hdrP -> hdrV -> hdrB), `Effect::VolumetricFog`, `EffectParams::volumetric*`): implemented —
  see `tests/test_volumetric.cpp`, `tests/gl_smoke_volumetric.cpp`, `examples/volumetric_screenshot`,
  `docs/images/g21_volumetric_*.png` and the [G21 tutorial](../en/tutorials/g21_volumetric_fog.md).
- **G22 — wetness / rain on PBR** (`include/fuhglgraphics/render/wetness.hpp` pure helpers +
  `kLightFragWetness` block in the G3 lighting pass, `Effect::Wetness`,
  `EffectParams::wetness*`, SSR strength boost via `wetnessAmount`): implemented — up-facing
  surfaces get a glossy film (roughness -> 0.06) + darker albedo, noise puddle mask in
  depressions, SSR reflects more when wet; see `tests/test_wetness.cpp`,
  `tests/gl_smoke_wetness.cpp`, `examples/wetness_screenshot`, `docs/images/g22_wetness_*.png`
  and the [G22 tutorial](../en/tutorials/g22_wetness.md).
- **G23 — tonemapping operators + bloom threshold** (`include/fuhglgraphics/render/tonemap.hpp`
  pure CPU twins + `uOperator` in `kTonemapFrag`, `render::TonemapOperator` (ACES/Reinhard/
  Uncharted2/linear) on `DeferredRenderer::tonemapOperator` + `EffectParams::tonemapOperator`,
  bloom threshold adjustable via `bloomThreshold` since G17): implemented — see
  `tests/test_tonemap.cpp`, `tests/gl_smoke_tonemap.cpp`, `examples/tonemap_screenshot`,
  `docs/images/g23_tonemap_*.png` and the [G23 tutorial](../en/tutorials/g23_tonemap.md).
- **G12 — asset creator + MCP** — implemented (phases P1–P5; the Qt tool was replaced by the Qt-free `fuhglgraphics_editor` in 2026-12, see [overview.md](../editor/overview.md); the text below is the historical record):
  `tools/asset_creator/` executable `fuhglgraphics_asset_creator` (built with
  `FUHGLGRAPHICS_WITH_QT=ON` + `FUHGLGRAPHICS_BUILD_TOOLS=ON`): MVC tool with scene tree +
  inspector + asset browser (left dock), a G3 `DeferredRenderer` viewport with orbit camera
  + `scene::pick` selection (center), and an LLM chat over MCP (right dock) — external stdio
  server command (settings dialog, keys from the env only) or the **builtin in-repo
  catalog**. `.fasset` JSON project files (`scene::serialize` + `io::writeJson`), imported
  assets cached by content hash in `<project>/.cache` (G11 `io::AssetCache`), UI
  multilingual (English default, German first translation). The Qt-free MCP layer in the
  library (`include/fuhglgraphics/mcp/`, `src/mcp/`): `mcp::jsonrpc` (JSON-RPC 2.0
  line-delimited build/parse), `mcp::tool_catalog` (`tools/list`/`tools/call`) and
  `mcp::mcp_server` (stdio server), plus the standalone Qt-free executable
  `tools/mcp_server` → `fuhglgraphics_mcp_server`. The catalog makes the **procedural
  functions G24–G31** (`procedural_noise`, `procedural_marching_cubes`, `procedural_lsystem`,
  `procedural_wfc`, `procedural_voronoi`, `procedural_sdf`, `procedural_creature`,
  `procedural_worldgen`), the **deferred-render settings** (`render_list_effects`,
  `render_set_effect`, `render_get_settings`, `render_set_param(s)` over `render::Effect` +
  `scene::EffectParams`) and the **G13 water parameters** (`water_add_to_scene`,
  `water_get_params`, `water_set_params`) accessible over MCP; generated meshes attach as
  scene nodes when the host binds GL resolvers (`attach: true`). Tool results carrying an
  `assetAction` are applied as undoable commands (LLM → editor bridge). See
  `tests/test_mcp.cpp`, `tools/mcp_server/main.cpp`, CI MCP smoke (stdio tools/list +
  tools/call) and `xvfb-run ... --version`, `docs/images/` n/a (no screenshot),
  [G12 tutorial](../en/tutorials/g12_asset_creator.md) and
  [docs/editor/overview.md](../editor/overview.md). P5 done: 3D gizmo (translate/rotate/scale with
  undoable drags, `tools/asset_creator/gizmo.*`), glTF thumbnails in the asset browser
  (`thumbnailer.*`, cached in `<project>/.cache/thumbs`), animation playback in the viewport
  (View menu / Space), glb export (`io::exportSceneGlb`, `io/glb_export.hpp` — pure CPU
  glTF 2.0 .glb writer: nodes+TRS, meshes from CPU `meshData`, pbr materials; round-trips
  through `io::loadGltf`, unit-tested; File → "Export glTF (.glb)..." in the tool).
- **G24 — procedural noise module (CPU)** — implemented: `procedural::Noise` in
  `include/fuhglgraphics/procedural/noise.hpp` (header-only value type, deterministic per
  seed): value noise 2D/3D, Perlin 2D/3D (delegates to `fuhgl::math::Noise`), Simplex
  2D/3D (Gustavson), fBm / ridged / turbulence over a selectable base, domain warp
  (`warp2`/`warp3`), `height2` terrain field. See `tests/test_procedural_noise.cpp`,
  `examples/noise_screenshot`, `docs/images/g24_noise_*.png` and the
  [G24 tutorial](../en/tutorials/g24_procedural_noise.md).
- **G25 — marching cubes (voxel → mesh)** — implemented: `procedural::VolumeGrid` +
  `sampleField()` + `marchingCubes()` (classic 33-case Lorensen & Cline polygonisation,
  linear edge interpolation, gradient normals, lattice-edge vertex welding → watertight
  indexed `MeshData`) and `marchingCubesChunked()` (one MeshData per chunk, shared boundary
  point planes → exact seams) in `include/fuhglgraphics/procedural/marching_cubes.hpp` +
  `src/procedural/marching_cubes.cpp`. See `tests/test_procedural_mc.cpp`,
  `tests/gl_smoke_procedural.cpp`, `examples/marching_cubes_screenshot`,
  `docs/images/g25_marching_cubes_*.png` and the
  [G25 tutorial](../en/tutorials/g25_marching_cubes.md).
- **G26 — L-systems (Lindenmayer) → mesh** — implemented: `procedural::LSystem` in
  `include/fuhglgraphics/procedural/lsystem.hpp` + `src/procedural/lsystem.cpp`:
  `derive()` (deterministic rule rewriting) + `generate()` 3D turtle interpretation
  (F/f draw/move, +− roll, &^ pitch, \| yaw, [ ] push/pop with radius taper, L leaf quads)
  → `MeshData` (tapered cylinders + leaf quads); presets `makeTree(variant)`, `makeFern()`,
  `makeBush()`. See `tests/test_procedural_lsystem.cpp`, `examples/lsystem_screenshot`,
  `docs/images/g26_lsystem_*.png` and the [G26 tutorial](../en/tutorials/g26_lsystem.md).
- **G27 — wave function collapse (tiled)** — implemented: `procedural::Wfc` in
  `include/fuhglgraphics/procedural/wfc.hpp` + `src/procedural/wfc.cpp`: `WfcTile` edge tags
  in cyclic dir order (E, S, W, N) + 4 rotations (`wfcRotatedTags`), `compatible()`,
  `solve(seed, maxBacktracks)` with min-entropy selection, AC-3-style propagation, border-tag
  constraint and seeded backtracking; preset `Wfc::makeDungeonTiles()` (floor, wall bands,
  caps, corners, doors, pillar). Placements instantiate as G9 nodes. See
  `tests/test_procedural_wfc.cpp`, `examples/wfc_screenshot`, `docs/images/g27_wfc_*.png`
  and the [G27 tutorial](../en/tutorials/g27_wfc.md).
- **G28 — Voronoi diagrams** — implemented: `procedural::voronoi2d(n, min, max, seed)`
  (seeded points, convex cell polygons via half-plane clipping, adjacency edges),
  `voronoiDistances` (F1/F2), `extrudeCells` (cell prisms → `MeshData` with gap shrink,
  per-cell height/color jitter) in `include/fuhglgraphics/procedural/voronoi.hpp` +
  `src/procedural/voronoi.cpp`. See `tests/test_procedural_voronoi.cpp`,
  `examples/voronoi_screenshot`, `docs/images/g28_voronoi_*.png` and the
  [G28 tutorial](../en/tutorials/g28_voronoi.md).
- **G29 — SDF / 3D fractals (Mandelbulb)** — implemented: `procedural::sdf` primitives
  (sphere, box, roundedBox, plane, cylinder), `smoothMin`, `mandelbulb` (DE, power 8) in
  `include/fuhglgraphics/procedural/sdf.hpp` + `src/procedural/sdf.cpp`, and
  `procedural::meshFromSdf(field, min, max, res)` which meshes any SDF via the G25 marching
  cubes. See `tests/test_procedural_sdf.cpp`, `examples/mandelbulb_screenshot`,
  `docs/images/g29_mandelbulb_*.png` and the [G29 tutorial](../en/tutorials/g29_mandelbulb.md).
- **G30 — procedural creatures (skeleton + SDF -> mesh)** — implemented:
  `procedural::Skeleton`/`SkeletonNode`/`BodyPart` (graph, `finalize()` -> world-space
  ellipsoid+capsule prims with broadphase AABBs), `creatureSdf()` (G29 `smoothMin` join + G24
  simplex fBm detail), `meshCreature()` (G25 marching cubes, analytic gradient normals,
  per-vertex curvature via SDF Laplacian in the vertex color channel, cylindrical UV unwrap),
  `bakeCreatureMaps()` (albedo + tangent normal maps baked from 3D object-space worley/simplex
  noise, seamless) in `include/fuhglgraphics/procedural/creature.hpp` + `src/procedural/
  creature.cpp`; presets `makeQuadruped()` / `makeReptile()`. See
  `tests/test_procedural_creature.cpp`, `examples/creature_screenshot`,
  `docs/images/g30_creature_*.png` and the [G30 tutorial](../en/tutorials/g30_creature.md).
- **G38 — weather system** — implemented (phases A1–A9, see
  [docs/world/weather.md](../world/weather.md) and the G38 row above): `weather::WeatherSystem`
  core, `Effect::Sky`/`Effect::Lightning` in the G3 renderer, cloud-driven volumetrics, rain
  emitter preset + wetness coupling, lightning bolt helper, `scene::WeatherComponent` +
  serialization; CPU sky twins in `render/sky.hpp`.
- **G40 — custom post passes + comic look** — implemented: `DeferredRenderer::PostPass`
  registry with `"@chain"` input resolution, `"ldr"`/`"present"` final-chain restructure,
  `Effect::ComicLook` final pass (posterize + Sobel ink edges), `scene::EffectParams` +
  serialization, `tests/test_postpass.cpp` + `tests/gl_smoke_comic.cpp`,
  `examples/comic_screenshot`, G40 tutorial en/de; see the G40 row above.
- **G43–G45 — sea state, physically based fire/heat haze, glass** — implemented:
  `include/fuhglgraphics/water/sea_state.hpp` + `src/water/sea_state.cpp`,
  `include/fuhglgraphics/render/fire.hpp` + `src/render/fire.cpp`,
  `include/fuhglgraphics/render/glass.hpp` + `src/render/glass.cpp`, GLSL in
  `src/render/fx_glsl.hpp`, `Effect::Glass` / `Effect::Fire` / `Effect::HeatHaze`,
  `scene::FireComponent` / `scene::GlassComponent`; tests `tests/test_fx_physics.cpp` +
  `tests/gl_smoke_fx.cpp`; examples `examples/sea_state_screenshot` and
  `examples/zombie_cave_screenshot`; tutorial
  [G43–G45](../en/tutorials/g43_g45_sea_fire_glass.md).
- **G41 — 2D engine / UI layer** — implemented: `ui/` module (`include/fuhglgraphics/ui/`, `src/ui/`): `Batch2D` (batched quads/lines/text in one dynamic VBO, embedded 8x8 font atlas, SDF rounded rects, scissor stack), `Font`, input `Event`s, `Signal`/`Property<T>`/`bindTwoWay` (backend<->GUI), `Widget`/`Container` + Free/HBox/VBox/Grid layouts + `Theme`, widgets (Label, Button, Checkbox, RadioButton, Slider, ProgressBar, LineEdit, ListBox, Panel, Image, TreeView, TabView, SplitView, PropertyGrid, MenuBar, ContextMenu, TextArea), `ui::WindowInput` (fuhgl::Window -> UI events, text, clipboard, cursor), `UiRoot`, G3 integration (`makeOverlayPass` overlay post pass, `WorldSurface` + `pickUv` world-space UI on a 3D screen model). Tests: `tests/test_ui.cpp` (pure CPU) + `tests/gl_smoke_ui.cpp`; example `examples/ui_screenshot`; [G41 tutorial](../en/tutorials/g41_ui_2d.md).
- **G37 — ecophysiological vegetation generator** — implemented: `procedural::VegetationGenerator`
  in `include/fuhglgraphics/procedural/vegetation.hpp` + `src/procedural/vegetation.cpp`:
  `EcoEnvironment` (temperature/humidity/wind/standDensity/season — same parameter space as
  the G31 terrain climate maps), `deriveGrowthForm()` (climate→geometry rule table),
  `spaceColonization()` (light attractors, kill distance, wind vector on growth dirs,
  leader/apical-dominance self-pruning, trunk-protected prune-below pass),
  `applyPipeModel()` (Da Vinci rule R^n = Σ r_i^n, n≈2), `generate()` → `VegetationMesh`
  (branch cylinders + leaf kites/needles/thorns with baked leaf-age/autumn/bark-crack/moss
  vertex tints, uv.x = age/radius, uv.y = wet side, `VegetationMaterial` shader params incl.
  `sss` for G33 `Effect::Subsurface` backlighting). G31 `generateWorld` landscape trees are
  grown from the per-cell climate maps with it. See `tests/test_procedural_vegetation.cpp`,
  `examples/vegetation_showcase`, `docs/images/g37_vegetation_*.png`, the design doc
  [docs/world/vegetation.md](../world/vegetation.md) and the
  [G37 tutorial](../en/tutorials/g37_vegetation.md).
