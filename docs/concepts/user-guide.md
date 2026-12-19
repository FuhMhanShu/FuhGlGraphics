# FuhGlGraphics — User Guide (descriptive)

The technical part is in [development.md](../developer/development.md); the agreed requirements are in
[requirements.md](../project/requirements.md).

## Concepts

- **FuhGLCore base (G1).** FuhGlGraphics does not load GL functions, open windows or do
  math itself — `fuhgl::gl`, `fuhgl::Window`, `fuhgl::math` and the FuhGLCore pipelines
  come from [FuhGLCore](https://github.com/FuhMhanShu/FuhGLCore). FuhGlGraphics links
  `FuhGLCore::fuhglcore` PUBLIC, so consumers get it transitively.
- **No Qt.** Editor and tools use FuhGLCore's window plus the G41 UI; the whole repository builds without Qt.
- **Deferred renderer (G3).** `fuhglgraphics::render::DeferredRenderer` builds on FuhGLCore's
  `RenderGraph` + `ShadowMap`/`CascadeShadowMap`/`Environment` with an extended G-buffer
  (albedo+normal, metallic/roughness/AO, emissive, motion vectors, material ID — see
  `render/gbuffer.hpp`), PBR lighting reusing FuhGLCore lights/shadows/IBL, and its own post
  chain on a `render::RenderGraph` (TAA → FSR1-style EASU+RCAS upscaling → ACES tonemap) with
  per-effect toggles (`setEffectEnabled(render::Effect::Taa, ...)`) and F39/F40-style
  capability gating. Extras: `setSkyCubemap(&cube)` renders a real sky cubemap for
  background pixels (instead of the skyTop/skyBottom gradient), and `renderer.godRays`
  adds occlusion-tested god rays toward the sun in the tonemap pass (G-buffer depth as
  occluder, sun disk from the first directional light). Quick start:
  [G3 tutorial](../en/tutorials/g3_deferred_renderer.md),
  result: [screenshot](../images/g3_deferred_1280x720.png),
  landscape with cloud sky + sun + fog + god rays: [screenshot](../images/g9_landscape_sky_sun_fog_rays.png).

  ```cpp
  fuhglgraphics::render::DeferredRenderer renderer;
  renderer.create(1280, 720, /*msaaSamples=*/0);   // needs a current GL >= 3.3 context
  renderer.enableCsmShadows(2048, 4);              // shadows via FuhGLCore CascadeShadowMap
  renderer.setShadowFilter(fuhgl::render::ShadowFilter::Pcss); // F45 shadow kit: pcf3x3|poisson|pcss|vsm
  // renderer.shadowSnapToTexels = true;            // texel-snapped cascade VPs (less swimming)
  // renderer.shadowCascadeBlend = 0.25f;           // cross-fade cascades near the splits
  // renderer.enablePointShadow(-1, 1024);          // cube shadow map for the first point light
  // renderer.contactShadowsEnabled = true;         // screen-space contact shadows (F46)
  renderer.setRenderScale(0.75f);                  // internal res 75%, FSR1-style upscale
  // per frame:
  renderer.render(scene);                          // fuhgl::render::SceneView
  // renderer.output() is the LDR frame; renderer.texMotion()/texMaterialId()/... the G-buffer
  ```
- **glTF import (G4).** `fuhglgraphics::io::loadGltf(path)` loads glTF 2.0 files (.gltf/.glb;
  core + `KHR_materials_pbrMetallicRoughness`, embedded base64 / external `.bin` buffers /
  GLB BIN chunk, PNG/JPEG decoded by the built-in decoders, no Qt needed) into plain data
  (`GltfAsset`: meshes as FuhGLCore `render::MeshData`, materials, images, nodes, scenes).
  `io::instantiateGltf(asset, scene, gpu)` maps the default scene onto the G9 scene graph
  with GL meshes/materials/textures (needs a current GL context). Errors are `bool` + log,
  never exceptions. Quick start: [G4 tutorial](../en/tutorials/g4_gltf_loader.md), demo tool
  `examples/gltf_demo`, screenshots: [ship](../images/g4_gltf_ship.png),
  [no shadows](../images/g4_gltf_ship_no_shadows.png), [no IBL](../images/g4_gltf_ship_no_ibl.png),
  [chest](../images/g4_gltf_chest.png).

  ```cpp
  fuhglgraphics::io::GltfAsset asset;
  if (!fuhglgraphics::io::loadGltf("ship.glb", asset)) { /* err string, bool+log */ }
  fuhglgraphics::scene::Scene scene;
  fuhglgraphics::io::GltfGpuResources gpu;          // needs a current GL context
  fuhglgraphics::io::instantiateGltf(asset, scene, gpu);   // TRS of the glTF nodes preserved
  fuhglgraphics::scene::FrameData frame;
  scene.fillFrame(frame, nullptr, 1280, 720);
  frame.effects.applyTo(renderer);
  renderer.render(frame.view, &frame.materialIds, &frame.castShadow);
  ```
- **Scene graph (G9).** On top of FuhGLCore's flat `DrawItem` list: `scene::Node` with local
  TRS + world transform, children and a polymorphic component list — `MeshComponent` (several
  `MeshEntry` meshes per node, each with its own local offset, material parameters, albedo +
  normal-map textures, `castShadow` flag and material ID), `LightComponent`, `CameraComponent`
  (decal / particle-emitter / probe components attach the same way once G8/G5/G7 land) — plus
  per-node `Effects` (a list of `render::Effect` + `EffectParams`, merged as a union over all
  nodes per frame, parameters of the last-visited node win) and an `instancing` property
  (grid/random layouts, one instanced draw call per node). `Scene::fillFrame()` updates world
  transforms + world AABBs, frustum-culls and fills a `FrameData` (SceneView + parallel
  `materialIds`/`castShadow` + merged `Effects`) for the G3 renderer. Quick start:
  [G9 tutorial](../en/tutorials/g9_scene_graph.md), screenshots:
  [docs/images/](../images/g9_scene_graph.png).

  ```cpp
  fuhglgraphics::scene::Scene scene;
  auto& mc = scene.root().createChild("hero").attach<fuhglgraphics::scene::MeshComponent>();
  auto& e = mc.addMesh(&mesh);                 // several meshes per node: mc.addMesh(&other)
  e.albedo = {0.9f, 0.4f, 0.2f}; e.albedoTexture = &tex; e.normalMap = &nrm;
  e.materialId = 7; e.castShadow = true;
  scene.root().effects.enable(fuhglgraphics::render::Effect::Taa);
  fuhglgraphics::scene::FrameData frame;
  scene.fillFrame(frame, nullptr, 1280, 720);  // camera from a CameraComponent
  frame.effects.applyTo(renderer);             // merged effects -> G3 DeferredRenderer
  renderer.render(frame.view, &frame.materialIds, &frame.castShadow);
  ```
- **Particles (G5).** `particles::ParticleSystem` (PIMPL): emitter + integrate compute
  shaders over an SSBO on GL >= 4.3 (`system.gpu()`), CPU fallback (same math in `CpuSim`)
  below; rendered as instanced camera-facing billboards in the G3 renderer's "particles"
  post pass (additive/alpha blend, soft-particle depth fade against the G-buffer depth).
  As a G9 component: attach `scene::ParticleEmitterComponent` to a node — `fillFrame()`
  collects the systems into `FrameData::particleSystems`, pass them to
  `renderer.render(view, &materialIds, &castShadow, &frame.particleSystems)` (toggle:
  `render::Effect::Particles`). Quick start: [G5 tutorial](../en/tutorials/g5_particles.md),
  demo `examples/particles_screenshot`, screenshots:
  [fire](../images/g5_particles_fire.png), [smoke](../images/g5_particles_smoke.png),
  [pollen](../images/g5_particles_pollen.png).

  ```cpp
  auto& em = node.attach<fuhglgraphics::scene::ParticleEmitterComponent>();
  em.config.position = {0.f, 0.35f, 0.f}; em.config.rate = 350.f; // ...
  em.system.create(8192, em.config);              // needs a current GL context
  // per frame:
  em.system.update(dt);
  renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems);
  ```
- **Animation & skinning (G6).** `fuhglgraphics::anim` (new module, `anim/animation.hpp`):
  `AnimationClip` (TRS keyframe channels per node name, sampled with lerp + slerp),
  `AnimationPlayer` (`play(name, LoopMode::Once|Loop|PingPong, speed)`, `update(dt)`,
  `applyTo(scene)` writes the sampled TRS into the named nodes — call it before
  `Scene::fillFrame()`), and skeletal skinning on the CPU (the requirement allows
  "CPU or GPU"): `Skeleton` (joint nodes + inverse bind matrices,
  `updatePalette(jointNodePtrs)` → palette = jointWorld * inverseBind) plus
  `skinMeshCpu()` deforms a bind-pose mesh (+ `SkinWeights`) into a dynamic mesh per
  frame. The G4 glTF loader parses `animations[]`/`skins[]` (incl. JOINTS_0/WEIGHTS_0)
  and `io::instantiateGltf()` maps them onto `GltfGpuResources::{player, skeletons,
  nodePtrs, skinnedMeshes}`. G9 integration: `scene::AnimationComponent` holds a player.
  Quick start: [G6 tutorial](../en/tutorials/g6_animation.md), demo
  `examples/animation_screenshot`, screenshots: [arm bent](../images/g6_animation_bend.png),
  [arm straight](../images/g6_animation_straight.png),
  [no effects](../images/g6_animation_nofx.png).

  ```cpp
  fuhglgraphics::anim::AnimationPlayer player;
  player.addClip(clip);
  player.play("bend", fuhglgraphics::anim::LoopMode::PingPong);
  // per frame:
  player.update(dt);
  player.applyTo(scene);                    // TRS into the named nodes
  scene.fillFrame(frame, nullptr, 1280, 720);
  skeleton.updatePalette(jointNodePtrs);    // palette = jointWorld * inverseBind
  fuhglgraphics::anim::skinMeshCpu(base, weights, skeleton.palette, skinned);
  skinnedMesh.setMeshData(skinned);         // dynamic mesh, rendered by G3
  renderer.render(frame.view, &frame.materialIds, &frame.castShadow);
  ```
- **Light probes (G7).** `fuhglgraphics::probes::LightProbeGrid`: a regular grid of SH (L2)
  irradiance probes over an AABB, baked on the CPU (`bake()` — fibonacci-sphere rays against
  a world-space triangle soup, one bounce: sky radiance + direct lights with shadow-ray
  occlusion) and sampled with hardware-trilinear interpolation in the G3 lighting pass
  (seven RGBA16F 3D textures on units 17–23, GL 3.3-capable). The diffuse ambient term is
  replaced by `albedo/π * E(n)` from the probes (IBL keeps its specular part) — color
  bleeding from colored walls into shadows. Toggle: `render::Effect::LightProbes`, scale:
  `EffectParams::lightProbeStrength`. As a G9 component: attach
  `scene::LightProbeComponent` (owns the grid) — `fillFrame()` puts it into
  `FrameData::lightProbes`, pass it to
  `renderer.render(view, &materialIds, &castShadow, &particleSystems, frame.lightProbes)`.
  Quick start: [G7 tutorial](../en/tutorials/g7_light_probes.md), demo
  `examples/probes_screenshot`, screenshots: [probes on](../images/g7_probes_on.png),
  [off](../images/g7_probes_off.png), [no effects](../images/g7_probes_nofx.png).

  ```cpp
  fuhglgraphics::probes::BakeInput bake;
  bake.triangles = /* world-space soup */; bake.lights = frame.view.lights;
  bake.skyRadiance = [](const fuhgl::math::Vec3& d) { return skyColor(d); };
  auto& pc = node.attach<fuhglgraphics::scene::LightProbeComponent>();
  pc.grid.create(9, 4, 9, {-11.5f, 0.05f, -11.5f}, {11.5f, 3.8f, 11.5f});
  pc.grid.bake(bake);                       // CPU; GL textures upload lazily in render()
  // per frame:
  scene.fillFrame(frame, nullptr, 1280, 720);   // frame.lightProbes = &pc.grid
  frame.effects.enable(fuhglgraphics::render::Effect::LightProbes);
  frame.effects.applyTo(renderer);
  renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                  frame.lightProbes);
  ```
- **Decals (G8).** `fuhglgraphics::render::Decal` (plain data): oriented box decals projected
  into the G-buffer's albedo + normal attachments by a dedicated pass between the G-buffer
  geometry pass and the lighting pass — the G-buffer MaterialId attachment gates which
  surfaces receive a decal (`materialIdMask`). Box projection onto the dominant face axis,
  optional albedo texture + normal map, `opacity`, sorted back-to-front, capped at
  `render::kMaxDecals` (16). Toggle: `render::Effect::Decals`. G9:
  `scene::DecalComponent` → `FrameData::decals` →
  `renderer.render(..., &frame.decals)`. Quick start: [G8 tutorial](../en/tutorials/g8_decals.md),
  demo `examples/decals_screenshot`, screenshots: [on](../images/g8_decals_on.png),
  [off](../images/g8_decals_off.png), [no effects](../images/g8_decals_nofx.png).
- **Quick upgrades (G10).** `render::Effect::Dof`: depth of field with a hexagonal bokeh
  kernel — a post pass between upscale and tonemap, CoC from the linearized G-buffer depth
  (`dofFocusDist` / `dofStrength` / `dofMaxCoC` in `EffectParams`). `render::Effect::DebugHud`:
  `render::DebugHud` (PIMPL over FuhGLCore's TextRenderer, embedded 8x8 font) draws fps,
  frame ms and the on/off state of every effect into the output after the post graph —
  `renderer.hud().fps()`, `renderer.lastFrameMs()`. CI: `docs/screenshot_diff.py` does a
  perceptual PSNR diff of the rendered `docs/images/ci/*.png` against the checked-in
  references in the `docs-screenshots` job. Quick start:
  [G10 tutorial](../en/tutorials/g10_upgrades.md), demo `examples/dof_screenshot`,
  screenshots: [DoF on](../images/g10_dof_on.png), [off](../images/g10_dof_off.png),
  [HUD](../images/g10_hud.png).
- **Water (G13).** `water::WaterSurface` — a Gerstner-wave grid mesh with shading
  parameters (colors, fresnel, reflection strength, crest/shore foam, glint), animated via
  `surface.update(dt)`. As a G9 component (`scene::WaterComponent` → `FrameData::water`),
  rendered by the G3 renderer with `render::Effect::Water`: a planar-reflection pass
  (mirrored camera, clipped at the water plane) into `renderer.reflectionTexture()`, then a
  "water" post pass in the HDR chain (waves + fresnel mix of reflection/refraction + foam +
  sun glint + fog). Quick start: [G13 tutorial](../en/tutorials/g13_water.md), demo
  `examples/water_screenshot`, screenshots: [lake](../images/g13_water_1280x720.png),
  [close-up](../images/g13_water_closeup.png),
  [no reflection/foam](../images/g13_water_nofx.png).

  ```cpp
  auto& wc = waterNode.attach<fuhglgraphics::scene::WaterComponent>();
  wc.surface.create(160, 220.f);        // needs a current GL context; node translation = water level
  wc.surface.setDefaultWaves();          // or tune wc.surface.waves / colors / foam yourself
  // per frame:
  wc.surface.update(dt);                 // advance the waves
  scene.fillFrame(frame, nullptr, 1280, 720);   // frame.water = &wc.surface
  frame.effects.enable(fuhglgraphics::render::Effect::Water);
  frame.effects.applyTo(renderer);
  renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                  frame.lightProbes, &frame.decals, frame.water);
  ```
- **Picking (G18).** `scene/picking.hpp` (pure CPU, no GL): `scene::rayFromScreen()` builds
  the world ray through a pixel, `rayIntersectAabb()` / `rayIntersectTriangle()`
  (Möller–Trumbore) do the intersection math, and `scene::pick(scene, camera, w, h, px, py,
  hit)` returns the nearest `PickHit` {node, meshEntry, distance, point, triangle} — node
  world AABBs cull subtrees, triangles come from `MeshEntry::meshData` (set by the glTF
  loader for every primitive). Basis for editor selection/gizmos. Quick start:
  [G18 tutorial](../en/tutorials/g18_picking.md), demo `examples/picking_screenshot`,
  screenshots: [marker at hit](../images/g18_picking_marker.png).
- **Scene serialization (G19).** `scene/serialize.hpp`: `sceneToJson()`/`sceneFromJson()` for an
  in-memory Scene <-> `io::Json` round-trip and `saveScene()`/`loadScene()` for .json files
  (format `{"format":"fuhglgraphics-scene","version":1,"root":{node}}`: node TRS, effects +
  params, instancing, mesh/light/decal/animation components). GL meshes are stored as JSON mesh
  specs and re-created through a `MeshResolver` into a mesh arena — `defaultShapeResolver`
  handles `{"shape":"box"|"quad",...}`; `io::writeJson()`/`writeJsonFile()` are the JSON
  pretty-printer. Quick start: [G19 tutorial](../en/tutorials/g19_serialization.md), demo
  `examples/serialization_screenshot`, screenshots: [original](../images/g19_serialization_original.png),
  [loaded from JSON](../images/g19_serialization_loaded.png).
- **Terrain + LOD (G20).** `scene::TerrainComponent` (needs a GL context for `create()`):
  builds a procedural heightmap + `levels` LOD grids (`terrainLods`, switch distances from
  `LodMesh::defaultDistances` or `customDistances`), `heightAt(x, z)` places objects on the
  terrain. `fillFrame()` emits one draw item with `lod` set — the renderer picks the level per
  frame from the camera distance (`resolveLodMesh`) and reports it in `view.lastLodLevel`;
  `view.lodEnabled = false` forces level 0. Any `MeshEntry::lod` works the same way. Quick
  start: [G20 tutorial](../en/tutorials/g20_terrain_lod.md), demo `examples/terrain_screenshot`,
  screenshots: [near, LOD 0](../images/g20_terrain_near.png), [far, LOD 3](../images/g20_terrain_far.png).
- **Volumetric fog / clouds (G21).** `render::Effect::VolumetricFog` runs the "volumetric" post
  pass after particles and before bloom (hdrP → hdrV → hdrB): each view ray is marched
  through a 3D-noise volume (height falloff × fBm clouds) up to the G-buffer depth (sky:
  `volumetricMaxDist`), accumulating transmittance and Henyey–Greenstein sun scattering +
  ambient; output `hdr * T + inscatter`. Params on the renderer/`EffectParams`:
  `volumetricDensity`, `volumetricCloudiness`, `volumetricHeightFalloff`, `volumetricNoiseScale`,
  `volumetricAnisotropy`, `volumetricMaxDist`, `volumetricSteps`, `volumetricStrength`,
  `volumetricTime` (cloud drift); pure CPU twins in `render/volumetric.hpp` (`volumetricMarch`
  etc.). Quick start: [G21 tutorial](../en/tutorials/g21_volumetric_fog.md), demo
  `examples/volumetric_screenshot`, screenshots: [off](../images/g21_volumetric_off.png),
  [on](../images/g21_volumetric_on.png), [dense](../images/g21_volumetric_dense.png).
- **Wetness / rain (G22).** `render::Effect::Wetness` modulates the PBR inputs in the lighting
  pass: up-facing surfaces get roughness mixed toward 0.06 and a ~35 % darker albedo at full
  wetness; a noise puddle mask over world xz (params `wetnessAmount`, `wetnessPuddle`,
  `wetnessNoiseScale`) deepens depressions. `wetnessAmount` also boosts the G16 SSR strength.
  Pure CPU twins in `render/wetness.hpp`. Quick start: [G22 tutorial](../en/tutorials/g22_wetness.md),
  demo `examples/wetness_screenshot`, screenshots: [dry](../images/g22_wetness_dry.png),
  [wet](../images/g22_wetness_wet.png), [puddles](../images/g22_wetness_puddles.png).
- **Weather system (G38).** `weather::WeatherSystem` (`weather/weather.hpp`, pure CPU, seeded):
  `WeatherType` presets (`clear`/`partly_cloudy`/`overcast`/`rain`/`thunderstorm`) blended by
  `setTarget(type, seconds)` + `update(dt)` (smoothstep transitions, time-of-day sun path via
  `setTimeOfDay`, wetness lag, seeded lightning schedule, optional `setAutoAdvance`).
  Attach a `scene::WeatherComponent`; `Scene::fillFrame()` applies it to `frame.view`
  (sun/ambient/fog/lights) + `frame.effects.params` and exposes `frame.weather` — pass it to
  `DeferredRenderer::render(..., frame.weather)`. Renderer side: `Effect::Sky` (procedural sky
  with wind-scrolled fBm clouds for background pixels; cubemap stays fallback),
  `Effect::Lightning` (sky flash + temporary point light + optional G26 bolt mesh via
  `weather::makeLightningBolt(seed, dir, length)`), G21 volumetric coverage and G22 wetness
  follow the weather automatically, exposure scales with `exposureScale()`. Rain:
  `weather::makeRainEmitter(particleSystem, ws.params())` (G5, spawn ∝ `rainIntensity`).
  Day/night: `setDayOfYear` (seasons), `setMoonPhase`; at night the key directional light is
  the moon (`keyLight()`, shadows continue), `Effect::Sky` draws moon + stars, a static IBL probe
  is dimmed (`environmentLightScale()`), the exposure adapts (`exposureScale()`); switch your own
  lanterns / lit windows with `nightFactor()`. God rays (`EffectParams::godRays = true`), lens
  flare and anamorphic streaks are scaled by the weather (`godRayStrength()`, sun visibility).
  Call `DeferredRenderer::resetTemporalHistory()` after a time-of-day jump or camera cut.
  Rain realism: volumetric clouds (`renderer.volumetricClouds`), rain streaks around the camera
  (`weather::rainVolumeConfig()`), surface-dependent wetness per material ID
  (`renderer.setWetSurface(id, render::WetSurface::sealed() / porous() / vegetation() / ...)`):
  cobbles and asphalt mirror with puddles, soil darkens, grass stays matte.
  The state serializes via G19 (`"weather"` component JSON). CPU sky twins: `render/sky.hpp`.
  Quick start: [G38 weather tutorial](../en/tutorials/g38_weather.md), demo
  `examples/weather_screenshot`, design: [docs/world/weather.md](../world/weather.md),
  screenshots: [rain](../images/g38_weather_rain.png), [storm + flash](../images/g38_weather_storm.png).
- **Tonemapping operators (G23).** `render::TonemapOperator` (ACES default / Reinhard /
  Uncharted2 / linear) selected per frame: `renderer.tonemapOperator` (shader `uOperator` in
  the tonemap pass) or `effects.params.tonemapOperator` (int, serialized by G19). Pure CPU
  twins `tonemapApply()` etc. in `render/tonemap.hpp`. The bloom threshold from G17 is
  adjustable the same way via `bloomThreshold`. Quick start: [G23 tutorial](../en/tutorials/g23_tonemap.md),
  demo `examples/tonemap_screenshot`, screenshots: [ACES](../images/g23_tonemap_aces.png),
  [Reinhard](../images/g23_tonemap_reinhard.png), [Uncharted2](../images/g23_tonemap_uncharted2.png),
  [linear](../images/g23_tonemap_linear.png), [ACES + bloom thr 4](../images/g23_tonemap_bloomthr4.png).
- **Procedural noise (G24).** `procedural::Noise` (`procedural/noise.hpp`, header-only,
  deterministic per seed) provides value/Perlin/Simplex noise in 2D+3D, fBm/ridged/turbulence
  (`Noise::Base` selects the base) and domain warp; `height2()` returns a [0, 1] terrain
  field. Use it to carve `TerrainComponent::heights` (+ `rebuildLod()`), to build volume
  fields for G25 marching cubes, or sky cubemaps. Quick start:
  [G24 tutorial](../en/tutorials/g24_procedural_noise.md), demo `examples/noise_screenshot`,
  screenshots: [wide](../images/g24_noise_wide.png), [ridge + wetness](../images/g24_noise_ridge.png).
- **Marching cubes (G25).** `procedural::sampleField(field, min, max, nx, ny, nz)` samples a
  scalar volume into a `procedural::VolumeGrid`; `procedural::marchingCubes(grid, isolevel,
  color)` extracts the iso-surface as a watertight indexed `fuhgl::render::MeshData` (linear
  edge interpolation + gradient normals, lattice-edge vertex welding);
  `procedural::marchingCubesChunked(...)` splits big volumes into seam-exact chunks.
  Upload with `mesh.setMeshData(md)` and attach via `MeshComponent`. Quick start:
  [G25 tutorial](../en/tutorials/g25_marching_cubes.md), demo `examples/marching_cubes_screenshot`,
  screenshots: [cave terrain](../images/g25_marching_cubes_cave.png),
  [crystal blob](../images/g25_marching_cubes_blob.png).
- **L-systems (G26).** `procedural::LSystem` (`procedural/lsystem.hpp`): set axiom + rules +
  iterations, call `derive()` (string rewriting) and `generate(trunkColor, leafColor)` —
  a 3D turtle (F/f, +−&^\|, [ ] with radius taper, L leaf kites) emits `MeshData`
  (tapered cylinders + leaf-shaped kite quads). Presets: `LSystem::makeTree(variant)`, `makeFern()`,
  `makeBush()`. Upload via `mesh.setMeshData(...)` + `MeshComponent`, place with
  `heightAt()` / instancing. Quick start: [G26 tutorial](../en/tutorials/g26_lsystem.md),
  demo `examples/lsystem_screenshot`, screenshots: [forest](../images/g26_lsystem_forest.png),
  [tree closeup](../images/g26_lsystem_tree.png).
- **Ecophysiological vegetation (G37).** `procedural::VegetationGenerator`
  (`procedural/vegetation.hpp`): fill an `EcoEnvironment` (temperature/humidity — the same
  [0,1] values as the G31 world climate maps — plus windExposure/windDir, standDensity,
  season, seed), then `VegetationGenerator::generate(VegetationParams{eco, scale, sca})`
  returns a `VegetationMesh` with separate `branches`/`leaves` meshes (11 floats/vertex;
  uv.x = age/radius, uv.y = wet-side factor, vertex colors = baked leaf-age/autumn/bark/moss
  tints) plus the `VegetationMaterial` for the shader side (leaf young/old colors, autumn
  ramp, `sss` for `render::Effect::Subsurface` backlighting via `MeshEntry::subsurface`,
  bark-crack noise scale, moss coverage). The plant is grown by the Space Colonization
  Algorithm toward light attractors (open tree → broad crown; dense stand → self-pruned
  lower branches, tall trunk, small top crown), climate rules pick the leaf morphology
  (drip tips when wet, needles when cold, thorns/succulent when dry, wind lean + reduced
  height when exposed), and branch radii follow the Da Vinci pipe model
  (`applyPipeModel`, R² = Σ rᵢ²). G31 landscape trees already use it. Quick start:
  [G37 tutorial](../en/tutorials/g37_vegetation.md), demo `examples/vegetation_showcase`,
  design: [docs/world/vegetation.md](../world/vegetation.md).
- **Wave function collapse (G27).** `procedural::Wfc w(width, height, borderTag)`;
  `addTile(WfcTile{name, weight, {E, S, W, N tags}})`; `solve(seed)` returns per-cell
  `{tile, rot}` placements (row-major, tile < 0 = unsolved after backtracking). Tiles rotate
  in 90 deg steps (`wfcRotatedTags`), adjacency = equal touching tags, the border is a fixed
  tag. Preset `Wfc::makeDungeonTiles()`. Instantiate placements as scene nodes (merge cells
  per tile+rotation into one mesh). Quick start: [G27 tutorial](../en/tutorials/g27_wfc.md),
  demo `examples/wfc_screenshot`, screenshots: [dungeon interior](../images/g27_wfc_dungeon.png),
  [top-down overview](../images/g27_wfc_overview.png).
- **Voronoi diagrams (G28).** `procedural::voronoi2d(n, min, max, seed)` → `Voronoi2D`
  (seed points, convex cell polygons, adjacency edges); `voronoiDistances(v, p, f1, f2)`;
  `procedural::extrudeCells(v, y0, y1, gap, heightJitter, jitterSeed, color, colorJitter)`
  → prism `MeshData` (gap = cracks, heightJitter = crystal shards). Quick start:
  [G28 tutorial](../en/tutorials/g28_voronoi.md), demo `examples/voronoi_screenshot`,
  screenshots: [shattered plaza](../images/g28_voronoi_shattered.png),
  [crystals](../images/g28_voronoi_crystals.png).
- **SDF / 3D fractals (G29).** `procedural::sdf::{sphere, box, roundedBox, plane, cylinder,
  smoothMin, mandelbulb}` (`procedural/sdf.hpp`); `procedural::meshFromSdf(field, min, max,
  resolution, color)` meshes any SDF into `MeshData` via the G25 marching cubes. Quick start:
  [G29 tutorial](../en/tutorials/g29_mandelbulb.md), demo `examples/mandelbulb_screenshot`,
  screenshots: [wide](../images/g29_mandelbulb_wide.png), [closeup](../images/g29_mandelbulb_closeup.png).
- **Procedural creatures (G30).** `procedural::Skeleton` (nodes with position/radius/`BodyPart`,
  `finalize()` -> world-space ellipsoid+capsule prims with broadphase AABBs);
  `procedural::creatureSdf(skel, params, p)` (G29 `smoothMin` join + G24 simplex detail);
  `procedural::meshCreature(skel, params, res)` -> `MeshData` via G25 marching cubes with
  gradient normals, curvature in the vertex color channel (G-buffer multiplies vColor into
  albedo -> creases darken automatically) and cylindrical UVs; `procedural::bakeCreatureMaps`
  bakes albedo + normal maps from object-space 3D noise (seamless). Presets `makeQuadruped()`,
  `makeReptile()`. Quick start: [G30 tutorial](../en/tutorials/g30_creature.md), demo
  `examples/creature_screenshot`, screenshots: [wide](../images/g30_creature_wide.png),
  [closeup](../images/g30_creature_closeup.png).
- **Bloom (G17).** `render::Effect::Bloom` runs a post-graph pass `bloom` after particles and
  before TAA: per-channel bright-pass above `bloomThreshold`, 9-tap golden-angle blur at
  `bloomRadius` texels, added with `bloomStrength` (input `hdrP`, output `hdrB`, so TAA
  stabilizes the halo). Params in `EffectParams`: `bloomThreshold`, `bloomStrength`,
  `bloomRadius`; pure helpers `bloomBrightPass()` / `bloomTaps()` in `render/bloom.hpp`. Quick
  start: [G17 tutorial](../en/tutorials/g17_bloom.md), demo `examples/bloom_screenshot`,
  screenshots: [on](../images/g17_bloom_on.png), [off](../images/g17_bloom_off.png),
  [threshold 4](../images/g17_bloom_thr4.png).
- **Screen-space reflections (G16).** `render::Effect::Ssr` runs a post-graph pass `ssr`
  after lighting: the reflection vector is marched against the G-buffer depth and the hit HDR
  color is added with a fresnel/roughness/edge/distance mask (pure helpers `ssrEdgeFade()` /
  `ssrMask()` in `render/ssr.hpp`). The pass writes `hdrS`, which the water/particles passes
  consume. Params in `EffectParams`: `ssrMaxSteps`, `ssrThickness`, `ssrMaxDist`,
  `ssrStrength`; `renderer.ssrWetnessBoost` adds wetness on top (G22). Quick start:
  [G16 tutorial](../en/tutorials/g16_ssr.md), demo `examples/ssr_screenshot`,
  screenshots: [on](../images/g16_ssr_on.png), [off](../images/g16_ssr_off.png).
- **SSAO (G15).** `render::Effect::Ssao` runs a post-graph pass `ssao` before lighting:
  hemisphere-kernel sampling of the G-buffer (normal + depth, world-space reconstruction,
  per-pixel kernel rotation, linearized-depth compare with range check) into the `ssao`
  resource; the lighting pass multiplies the material AO by the factor on unit 6
  (`renderer.texSsao()` for inspection). Params in `EffectParams`: `ssaoRadius`,
  `ssaoIntensity`, `ssaoBias`, `ssaoSamples`. Pure helpers `render::ssaoKernel()` /
  `ssaoRotation()` / `linearizeDepth()` in `render/ssao.hpp`. Quick start:
  [G15 tutorial](../en/tutorials/g15_ssao.md), demo `examples/ssao_screenshot`,
  screenshots: [on](../images/g15_ssao_on.png), [off](../images/g15_ssao_off.png).
- **GPU skinning (G14).** `anim::GpuSkinner` owns one skinned mesh's GPU side: VAO with the
  bind-pose vertices plus `JOINTS_0`/`WEIGHTS_0` as float4 attributes (locations 5/6) and an
  SSBO with the joint matrix palette (binding 0). On GL >= 4.3 the G3 G-buffer pass draws it
  with a GLSL-430 skinning vertex shader when `render::Effect::GpuSkinning` is enabled;
  below 4.3 / with the effect off the plain mesh is drawn (CPU skinning via
  `anim::skinMeshCpu`, G6). Wire it via `MeshEntry::gpuSkin` (-> `FrameData::skins`,
  parallel to `view.items`) and call `skinner.uploadPalette(skeleton.palette)` per frame
  after `Skeleton::updatePalette()`; pass `&frame.skins` as the last `render(...)` argument.
  glTF assets get skinners automatically in `io::instantiateGltf()` on GL >= 4.3. Quick
  start: [G14 tutorial](../en/tutorials/g14_gpu_skinning.md), demo
  `examples/gpu_skinning_screenshot`, screenshots: [GPU on](../images/g14_gpu_skinning_on.png),
  [CPU fallback](../images/g14_gpu_skinning_off.png).
  hardening, temporal upscaling, bokeh DoF, screenshot diffs in CI, debug HUD.
- **Infrastructure (G11) — partially implemented.** `io::AssetCache`
  (`include/fuhglgraphics/io/asset_cache.hpp`) is the on-disk asset cache keyed by the
  FNV-1a 64 content hash (`open(dir)`, `put(path)`, `get(hash, ext)`); the JSON config for
  render settings is `scene::effectsToJson`/`effectsFromJson`/`setEffectParam` (in
  `scene/serialize.hpp`, also used by `.fasset` and the MCP render tools). The editor
  core is `editor::EditorDocument`; the editor itself is `fuhglgraphics_editor` below.
- **Editor + MCP (G12).** `fuhglgraphics_editor [scene.fasset] [--screenshot out.png --frames N
  --select NODE]` (`tools/editor/`, built with `FUHGLGRAPHICS_BUILD_TOOLS=ON`, Qt-free): menu
  bar, scene tree, inspector, G3-renderer viewport (orbit/pan/zoom, click-picking, gizmo), asset
  browser, MCP console, undo/redo (Ctrl+Z/Y) and Ctrl+S/O/N. The MCP layer `mcp/`
  (`mcp::jsonrpc`, `mcp::tool_catalog`, `mcp::mcp_server`); `fuhglgraphics_mcp_server`
  (`tools/mcp_server/`) serves the catalog on stdio to any MCP client. The catalog tools: `scene_*`
  (list/add/remove/set_trs/add_shape/add_light), `render_list_effects` / `render_set_effect` /
  `render_get_settings` / `render_set_param` / `render_set_params` (deferred-render settings),
  `water_add_to_scene` / `water_get_params` / `water_set_params` (G13), and the procedural
  `procedural_noise` / `procedural_marching_cubes` / `procedural_lsystem` / `procedural_wfc` /
  `procedural_voronoi` / `procedural_sdf` / `procedural_creature` / `procedural_worldgen`
  (G24–G31; `attach:true` adds the generated mesh as a scene node when the host has GL
  resolvers), and the generator catalog `asset_catalog` / `asset_generate` (PA-3a: props and
  dungeon / cave levels from a stored definition). Details: [overview.md](../editor/overview.md), [G12 tutorial](../en/tutorials/g12_asset_creator.md).

## Error handling

Like FuhGLCore: no exceptions for domain errors — fallible APIs return `bool` plus an
info-log string.

## Platforms

Windows (WGL), Linux (X11 + EGL), macOS (Cocoa) — inherited from FuhGLCore. GL 3.3 core
baseline; GL 4.3 gates GPU particles/GPU skinning; macOS caps at GL 4.1.
