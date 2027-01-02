# Changelog

All notable changes to FuhGlGraphics are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); versions follow
[Semantic Versioning](https://semver.org/) (the CMake project version is
`0.1.0` with same-major compatibility).

## [Unreleased]

### Added (base human, forward skinning, glTF morph targets)

- `character::HumanBase` loads one fixed human (vertex order, UVs, skeleton) whose levels of detail are index lists into the
  same vertices; `shapeHuman()` adds body shapes once per figure. The model itself ships with FuhGameEngine.
- `character::buildHumanFigure()` dresses it (hair, clothes, shoes; covered skin is left out), `paintHumanSkin()` and
  `paintHumanEyes()` paint skin and eyes from a few parameters. Model files of the first version must be baked anew.
- `render::SkinnedPart`: `alphaCutoff`, `bump`, `twoSided`.
- `io::encodePng()`: the PNG writer of the examples, now part of the library; `io::base64Encode()`.
- `io::writeJson()` writes the shortest number that reads back the same (`0.3`, not `0.29999999999999999`). Values do not
  change, but files written anew can differ in text.
- `render::SkinnedForwardPass` draws GPU-skinned figures into forward pictures from OpenGL 3.1 on (one light, no shadows yet).
- glTF: morph targets, sparse accessors, `asset.extras`. Primitives with joint indices above 255 are skipped instead of
  being deformed by the wrong bone.

### Changed (GPU skinning below GL 4.3)

- `anim::GpuSkinner` keeps its palette in a uniform buffer (256 joints) instead of a storage buffer, so `Effect::GpuSkinning`
  runs wherever the deferred renderer does, macOS and WebGL 2 included. Own shaders that read the palette from storage
  binding 0 must use the `Palette` uniform block at `anim::kPaletteBinding`.

### Fixed (deferred decal inputs)

- Reuse the WG1 source-copy path on all GL dialects, including resolved MSAA; never sample attached draw textures. Allocate and account for the three source textures only on the first enabled decal draw per renderer allocation, omit decals when copy targets are incomplete, and reconstruct positions with the actual jittered projection. No new decal technique or asset format.

### Added (maps of imported models)

- The G-buffer and voxel passes use `Material::surfaceMap` (occlusion, roughness, metallic), `emissiveMap` and `alphaCutoff`
  (also in the water reflection). Both glTF paths fill them; `io::surfaceMapPixels()` combines the two glTF images on the CPU,
  the sources are no longer uploaded on their own. glTF BLEND stays opaque, shadows ignore the cut-out.
- Models with such images look different than before: until now only their factors counted.

### Added (optional ribbon textures)

- Borrowed RGBA8 textures modulate existing ribbon UVs in Forward and Deferred. Null retains the sampler-free Forward path; color unit zero and caller state are restored, with scene depth on unit one. No geometry or history change.

### Fixed (derived glTF extras)

- Validate trailer lengths, nested counts, strings and array payloads before allocation, reject invalid material/image indices, and preserve the previous decoded extras on failure. The pack format is unchanged.

### Fixed (derived mesh geometry)

- Mesh-pack decoding checks primitive and array counts against the remaining bytes before allocating, rejects invalid indices, and keeps the previous result on failure. Valid geometry and glTF extras trailers are unchanged.

### Fixed (contact shadows without a shadow map)

- The lighting pass got the view matrix only together with a shadow map. With cascades off, contact shadows darkened the picture at random.

### Fixed (shadows that jump into view)

- `scene::ShadowReach`: `Scene::fillFrame()` takes nodes from outside the picture along when their shadow falls into it.

### Fixed (walking figures blurred and shone through)

- TAA knew only the way of the camera. `MeshEntry::moves` (`FrameData::movers`, `DeferredRenderer::setMovers()`) gives figures motion vectors
  of their own way, and `taaMovingBlend` mixes less of the earlier picture into whatever moved or changed its mesh.

### Fixed (loose crumbs around rugged caves)

- `CaveLevelParams::rugged`: pieces that the clefts cut off the outer rock are left out instead of floating beside the cave.

### Added (vast cave halls)

- `CaveLevelParams::greatHalls` and `greatRadius`: up to four halls of 14 to 24 m radius with rock pillars, every other one with a lake of up
  to 12 m radius when `lakes` is on. `rugged` breaks the walls into blocks, ledges and clefts. Defaults keep earlier caves as they were.

### Added (figures bend the grass)

- `VegetationWindSettings::pushes`: up to eight figures (feet, radius) bend grass and bushes aside in `Effect::VegetationWind`, also without
  wind. CPU twin `vegetationPushOffset()`. Trees stand firm.

### Added (dungeon halls, armories, libraries, crypts)

- `DungeonLevelParams::grandRooms` (great sanctuaries and refectories), `decay` (cobwebs, rubble, bones, timber in the new mesh
  `DungeonLevel::decor`) and `crooked` (nothing quite straight). Room roles `refectory`, `armory`, `library`, `crypt`, the last three also in
  `roomMix`. Seven medieval props: `weapon_rack`, `armor_stand`, `shield_trophy`, `training_dummy`, `bookcase`, `sarcophagus`, `statue`.
  All defaults keep earlier levels as they were.

### Fixed (black speckles on roof ridges)

- Half-timbered houses: tops and ends of beams had a texture axis along their normal, so relief had no direction and the normals were noise.
  Outlines drew that as black speckles on ridge tiles.

### Fixed (far buildings keep all sides)

- `world::StreamParams::objectLodError` (0.002 of the switch distance): the far levels of streamed objects and buildings may not move a surface by
  more than about 1.5 pixels. Before, only the triangle count decided, and towers of a few large faces lost whole sides.

### Added (particles as small clouds)

- `particles::EmitterConfig::volume` and `heat`: every billboard is marched as a small lit cloud of noise instead of a flat sprite. One short burst
  makes a fireball that cools to smoke. `ParticleSystem::setCloudLight()` sets the light and the strength of the glow. Works in the deferred and
  in the forward pass, there with fewer steps ([volumetrics](docs/rendering/volumetrics.md)).

### Changed (less to draw)

- `Effect::ShadowCulling` with cascades: each cascade draws only the casters inside its own light view, and instance batches cast with the
  LOD level they are shown with instead of the full mesh. In a town this takes the sun shadow from 15 to 50 million triangles per frame to
  about 2 million. New `shadowMinTexels`, `shadowLodBias`, `setItemPlaces()` and the counter `shadowItems`.
- Items outside the view are left out of the G-buffer (`cullItems`, on by default).
- Lamp shadows use the LOD level of a batch as well and draw only the members of a crowd within reach.
- Needs FuhGLCore with `CascadeShadowMap::SceneFor`.

### Added (crowds)

- `scene::ItemBatcher` merges equal draw items of a frame into instanced calls after `Scene::fillFrame()`: figures that share the meshes of
  their animation frames, rows of props. Nodes, culling and LOD stay as they are, the picture is the same. In a crowd of 400 figures it
  removes about three quarters of the draw calls. See [GPU culling](docs/rendering/gpu-culling.md#crowds-sceneitembatcher).

### Fixed (macOS and other drivers with 16 samplers)

- The lighting pass declared 31 samplers, more than macOS allows (16), so `DeferredRenderer::create()` failed there.
  Drivers with fewer than 31 now get a variant with `FEW_SAMPLERS`: the three cluster tables share one texture, SSAO
  and HBAO share a unit; light probes, voxel GI, VSM shadows and the single point-light cube are off. All other drivers
  keep the full shader. `FUHGLGRAPHICS_MAX_SAMPLERS=16` tests the variant anywhere.
- `volumetric.frag`: its `noise3` clashed with the GLSL built-in of that name on macOS.
- A program with more samplers than allowed is reported with its name and count.

### Added (readable figures)

- Comic look: `comicFigureFirst/Last`, `comicFigureInk`, `comicFigureLift`, `comicFigureRim`. Items with these material
  IDs keep less ink and get a rim along their silhouette; small figures used to be painted almost black. Off by default.
- `DetailMaterial::Glow` with `DeferredRenderer::detailGlow`; `detailAtlasMaterialLast` allows a range of atlas IDs.

### Added (relief instead of triangles)

- `procedural/detail_materials.hpp`: `makeDetailAtlas()` (planks, timber, bark, thatch, hay, rock, iron, cloth, skin,
  leaves, soil, masonry) and `projectDetail()`, which gives models with vertex colours parallax and normal maps by
  colour. One draw call per model: `DeferredRenderer::detailAtlasMaterialId`.
- `makeTrackTextures()`, `makeCropRowTextures()`, `makeTurfTextures()`, `makeBeamTextures()`: dirt tracks, field rows,
  meadow and beams with relief.
- `WorldGenParams::flatBeams` / `HalfTimberedParams::flatBeams`: beams of half-timbered houses as single faces, about
  half the triangles. Off by default.

### Added (shadows of several lamps)

- `DeferredRenderer::enableLampShadows(lamps, mapSize)`: the point lights nearest to `lampShadowFocus` cast
  shadows, up to 8 at once. Only `lampShadowUpdates` of them are drawn again per frame. Off by default.
- `InstanceBatch::selectShadowCastersNear()`: only the instances within reach of a lamp are drawn.

### Changed (medieval houses)

- `medievalPlots()` cuts wide outlines more often, so no single house gets a roof as high as a church.

### Changed (license)

- License changed from the FuhGlGraphics Source-Available License v1.0 to PolyForm Noncommercial 1.0.0: free for private, educational and other
  noncommercial use, paid license for commercial use. Earlier revisions keep their license. See
  [LICENSING.md](LICENSING.md).

### Fixed (rivers over bridge decks)

- `applyGeoWater()`: a river sinks towards every OSM bridge until it runs at least 0.9 m below the deck.
- `generateWorld()` hands the roads to `applyGeoWater()`: the rules for roads beside rivers had no effect there.

### Added (medieval towns from OSM outlines)

- `procedural/half_timbered.hpp`: `medievalPlots()` and `buildHalfTimberedHouse()`, crooked half-timbered
  houses with real beams. Geo worlds with `Era::Medieval` use them for all OSM buildings, churches become
  `makeChurch()`. Modern and generated worlds stay unchanged.
- Comic look: `DeferredRenderer::comicInkFade` (inner lines fade with distance, so half-timbered walls do
  not turn black) and `comicKeepHue` (steps without colour shift). Both off by default.
- `StreetSurface::Fieldstones`: pale medieval paving. Paved streets of medieval worlds get wandering edges.

### Changed (geo import: roads beside rivers)

- `applyGeoWater()` keeps the ground under roads that run beside a river or up to a bridge. The
  carved bank no longer pulls them down, so bridge decks meet the road at its own height.
- Bridges of given (OSM) roads: ground that bulges through a sloped deck is dug away (`blendShoreTerrain()`).

### Added (comic look: rim light)

- `DeferredRenderer::comicRimColor` / `comicRimWidth` (default off): light along silhouettes that
  face the sun, in screen space.

### Added (comic look on vegetation)

- `DeferredRenderer::comicPlantInk` (default 1 = unchanged): less ink on and around thin materials
  (subsurface > 0), so grass and leaves keep their colour under `Effect::ComicLook`.

### Added (cave water: generator version 5)

- `CaveLevelParams`: `streamCount` (0..4; `river = true` means at least one), `lakes` (0..1), `lakeSize` (.5..2), `flooded` (0..1, mine
  galleries with a flooded stretch) and `bridges` (0..1). All default to off, so earlier caves stay the same;
  `kCaveLevelGeneratorVersion` is 5, so the hashes change.
- Several streams, each with its own run of chambers (sockets `spring_<n>`, `river_mouth_<n>` for the extra ones); lakes with a
  shallow shore (`CavePuddle::lake`); flooded gallery stretches (`CaveLevel::floods`, water strip, lowered floor); footbridges,
  jetties and boardwalks (`CaveLevel::bridges`, `timber` mesh).
- Catalog: `level.cave` gains the five water parameters. Preview: `cave_level_screenshot --streams`, `--lakes`, `--lake-size`,
  `--flooded`, `--bridges`.

### Added (cave mines: generator version 4)

- `CaveLevelParams`: `mineShare` (share of the tunnels that become mine galleries, 0..1), `timberSpacing` (1.5..4 m, default 2.4),
  `rails` (default true), `carts`, `mineStorage`, `collapse` (each 0..1; defaults 0.3, 0.3, 0.15, only used with `mineShare`).
  `mineShare = 0` (the default) keeps the earlier caves; `kCaveLevelGeneratorVersion` is 4, so the hashes change.
- Galleries have a flat floor and a box cross section, wooden support frames with flickering lamps, rails with sleepers, mine carts
  with ore, storage niches with props and cave-ins (rubble and fallen beams beside the walkway). Data: `CaveTunnel::mine`,
  `CaveLevel::rails`, `frames`, `carts`, `niches`, `collapses`.
- `CaveLevel` gets two meshes, `timber` and `iron` (ten meshes and ten `materials` now); `generated_asset` and the MCP asset tools
  carry them.
- Catalog: `level.cave` gains the six mine parameters. Preview: `cave_level_screenshot --mode mine` and the flags `--mines`,
  `--timber`, `--no-rails`, `--carts`, `--storage`, `--collapse`.

### Added (cave atmosphere: generator version 3)

- `CaveLevelParams`: `atmosphere` (master dial, 0..1), `lightShafts`, `dust`, `caustics`, `detail` (each 0..1, default 0).
  `atmosphere` only raises the single settings (and drips, fog), never lowers them. All zeros keep the earlier caves;
  `kCaveLevelGeneratorVersion` is 3, so the hashes change.
- `lightShafts`: with a closed ceiling (`cutawayHeight = 0`) that share of the chambers gets a round skylight hole through the rock
  (`CaveLevel::shafts`, plus a cool daylight light at the beam foot). Open (cut-away) caves get none.
- `dust`: dust clouds in the beams and in halls, glowing spores in fungal chambers (`CaveLevel::dust`). `caustics`: patches of
  moving light on the rock around pools and along the stream (`CaveLevel::caustics`, position and normal on the wall).
- `detail`: extra dripstone columns and scree heaps against the walls.
- `world::caveAtmosphere()` (`world/cave_atmosphere.hpp`, no GL): turns drips, fog banks, dust, spores and light shafts into
  `EmitterConfig`s (falling drops, splashes, fog sprites, motes, beam haze) plus a fog / volumetric look. Caps and switches in
  `CaveAtmosphereOptions`.
- Catalog: `level.cave` gains `atmosphere`, `lightShafts`, `dust`, `caustics`, `detail`. Preview flags `--atmosphere`, `--shafts`,
  `--dust`, `--caustics`, `--detail` in `cave_level_screenshot`.

### Added (dungeon levels v2: chapels, prisons and kitchens)

- `DungeonLevelParams::roomMix` (`chapel`, `prison`, `kitchen`, each 0..1) and `maxPerType` (1..16, default 2) turn a share of the
  ordinary rooms into the new roles `DungeonRoomType::Chapel`, `Prison` and `Kitchen`. Chapels prefer large rooms, prisons deep dead
  ends, kitchens rooms next to a hall. All zeros (the default) keep the earlier levels; `kDungeonLevelGeneratorVersion` is 2, so
  the hashes change. The roles are also valid `roomTypes` overrides and catalog parameters (`mixChapel`, `mixPrison`,
  `mixKitchen`, `maxPerType` in `level.dungeon`).
- Furnishing: chapel (altar with candles, pews facing it, lectern, pricket stands), prison (cell block with bar panels and a
  doorway, bunks, wall shackles, guard table; doors into prisons are always placed), kitchen (hearth with cauldron, work table,
  chopping block, shelves, barrels). Antique and modern levels use the same layouts with their own props.
- Medieval props: `altar`, `cell_grille`, `hearth` (lighting), `chopping_block` and `shackles` appended (`kMedievalPropKindCount`
  is 35; existing kinds and the prop generator version are unchanged).

### Added (editor: House tab)

- World tab > **House**: build a single walkable house and put doors, windows and furniture into its slots one by one
  or all at once (`WorldPanels::houseBuild/houseFit/houseFitAll`). Covered by `editor_smoke`, described in
  `docs/editor/world-generation.md`.

### Changed (stairs in landmarks, world version 5)

- Manor, school and palace (modern castle) have hollow upper storeys with zig-zag stairs (stairwell openings with
  head room); temple front stair and basilica porch steps are climbable; the manor cornice is a ring instead of a
  closed block. `kWorldVersion = 5` (worlds with such landmarks change; golden hashes unchanged). The landmark
  walkability test is now 3D (standing heights, steps, head room) and also reaches every upper floor and step.

### Added (single houses: procedural_house + house_fit)

- MCP / console tools `procedural_house` (one walkable house, slot list, switches `fitDoors` / `fitWindows` / `furnish`)
  and `house_fit` (puts one door, window or piece of furniture into a slot of an attached house, `kind` swaps the
  furniture piece). Test in `tests/test_mcp.cpp`, section in `docs/world/buildings.md`.

### Changed (walkable landmarks, world version 4)

- Church, temple, manor, school, market hall, basilica, shopping hall, palace and castle are hollow on the ground floor with an
  open doorway (`LandmarkMesh::interior`, `PlacedMesh::interiorMesh`); upper storeys stay solid. `kWorldVersion = 4`
  (medieval / antique worlds changed; the modern golden hashes did not). Test: `testLandmarksWalkable`.

### Changed (skeleton and body build across ages)

- Pelvis is one closed bone ring: sacrum wedge, iliac crest from the posterior spine to the ASIS, ilium wing fan down to the hip socket, pubis meeting at the symphysis, ischium with sitting-bone tuberosity (before: a loose iliac disc and two floating bars).
- Scapulae are smaller plates close to the back ribs, with a medial border bar, instead of large discs beside the chest.
- Children store fat evenly: waist and belly weights shrink while arm, thigh, knee and forearm fat weights grow with age 3 -> 14. Stocky toddlers and children no longer get an adult-style belt at the waist and hips on thin legs.
- Automatic breast size depends more strongly on body fat (slim adult women get smaller breasts).
- Docs references `g32_lineup_faces/humans/skinned/walk/wounds/zombies` re-rendered for the new body shapes.
- `character_screenshot <prefix> agebuilds`: ages 2 / 8 / 15 / 30 / 70 for one build (`FUHGL_BUILD` = 0 slim, 1 average, 2 stocky), man and woman.

### Added (face shape)

- `HumanTraits::face` (`HumanFace`): 16 sliders from -1 to +1 (0 = unchanged): `width`, `length`, `jaw`, `chin`, `chinWidth`, `cheekbones`, `eyeSize`, `eyeSpacing`, `eyeOpening`, `browHeight`, `noseLength`, `noseWidth`, `noseBridge`, `lipFullness`, `mouthWidth`, `earSize`. `HumanTraits::faceVariation` (default 1.5, 0 .. 3) scales the seeded individual variation that is added to the sliders (0 = every seed gets the same average face plus the sliders). Children get a weaker spread. The skull bones (cheek arch, mandible) follow width, length and jaw.
- MCP tool `procedural_creature` (human): args `faceWidth`, `faceLength`, `faceJaw`, `faceChin`, `faceChinWidth`, `faceCheekbones`, `eyeSize`, `eyeSpacing`, `eyeOpening`, `browHeight`, `noseLength`, `noseWidth`, `noseBridge`, `lipFullness`, `mouthWidth`, `earSize`, `faceVariation`.
- `character_screenshot <prefix> faceset`: six faces side by side (`FUHGL_FACES_SET=1` six seeds, `=2` one slider from -1 to +1 via `FUHGL_FACES_SLIDER=0..15`).
- Note: the seeded face variation is wider now, so generated people look more different from each other than before.

### Added (hair traits)

- `HumanTraits` / `HumanBlueprint`: `hairLength` (metres, < 0 automatic; short 0.01 .. 0.14, long 0.08 .. 0.7: long style at ~0.12 is a bob) and `hairCurl` (< 0 seeded, 0 straight .. 0.35 waves .. 1 tight ringlets). MCP tool `procedural_creature` (human): new args `hairStyle` (auto|bald|short|long), `hairLength`, `hairCurl`.
- `character_screenshot <prefix> hairfast`: hair design loop (front, side, back; `FUHGL_HAIR_SET=1` automatic cuts, `=2` length/curl overrides; `FUHGL_HAIR_CUTS`, `FUHGL_HAIR_VIEWS` masks).

### Changed (hair)

- Long hair closes over the nape (the two halves used to part into a gap at the back), has layers (shorter around the face, longer at the centre back), root lift for volume, and lock-wide waves instead of per-strand frizz.
- Short hair: three seeded cuts (swept back, side part with a fringe that hugs the forehead, textured top); a dense short undercoat on the whole scalp so the dark scalp layer no longer shows through as dots; ringlets (curl > 0.35) are coherent per lock; wider ribbons in the baked LODs.

### Added (human body traits)

- `HumanTraits` / `HumanBlueprint`: `dimorphism` (0 androgynous .. 1 measurement sheets .. 1.5 pronounced), `frame` (0 slight .. 1 broad skeleton), `fatDistribution` (-1 central "apple" .. 1 peripheral "pear"), `breastSize` (< 0 automatic, 0..1 override for any sex). They act on joints, bones, muscles and skin in that order (shoulder/hip/waist widths, limb and neck thickness, hands, feet, jaw, brow ridge, nose, breasts, fat pads).
- MCP tool `procedural_creature` (human): new args `muscle`, `heightScale`, `dimorphism`, `frame`, `fatDistribution`, `breastSize`.
- `character_screenshot <prefix> builds`: body build variants side by side (`FUHGL_BUILDS_SET=1`: dimorphism, apple/pear; `=2`: frame, muscle, breast size).

### Changed (sex differences, muscle)

- Default `dimorphism` is 1.25: women and men are told apart more clearly (hips/shoulders, jaw, brow ridge, limbs). Crowd and spawned humans look slightly different because of it; `dimorphism = 1` gives the old measurement-sheet figure.
- `muscle` now shows in the silhouette (limb, chest, neck and shoulder thickness).

### Changed (human faces and individual proportions)

- Chin: the pogonion now sits in the plane of the lower lip (it was ~0.075 head heights behind it: a receding, beak-like profile). The projection is seeded (+-0.03 head heights), women slightly less pronounced; the mandible line follows. Lips stand 0.012 head heights further out of the face and are 15 % fuller (they sank into it).
- Brows and brow ridge are narrower (a flat shelf ran across both eyes).
- Individual spread of the proportions around the sheet averages, seeded: head size +-3.5 %, leg length +-3 % (was 1.5 %), neck length +-15 %, arm length +-3 %, hand size +-4 %. The sheet figure stays the mean, so one seed's body still follows the measurement sheet.
- `character_screenshot <prefix> facefast`: quick face design loop (one LOD, no morph targets, no hair, about 40 s per sex; `FUHGL_FACE_SEX=m|f`, `FUHGL_FACE_AGE`, `FUHGL_FACE_DIST`).

### Changed (walkable houses, furniture slots, world version 3)

- Reference images `g31_house_facade`, `g31_house_timber`, `g31_houses` and `g31_worldgen_village` re-rendered for the new houses (interiors, gambrel roofs, open annexes).
- Every house is walkable down to a 1.9 m cabin (was 2.6 m); houses with two or more bedrooms get a bathroom (before, baths and storage rooms practically never appeared).
- Furniture is built from crisp boxes instead of low-resolution CSG (tables, tubs and shelves came out empty, wardrobes sank into the floor) and is only placed where it fits its room without overlaps. New pieces: sofa, bedside table, toilet; the tub lies along the wall.
- Slots for fitting out later: `Floorplan::furniture` (`FurnitureSlot`), `Params::fitDoors` / `fitWindows` / `furnish`, `HouseGenerator::buildDoor` / `buildWindow` / `buildFurniture` / `furnitureHalfExtents`. Defaults reproduce the previous houses apart from the furniture changes above.
- New roof shape `RoofType::Gambrel` (barn-style double-pitch roof) for town houses of normal climate and some wealth.
- The side annex and the garage are hollow and open at the front (a walkable shed / garage with a lintel and a rolled-up roller door) instead of solid blocks.
- `kWorldVersion` is now **3** (houses of existing worlds differ). The golden hash is re-pinned (quantized `67c2df33e1228ea7`, exact `eb14d8665723207d`) and the bench hash in `ci.yml` / `raspberry-pi-5.yml` is now `f3a92e86cd592e02`.

### Fixed (houses in editor and MCP worlds had no roofs)

- `procedural_worldgen` with `attach` only placed the wall mesh of each house, so roofs, windows, doors, details and the interior were missing (houses looked like white boxes). Every house is now one node (`house_N`, `cityhouse_N`) with the children `walls`, `roof`, `details`, `glass`, `interior`, `doors`. Civic landmarks (`landmark_N`) and city walls are attached as well. The editor has no texture sets, so the mean facade / roof colour (`facadeAverageColor`, `roofAverageColor` in `building_materials.hpp`) is baked into the vertex colours.

### Changed (era ground colours)

- `GeneratedWorld::era` echoes `WorldGenParams::era`; `terrainAlbedoAt` tints the grass by it: medieval worlds get warm farmland green, antique worlds a dry Mediterranean ochre/olive. Colour only, the world hash and `kWorldVersion` are unchanged.

### Changed (natural ground in the editor and MCP worlds)

- Worlds attached through `procedural_worldgen` (editor, MCP) were coloured with the raw splatmap weights (pink, green and blue ground) and had flat up-pointing normals. The terrain mesh now gets per-vertex normals from the height gradient and a natural ground colour from the new `procedural/terrain_palette.hpp` (`terrainAlbedoAt`: Whittaker-blended grass colour, rock strata, sand, snow, dark mud ponds). Slopes are lit as slopes, mountains get snow caps.

### Changed (bridge decks follow both shores, world version 2)

- A bridge deck is no longer flat at the higher shore: it rises linearly from anchor A to anchor B, so it meets the road at both heads. A very uneven pair of shores is capped at the new `BridgeParams::maxDeckGrade` (0.12, in the world JSON); the lower end is lifted and the hillside is filled up to its own deck end (`blendShoreTerrain`). `BridgeSpan` gained `deckA`, `deckB`, `sloped`; `deckY` stays the higher end.
- `kWorldVersion` is now **2**: worlds with bridges differ from version 1 (the golden hash world has none and is unchanged).
- Editor screenshot flags `--focus bridge|road` (aim at the first bridge / road of the world named `world`) and `--orbit dist,yawDeg,pitchDeg`.
- The pinned bench hash in `ci.yml` and `raspberry-pi-5.yml` is now `31aacffd3632ca8c` (the seed-42 world has bridges, whose decks changed on purpose).

### Added (live simulation in the editor)

- **World > Simulation** tab: **Start** (on the newest generated world), **Play** / **Pause**, **Step**, **Lightning**, **Stop**, a **Speed** (0.1 to 200 x real time) and a switch for letting the weather drive rain, wind and sun. The ground of generated worlds shows drought and burn scars live (field atlas + `MeshEntry::simTint`); the numbers update in the panel. *New scene* / *Open* end the live view by themselves.
- The editor now hands `FrameData::simTint` to the renderer (it was dropped before, so the ground never sampled the atlas).
- Screenshot flags `--world-tab N` and `--sim-seconds S`.

### Added (textures in the editor)

- Inspector **Material**: rows **Texture file** and **Normal map file**; Assets tab buttons **As texture**, **As normal map**, **No texture**; dropping a `.png` / `.jpg` textures the selected mesh. Each is one undo step.
- New command `SetTextureCommand` (replay record `setTexture`, data-only without GL) and MCP tool **`scene_set_texture`** (`slot` albedo|normal, `path` or `none`); the catalog has 57 tools. `scene_inspect` lists the texture paths.
- Texture file paths are now saved in the scene (`albedoTexture`, `normalMap`) and loaded again on *Open* (`sceneFromJson` takes an optional `TextureResolver`). Imported glTF materials keep their own textures and refuse the tool.

### Added (simulation and weather in the shipped MCP hosts)

- `fuhglgraphics_mcp_server` binds a weather system and a world simulation (as plain data); the editor document binds its own simulation (reset by *New* / *Open*). The grid starts empty: new tool **`sim_init`** builds it on a published world (`world`) or on a freshly generated one (`seed`, `mode` landscape|world, `worldSize`). The other `sim_*` tools answer `simulation not started: call sim_init first` until then; `sim_load` works on an empty simulation.
- New tool **`weather_advance`** (run the weather for 0..86400 s) and `sim_step` option `advanceWeather` (the weather runs alongside), because a host without a renderer has nobody who ticks the weather. `weather_*` without a Weather node in the editor now says how to get one. The catalog has 56 tools.

### Added (effect looks / presets)

- `scene/looks.hpp`: nine named looks (Clean, Cinematic, Comic, Dreamy, Rainy day, Foggy morning, Golden hour, Horror night, Retro) as a table of effect switches and parameter values. `applyLook` first resets everything any look can touch, then sets the look's values, so looks never pile up; other effects stay untouched.
- `command::ApplyLookCommand` (one undo step, replay record `applyLook`). MCP tools `scene_apply_look` and `render_list_looks` (the catalog now has 54 tools). Editor: **Look (preset)** row at the top of the Effects tab.

### Added (Effects tab in the editor)

- New **Effects** tab (index 8, `Add > Effects...`): switches for the renderer effects of the root effect stack, grouped (Look, Light and shadows, Air and weather, World and surfaces, Quality and speed) with the main parameters under each effect. Every edit is one undo step through `SetEffectEnabledCommand` / `SetEffectParamCommand` (the commands of `scene_set_effect` / `scene_set_effect_param`); the rows follow undo, redo and console changes; effects the GL version cannot run are not listed. New `tools/editor/effects_panel.*`.

### Added (material rows in the editor Inspector)

- Inspector: new **Material** section for mesh nodes (Preset, Color, Metallic, Roughness, Ambient occlusion, Emissive, mesh entry picker). Every edit is one `SetMaterialCommand` (the command of `scene_set_material`), one undo step; presets: Wood, Stone, Plastic (red), Iron, Gold, Rubber, Glow. `EditorApp::actionSetMaterial` / `actionMaterialPreset`.

### Added (`.fgasset` files in the editor)

- Assets tab: `.fgasset` definition files are listed, get a thumbnail, and a double-click or a drop adds the generated asset as one group node under the root (one undo step, named after the file). A broken file is refused with the catalog's message. New `tools/editor/generated_asset_file.*` (shared by the editor and the thumbnailer).

### Added (per-room role overrides in the dungeon definition, roadmap increment PA-3b)

- `level.dungeon` accepts `roomTypes`: `[{"room": 3, "type": "vault"}, ...]` (new parameter type `AssetParamSpec::Type::RoomRoles`, MCP type `room_roles`). Validated per entry, stored sorted by room; an empty list is not part of the instance key, so existing keys stay valid. Catalog tab row `3:vault, 5:workshop`.

### Added (live preview in the editor Catalog tab)

- The Catalog tab draws the current definition in the viewport (private scene, not in the document, no undo step), regenerated 0.2 s after the last change; *Live preview* checkbox. Removed by *Create* or by leaving the tab; invalid definitions show nothing.

### Added (editor Catalog tab, roadmap increment PA-3b)

- Editor: new **Catalog** tab (`tools/editor/catalog_panel.*`) — generator, kind, seed and all parameters of the asset catalog as rows (built from `assetGenerators()`), *Create* / *New seed* / *Defaults* / *Save .fgasset*; menu *Add > Asset from catalog...*. Invalid values are shown, never clamped.
- `command::AttachSubtreeCommand` (`attachSubtree`): attaches a finished node subtree under a parent, one undo step.
- `asset_generate` with `attach: true` now builds **one group node** (`name`, children `mesh` / `floors`, `walls`, ...) and attaches it as one undoable command; answer fields `node`, `undoable`. **Changed:** the node names of attached dungeons/caves are no longer `<name>_walls` but `<name>/walls`.

### Changed (waterfall lip foam)

- `flow_water.frag`: foam patches use a domain-warped field with a rotated second octave (`foamField`), so the foam at a waterfall's brink is round and flowing instead of axis-aligned blocks.

### Added (generated assets in the asset pipeline, roadmap increment PA-3b)

- New module `content` (`content/generated_asset.hpp`): a `.fgasset` file (asset definition of the generator catalog) is imported by `registerGeneratedAssetImporter()` into the AssetDatabase cache as a binary glTF; `buildGeneratedAssetGlb()` makes the same bytes without a project, `readGeneratedAssetInfo()` reads typeId, instanceKey, contentHash and the complete definition back from `asset.extras.fuhglgraphics`. The importer version contains every generator version, so a generator change re-imports exactly the generated assets.
- `AssetType::Generated` (`.fgasset`). `io::exportSceneGlbBytes()` (GLB in memory, optional `asset.extras`); `exportSceneGlb` uses it.
- Layering baseline: new leaf module `content` (4 edges: assets, io, procedural, scene); 71 module edges.
- Tests: `tests/test_generated_asset.cpp`.

### Added (MCP: generator catalog tools)

- `asset_catalog`: the generator catalog as JSON (id, version, output type, kinds, typed parameters with range, default, enum values and documentation); `generator` returns one.
- `asset_generate`: one asset from a definition `{generator, kind, seed, params}`; strict validation with the catalog's messages, result with `typeId`, `instanceKey`, `contentHash`, the complete `definition`, `stale` and statistics; `attach:true` adds the geometry as nodes (props: one LOD 0 mesh; dungeon and cave: one node per part). Tests: `tests/test_mcp.cpp` (`testCatalogTools`).

### Added (generator catalog, roadmap increment PA-3a: levels)

- `asset_catalog.hpp`: `level.dungeon` and `level.cave` join the catalog (single kind `level`; every `DungeonLevelParams` / `CaveLevelParams` field except the dungeon room-type overrides as a typed parameter with the generator's range). New `AssetOutput` and `generateAsset` overloads for `DungeonLevel&` and `CaveLevel&`; the cross-parameter rules of the generators (room count versus grid, portal versus wall height, corridor versus interior, radii, spacing, cutaway) are checked with their messages. Tests extended.

### Changed (lightning and waterfall look)

- `weather::makeLightningBolt`: no longer an L-system tree (a tangle of thick tubes) but a jagged main channel made by midpoint displacement with thin forks that taper to a point (and sub-forks); white-hot channel, bluish forks. Same signature, deterministic per seed.
- Waterfall curtains (`flow_water.frag`): glassy and see-through at the lip, increasingly aerated further down, three bands of streaks with a wandering lateral coordinate, torn gaps that show the rock behind, frayed side edges. The sideways position is stored in the curtain normal's length (`|n| = 1 + edge`); `water::FlowVertex::edge` decodes it and `flowVertex()` returns a unit normal.
- Lightning glare (`bloom.frag`, `uGlare`): while a strike is active the bloom pass adds a wide blue-white halo around very hot pixels (the emissive bolt), scaled by `WeatherSystem::lightningFlash()`; needs `Effect::Bloom` + `Effect::Lightning`.
- Rapids / plunge-pool foam is patchy (contrast-boosted foam cells, softer threshold) instead of a white blanket.

### Added (generator catalog, roadmap increment PA-3a, first slice)

- `procedural/asset_catalog.hpp`: the catalog of the content generators — `assetGenerators()` / `findAssetGenerator()` with kinds, generator version and typed parameters (key, type, range, default, enum values, doc) — and `AssetDefinition` (generator + kind + seed + parameters). First slice: `prop.medieval`, `prop.antique`, `prop.modern` (30 kinds each).
- Stable identity: `assetTypeId` (`prop.medieval:chest`) and `assetInstanceKey` (`prop.medieval:chest@v1#<16 hex>`: type + generator version + hash of seed and the resolved parameters, so omitted and explicit defaults share it).
- Validation without clamping (`validateAssetDefinition`; errors name the key: `params.scale: 9 is above the maximum 4`), `resolveAssetParams`, `assetDefinitionStale`, `generateAsset` (same `contentHash` as calling the generator directly).
- Strict JSON definition (`assetDefinitionToJson/FromJson/ToString/FromString`; file layout `fuhglgraphics.asset`, `formatVersion` 1; the written file is complete).
- Tests: `tests/test_asset_catalog.cpp` (all 90 kinds round-trip and match the generators). Docs: [asset catalog](docs/world/asset-catalog.md), content-track plan, feature index, roadmap.

### Added (MCP: `procedural_worldgen` with saved params)

- `procedural_worldgen` takes `params` — the saved-world format of `worldgen_json.hpp` (the whole file or just its `params` object) — instead of the individual arguments; mixing the two is an error that names the argument, a bad file an error that names the key (`params.wrldSize: unknown parameter`). `attach`, `name`, `parent` and the human/creature arguments still apply next to it. A file saved by an older world version loads with a `warning` in the result.
- The result always carries `worldVersion`; `returnParams: true` adds the effective params in the saved-world format, so a client can store a world and send it back.
- `mode` is no longer a required argument of the tool schema (it defaults to `landscape`, as the handler always did; with `params` it comes from the file).
- Tests: `tests/test_mcp.cpp` (round trip via `returnParams` → `params` gives the same `worldHash`, bare and partial params, mixing, bad files). Docs: console cookbook, G31 tutorial (en/de), Procedural worlds.

### Fixed (browser screenshot capture)

- WebGL example smoke tests opt into `capture=1`: after 25 real rendered frames the page drains the GL work once and stops issuing rendering commands without destroying its visible canvas or context. Ordinary demos keep animating. The screenshot has a bounded 120-second timeout, retains the canvas/GL checks, verifies the capture frame before and after the image, and reports the scene being captured.

### Added (WG2a: the native effect tests in the browser)

- `tests/web_gl_smoke`: every `gl_smoke_*` test (except `gl_smoke_pi5`) is built as a browser page with Emscripten (`FUHGLGRAPHICS_BUILD_WEB_TESTS`, target `fuhglgraphics_web_gl_smoke`). `tests/web/gl-smoke-suite.mjs` runs them in Chromium, compares each exit code with `tests/web/gl-smoke-expected.json` and fails on WebGL console errors; `web.yml` runs it. Result: 48 pass, 4 skip (GL 4.3 compute).
- `tests/gl_smoke_support.hpp`: `glAtLeast33()`, `isGles()` and `readTexture()` (glGetTexImage on desktop GL, framebuffer readback on GLES/WebGL) so the same test sources run natively and in the browser.
- `include/fuhglgraphics/threading.hpp`: `threadsAvailable()`, `hardwareThreads()`, `usableThreads()`.

### Fixed (WG2a, all platforms)

- `DeferredRenderer`: MSAA is turned off on GLES / WebGL 2 (no multisampled textures) with a message instead of failing with GL errors.
- `GpuProfiler`: GPU timing is off on GLES / WebGL 2 (Chrome offers `EXT_disjoint_timer_query_webgl2` but reports 0 timestamp bits, so every GPU time read 0 ms) and on desktop drivers that report 0 bits for `GL_TIMESTAMP`; CPU timing and counters are unchanged.
- Without threads (browser build without pthreads) asset loading (`AssetDatabase::loadAsync`), world streaming (synchronous chunk mode, prototype LODs built on first use) and the thread pools of worldgen, marching cubes, creature texturing and character baking run on the calling thread instead of aborting.
- Tests: `gl_smoke_scene` binds its normal map before uploading it; `gl_smoke_clusters` checks the 64-light UBO limit against the first 64 lights directly instead of a tonemapped brightness ratio.

### Added (world version + `WorldGenParams` JSON)

- `procedural::kWorldVersion` (`worldgen.hpp`, currently 1): the version of the world-generation result, pinned next to the golden hash in `test_worldgen_determinism` — re-pinning the hash means bumping it in the same change.
- `procedural/worldgen_json.hpp`: `worldGenParamsToJson` / `worldGenParamsFromJson` and the text forms `worldGenParamsToString` / `worldGenParamsFromString`. The file (`{"format": "fuhglgraphics.worldgen", "worldVersion": 1, "params": {...}}`) holds every value member incl. the nested `roads` / `bridges`, `clutterParams` and `wind`; the round trip is bit-exact (the loaded params give the same `worldHash`). Loading is strict (unknown key, wrong type, fraction in an integer member, unknown enum name → error naming the key, `out` untouched), members that are absent keep the value of `out` (a partial file overrides a preset), a newer `worldVersion` is rejected. Runtime-only members (`progress`, `cancel`, `stageHooks`, `importedTerrain`, `geoFeatures`) are not saved. One field list per struct serves both directions.
- Tests: `tests/test_worldgen_json.cpp` (layout, defaults and unusual params round trip, golden hash after a round trip, partial files, strictness, versions).
- Docs: [Procedural worlds](docs/concepts/procedural-worlds.md#saving-a-world); roadmap phase 3 and the improvement report no longer list the two items as open.

### Added (WG1b: reference scenes in the browser)

- `examples/web_scenes`: terrain (G20 LOD terrain, 600 CPU-culled rock instances), dungeon (`generateDungeonLevel`, period props, clustered lights), a generated human walking with CPU skinning every frame, and a medieval prop lineup, rendered by the G3 renderer in WebGL 2; `?scene=` selects one, `&gbuffer=4` forces the WG1a fallback.
- `tests/web/scenes-smoke.mjs`: all four scenes on both G-buffer paths; page checks (luminance, G-buffer coverage, scene checks) plus a canvas luminance check of the screenshot. Run by `web.yml`.

### Added (WG1a: WebGL 2 baseline for the G-buffer)

- `DeferredRenderer`: G-buffer fallback for devices with fewer than six draw buffers / colour attachments (WebGL 2 guarantees four): two geometry passes (albedo/normal/pbr/emissive, then motion/material ID into a second framebuffer; MSAA off). Same image as the one-pass path. `setMaxGBufferDrawBuffers()`, `gBufferPasses()`, pure `gBufferPassesFor()`; shaders share `deferred/gbuffer_out.glsl` (`GBUFFER_SPLIT`).
- `create()` checks float render targets on GLES / WebGL 2 (`EXT_color_buffer_float`) and reports the reason in `createError()`.
- Decals read copies of albedo/normal/depth on GLES / WebGL and on the fallback (no feedback loop).
- Tests: `gl_smoke_gbuffer_split` (both paths match exactly), unit test for `gBufferPassesFor`; the web demo has a decal and `?gbuffer=4`, the browser smoke runs both paths.

### Added (W3b: web demo with WebGL 2)

- `examples/web_demo`: the G3 demo scene (deferred renderer, TAA, tonemapping, IBL, CSM) in the browser via Emscripten and FuhGLCore's web SDK. The scene code moved to `examples/screenshot/demo_scene.hpp` and is shared with the screenshot tool.
- Emscripten build: library + web demo only; FuhGLCore pinned via `FUHGLGRAPHICS_FUHGLCORE_WEB_GIT_TAG` (now `2e5f0ab`, the merge of the web SDK into FuhGLCore `main`). Browser smoke test `tests/web/demo-smoke.mjs` and workflow `web.yml`. Tutorial: `docs/en/tutorials/web-demo.md`.

### Fixed (WebGL compatibility, all platforms)

- `DeferredRenderer`: 2D texture units are released before the G-buffer pass (no feedback loop with the G-buffer FBO).
- Effect gating: `effectGlLevel()` treats ES 3.0+ / WebGL 2 as GL 3.3 instead of 0.0; `effectSupported(e, DeviceInfo)` uses the API on ES.
- Dummy shadow cube map uploads `DEPTH_COMPONENT24` with `GL_UNSIGNED_INT` instead of `GL_FLOAT`.
- `voxel_gi.hpp` forward-declares `Light` as `class` (matches the definition).

### Changed (Milmesgrund demo: walking zombies)

- The zombies of `examples/milmesgrund_demo` now walk and shuffle. Each variant is meshed once in the rest pose and rigged (`buildRig`, `computeSkinWeights`). Every frame the zombified gait pose (`creatureGaitPose`, arms reaching forward for some variants) is solved into joint rotations (`solveRigPose`, `rigPalette`) and the mesh is skinned on the CPU (`anim::skinMeshCpu`). Zombies facing the camera walk up the street at their stride speed; the others shuffle on the spot. New `--walk N` mode (12 fps frames) and `docs/images/milmesgrund/milmesgrund_walk.gif`.

### Added (street asset kit + street POM materials)

- `procedural/street_assets.hpp`: modern street and allotment assets as `StreetAsset` (one mesh per material slot plus light hints for lamps, headlights, hazards, beacons, windows). Cars (`generateCar`: 5 bodies, open doors, crumple, burnt, police), street lamp, bus shelter, sign posts, advertising pillar, recycling containers, bench, bollard, hydrant, bike stand, construction barrier, barricade, mailbox, garden shed, greenhouse, raised bed, rain barrel, garden gnome, compost bin, picket fence. Sign textures from the embedded 8x8 font (`makeTextSign`, `makeRoundSign`, `makeTriangleSign`, `makeBusStopSign`). `appendStreetAsset()` batches assets.
- `procedural/street_materials.hpp`: POM texture sets (albedo, height, normal) for asphalt, granite setts, concrete slabs, block pavers, gravel and granite curbs (`makeStreetTextures`, `streetTileMeters`).
- `procedural/mesh_builder.hpp`: `MeshBuilder` for hard-surface meshes with metric UVs.
- The texture-bake helpers of `building_materials.cpp` moved to the internal `material_bake_internal.hpp` (same output).
- Unit tests: `tests/test_street_assets.cpp`.

### Added (tech demo "Am Milmesgrund", Plauen)

- `examples/milmesgrund_demo` (`fuhglgraphics_milmesgrund_demo`): a street in Plauen running down to the Milmesbach valley, the allotment gardens beside it and a zombie horde, over a whole day. G38 weather at Plauen's latitude (sunrise/sunset from the sun path, rain, thunderstorm with lightning), night lighting (street lamps switched at dusk, lit windows, shed candles, police blue lights, hazard lights, headlights, fires), wet asphalt with puddles and SSR. Six shots (`--only`) or a day as a timelapse (`--timelapse N`). The street, sidewalks, curbs, driveways, garden paths, facades and roofs use parallax occlusion and normal mapping; all props come from the street asset kit. Docs: `docs/de/tutorials/techdemo_milmesgrund.md`; listed in the demo gallery (`docs/demos.md`, `tools/render_demos.sh`).

### Changed (documentation overhaul: what you get, how fast, and every tech demo)

- README / README.de: new top sections "What you get, and how fast" (one command per result with the measured run time) and "What the engine can do" (thumbnail grid of the tech demos + systems-at-a-glance table). All previous sections are kept; "What can you build?" and "30 seconds to your first world" moved up.
- New `docs/demos.md`: the tech-demo gallery — 60 demos from all 55 example programs plus the editor, each with picture, what it shows, systems used, exact command, measured time and links. Generated by `tools/make_demo_gallery.py` (`--check` fails on a missing picture, thumbnail, page or an example without an entry); thumbnails in `docs/images/demos/`.
- New `tools/render_demos.sh`: renders and times every demo headless; measured table `docs/demo_timings.tsv` (llvmpipe, 4-core VM: 20 min for all demos, clean build about 3 min).
- New images for demos that had none: lens flare, HBAO, chromatic aberration, subsurface, screen-space GI, parallax house, ice cave, sunrise, modular dungeon (`docs/images/postfx*.png`, `parallax_house_wide.png`, `g36_cave.png`, `sunrise_wide.png`, `pa_game_assets.png`), also shown on the lighting and post-processing pages.
- Screenshots: `examples/screenshot/png_writer.hpp` writes real DEFLATE (adaptive PNG filters, LZ77 + dynamic Huffman; RGB when opaque) instead of stored blocks — lossless, typically 5–20x smaller — and prints `[demo] wrote <file> WxH N KB after T s` for every image. `docs/compress_png.py` uses Pillow when available and gains `--lossy` / `-r`: CI reference images stay lossless, illustrations get a 256-colour palette. `docs/images/` shrank from 221 MB to about 60 MB.
- Fixed inconsistencies: stage hashes for vegetation/life (`e0ad68c3af81b1f7`, `d2ad4f0dfc1c87cd`, changed by the vegetation winding fix) and stage timings; layering edge count (67, `render → procedural` removed from the architecture table); tutorial counts (8 journey steps, 35 feature tutorials); feature-tutorial tables (G12 in order with screenshot, G43–G45 added, stale "next: G12 P5" removed); the game-content plan now marks PA-1/PA-1b/PA-1c/PA-2/PA-2b/PA-2c/PA-2d as implemented and explains the PA-3 naming clash; eras page no longer calls the shipped props "planned"; feature index gains P1–P8, G31 HBAO, G33–G36, G46, G47; docs index lists every world page; `check_doc_links.py` understands `<a id>` anchors.

### Added (period props, PA-2d: five more kinds per era)

- Medieval props: `lectern` (sloped reading desk with an open book), `grindstone` (stone wheel on a trestle with crank and trough), `scythe`, `cauldron` (three-legged iron pot with bail handle) and `pricket_stand` (tall iron floor stand with three candles, flickering light).
- Antique props: `cartibulum` (marble side table with carved supports and meander inlay), `ara` (Roman altar with bolsters, garland and patera), `libra` (standing bronze balance), `krater` (volute krater with black-glaze bands) and `lamp_bracket` (wall bracket with a hanging lucerna).
- Modern props: `filing_cabinet` (top drawer slides along +Z), `fire_extinguisher`, `wheelbarrow`, `plastic_crate` (stackable bottle crate) and `street_light` (LED street light, steady electric light hint).
- The new kinds are appended (`kMedievalPropKindCount`, `kAntiquePropKindCount`, `kModernPropKindCount` are now 30); existing kinds, their geometry and the generator versions are unchanged. Documentation images regenerated.
- The new kinds are used by the level generators: dungeon era catalogs (medieval lectern, cauldron, scythe, grindstone, pricket stand; antique marble table, krater, balance on tables, lamp bracket as the antique wall light; modern filing cabinet, plastic crate, fire extinguisher, wheelbarrow), cave props (pricket stand, cauldron, scythe, krater, plastic crate, wheelbarrow) and village squares (cauldron, grindstone, krater, marble table, altar, plastic crate; modern villages light the square with a street light). Generated dungeons, caves and villages therefore differ from earlier versions for the same seed; the world generator hash is unchanged.

### Fixed

- `docs/compress_png.py --lossy` also turned the CI references of multi-shot steps (`--prefix docs/images/ci/<stem>` → `<stem>_*.png`, 59 files such as `g31_worldgen_roads.png`) into palette images, and the docs-screenshots job failed (27.97 dB < 28). The script now protects these prefixes too, and the 59 references are back to lossless pixels.
- `Effect::Hbao` turned rooms, corners and surfaces next to walls black. The per-direction horizon visibilities were multiplied: 8 directions at 0.7 gave 0.06. They are now averaged, as in a slice integral, and occluders fade out with distance (`render::hbaoFalloff`: full up to 0.75 × `hbaoRadius`, gone at 1.5 ×). The shader (`hbao.frag`) and its CPU twin (`hbaoFactor`) are updated together.
- New checks in `test_hbao.cpp`: a room is the mean, not the product; a far wall has no effect.
- `fuhglgraphics_voxel_gi_screenshot --hbao` shows the room case.
- CI on `main` (red since the P1–P5 merge), three fixes:
  - **Layering:** the P6 vertex tags moved to `math/vertex_tags.hpp`. `render::kHairUvTag`, `kClothUvTag`, `isHairUv` and `isClothUv` still work as re-exports. `procedural/` and `character/` no longer include `render/`.
  - **Scan upload:** `render::uploadScanImage` now takes raw RGBA8 (`width, height, pixels`) instead of `procedural::ScanImage`, so `render/` no longer depends on `procedural/`. The layering check passes with the unchanged baseline.
  - **Worldgen hash and screenshots:** the pinned hash (`ci.yml`, `raspberry-pi-5.yml`) is now `cd91ff0589c0d077`, and the 8 references affected by the P4 vegetation rework are updated (`g31_worldgen_*`, `g37_vegetation_wide`, `g37_vegetation_driptip_closeup`). Both changes come from the intended vegetation rework.

### Added (geo import: realistic towns)

- `procedural/footprint_building.hpp`: `buildFootprintBuilding()` extrudes any outline into walls with window rows (frames, glass, sills), plinth, string course, cornice, front door and shop windows, with a pitched roof from weighted edge offsets (party walls end in a vertical gable) or a flat roof with parapet. Helpers `cleanFootprint()`, `offsetFootprint()`, `footprintSignedArea()`.
- Geo import: row and block buildings, L/U shapes and large or tall buildings come from their real OSM outline; shared walls between neighbors are detected (no windows, no roof slope there). Small detached houses stay `HouseGenerator` houses. `WorldGenParams::geoFootprintBuildingsOnly`. Footprint buildings block vegetation with their exact outline.
- More trees and shrubs in built-up areas and parks.

### Added (geo import: paved streets)

- `FixedRoad::paved` and `FixedRoad::width` (echoed in `RoadPath`): paved streets get asphalt (cobble or slabs before the modern era), a crowned profile edge to edge, no wheel ruts and no milestones; `width` sets the road width of country roads and trails. `roadPathHalfWidth()` and `roadCorridorHalfWidth()` give a path's widths; bridges use them too. Procedural roads are unchanged.
- OSM roads use `surface`, `width` and `lanes` (`geoRoadPaved()`, `geoRoadWidthMeters()`, `GeoLine::surface`): town streets are now asphalt at their real width instead of rutted dirt tracks.
- `fetch_osm.py`: fixed the Overpass query (one bbox argument too many broke every live download). Real example data for Plauen (Vogtland) in `geo-data/`.

### Added (geo import, step 3: buildings and land use from OpenStreetMap)

- `GeoFeatures::buildings` (`GeoBuilding`) and `GeoFeatures::landuse` with `GeoLanduse` (forest, scrub, meadow, farmland, built, rock, glacier, wetland). `applyGeoLanduse()` rasterizes the land use into `GeneratedWorld::landuse`, and splat, biome, tree and bush density follow it.
- OSM buildings become `HouseGenerator` houses: position, rotation and size from the footprint's oriented bounding box, floors from `building:levels`, `height` or the type (`geoBuildingFloors()`), door towards the nearest road, style by size. Switches `geoBuildings`, `geoLanduse` and `geoBuildingInteriors` (off).
- `fetch_osm.py` writes buildings and land use. Screenshot tool: `--trees N` and the `<prefix>_town.png` shot.

### Added (geo import, step 2: rivers, lakes and roads from OpenStreetMap)

- `procedural/geo_features.hpp`: `loadGeoFeatures()` reads OSM rivers, lakes and roads in heightmap pixel coordinates. `applyGeoWater()` traces each river along its OSM course with a surface that never rises, carves the bed and builds the flowing-water ribbon (`GeneratedWorld::geoRivers`). Lakes get a flat surface at the shore level, a carved basin and a surface mesh (`GeneratedWorld::geoLakes`). Both mark `GeneratedWorld::waterMask`. `geoFixedRoads()` turns the roads into fixed roads with OSM bridges.
- `WorldGenParams::geoFeatures` with the switches `geoRivers`, `geoLakes` and `geoRoads`, and `importedSnowlineMeters`: the snowline of imported terrain is a real altitude.
- `RoadInput::fixedRoads` (`FixedRoad`): roads with a given course, kept as drawn and routed before the hierarchy, which merges into them. `RoadInput::waterMask`: water above the water level is crossed only by bridges. Without them, networks and hashes are unchanged.
- Vegetation and biomes keep off the OSM water. Imported terrain without water gets no shore sand band.
- `tools/geo_prep/fetch_osm.py` (Overpass API, Python standard library only). `fetch_terrarium.py` writes the Web-Mercator georeference (`projection`, `pixelOrigin`).
- `fuhglgraphics_worldgen_screenshot --osm file [--world-size N|real] [--grid N] [--settlements N]` draws the OSM rivers and lakes as flowing water and thins the fog for large worlds. Unit tests in `tests/test_geo_features.cpp`. Docs in `docs/world/geo-import.md`.

### Added (geo import, step 1: real terrain)

- `procedural/heightmap_import.hpp`: `loadHeightmapFile()` and `decodeHeightmap()` read measured elevation data in meters: 16-bit and 8-bit gray PNG, Terrarium and Terrain-RGB tiles, and raw float32. An optional sidecar JSON gives the encoding, height range and `metersPerPixel`. No-data samples are filled. `fitImportedTerrain()` crops the data to a square, resamples it and normalizes it.
- `WorldGenParams::importedTerrain`, `importedVerticalExaggeration` and `importedWaterMeters`: the Terrain stage uses the measured relief, with real height proportions and the water level from meters. `importedTerrainParams()` turns off erosion, terracing and carved rivers. Without an import, worlds and hashes are unchanged.
- `io::PngDecoder::gray16()`: the full 16-bit samples of gray PNGs.
- `tools/geo_prep/fetch_terrarium.py`: downloads open terrain tiles (AWS Open Data) for a bounding box and writes the heightmap and its sidecar (Python standard library only).
- `fuhglgraphics_worldgen_screenshot --heightmap file [--vertical-exaggeration] [--water-meters]` with the overview shot `<prefix>_terrain.png`. Unit tests in `tests/test_heightmap_import.cpp`. Docs: `docs/world/geo-import.md`, image `docs/images/geo/zugspitze_terrain.png`.

### Added (P8: photogrammetry assets)

- `procedural::makeScanRock` (`procedural/scan_asset.hpp`): a scan-to-game-asset pipeline on a procedural "scan".
  - A high-poly radial field with fracture planes, cracks, strata and a flat base.
  - QEM low poly and LOD chain.
  - Two-chart octahedral unwrap shared by all LODs.
  - Radial-cage bake: tangent-space normal in the G-buffer frame, ray-marched AO, albedo, roughness; gutter dilation.
  - Simulated capture light and `delightAlbedo` (AO divide plus low-frequency luminance removal).
  - Helpers: `scanUnwrap`, `scanChartUv`, `dilateImage`, `makeDetailNormal`, `makeDetailAlbedo`.
- `Effect::ScanMaterials` ("scan materials"): an ORM map and a close-range triplanar detail normal and albedo for materials registered with `DeferredRenderer::setScanMaterial` / `clearScanMaterial` (`render/scan_material.hpp`, `uploadScanImage`).
  - Works for plain items and instance batches. The G-buffer layout is unchanged.
  - Off by default; with the effect off the frame is byte-identical to before. `kEffectCount` 48 → 49.
- Tests: `test_scan_asset.cpp` and the new `fuhglgraphics_gl_smoke_scan_asset`.
- Screenshot tool `fuhglgraphics_scan_asset_screenshot`, images `docs/images/p8_scan_compare.png` and `p8_scan_maps.png`, docs `docs/rendering/photogrammetry.md`.

### Added (P7: dynamic global illumination)

- `Effect::VoxelGi` ("voxel GI"): voxel cone tracing around the camera (`render::VoxelGi`, `render/voxel_gi.hpp`). Each frame the draw items are voxelized (three axis passes with image stores). A compute pass lights the voxels with direct light (CSM-shadowed), emission, open-sky ambient and the previous frame's bounce (multi-bounce), and the result is mipmapped. In the lighting pass, 6 diffuse cones add bounce light and darken the ambient where geometry occludes the sky; an optional glossy cone adds indirect reflections.
- The grid snaps to whole voxels and fades out at its edges. Settings are in `DeferredRenderer::voxelGi` (`resolution`, `extent`, `intensity`, `occlusion`, `bounce`, `specular`, cone parameters, `updateInterval`).
- Off by default; needs GL 4.3; not allowed on the Low tier; `kEffectCount` 47 → 48.
- Tests: `test_voxel_gi.cpp` (CPU twins) and the new `fuhglgraphics_gl_smoke_voxel_gi`. Screenshot tool `fuhglgraphics_voxel_gi_screenshot`, image `docs/images/p7_voxel_gi_compare.png`, docs `docs/rendering/voxel-gi.md`.

### Added (P6: characters, strand hair and cloth)

- `Effect::HairShading` ("hair shading"): tagged hair ribbons (`uv.x` + `render::kHairUvTag`, written by `procedural::generateHair`) are split into tapered fibres in the G-buffer and lit with a Marschner R/TT/TRT model plus multiple-scatter diffuse along the strand tangent. Settings `DeferredRenderer::hairShading`.
- `Effect::ClothShading` ("cloth shading"): wrapped diffuse, damped GGX and Charlie sheen, plus a procedural plain weave that fades below one pixel per thread. Applies to tagged garments (`uv.x` + `render::kClothUvTag`) and to the material IDs in `clothShading.materialMask`.
- The shading model travels in the emissive alpha of the G-buffer (layout unchanged). With both effects off, the frames are identical to before. CPU twins are in `render/hair_cloth.hpp`.
- `anim::ClothSim` (`anim/cloth.hpp`): PBD cloth with structural, shear and bend constraints, collision against an SDF and capsules with friction, wind with gusts, and a double-sided mesh output with a seam column. `anim::ClothSdfGrid` bakes an expensive SDF into a trilinear grid.
- `procedural::generateGarment` (`procedural/garment.hpp`): a skirt pinned at the waist and a cloak pinned at the shoulders, fitted to the skin and draped at generation; `Garment::update(dt)` animates them. `procedural::bodyCapsules` gives cheap colliders.
- Both effects are off by default; `kEffectCount` 45 → 47.
- Tests: `test_hair_cloth.cpp` and the new `fuhglgraphics_gl_smoke_hair_cloth`. Screenshot tool `fuhglgraphics_character_cloth_screenshot`, images `docs/images/p6_character_compare.png` and `p6_closeup_compare.png`, docs `docs/rendering/characters.md`.
- The character baker strips the hair UV tag (its own skin shader expects 0..1).

### Added (P5: GPU culling with indirect draw)

- `render::GpuInstanceCuller` (`render/gpu_culling.hpp`): own compute culler for `InstanceBatch` (frustum, LOD and impostor distance bands, compaction into the instance buffer, one `glDraw*Indirect` per level). Same results as FuhGLCore's `GpuCuller`; no newer FuhGLCore needed.
- `Effect::OcclusionCulling` ("occlusion culling"): Hi-Z pyramid (`render::HiZPyramid`, R32F max-depth mips, conservative odd sizes) from the G-buffer depth of the regular draw items; batch instances hidden behind them are culled on the GPU. GL 4.3, no MSAA. `InstanceBatch::occludedCount()`.
- `Effect::ShadowCulling` ("shadow culling"): batch instances whose shadow (sphere swept along the light) cannot reach the view are left out of the directional shadow pass. Counter `FrameCounters::shadowBatchInstances`.
- Both off by default and allowed on the Low tier; `kEffectCount` 43 → 45.
- Tests: `test_gpu_culling.cpp` (CPU twins) and the new `fuhglgraphics_gl_smoke_culling`. Docs: `docs/rendering/gpu-culling.md`.

### Fixed (vegetation meshes)

- Inverted winding in the procedural vegetation: branch tubes, leaf kites, thorns and grass blades were clockwise toward their normals. The renderer culls back faces, so trees showed their inner tube walls and the backs of their leaves, lit from the wrong side. Everything is now counter-clockwise toward its normal (new test `testWindingMatchesNormals`). Grass normals follow the curved blade.

### Changed (more realistic vegetation)

- Broad and drip-tip leaves are shaped blades (elliptic outline, midrib fold, drooping curved midrib, curvature-correct normals), two per twig slot and turned toward the light, with per-leaf brightness and hue variation and paler undersides.
- Crown shading: baked self-occlusion inside the crown (leaves and branches), and leaf normals blended with the outward crown normal (the crown is lit as one volume).
- Trunks flare into the roots, thick limbs get up to 12 sides, the bark has vertical streaks.
- Grass: 4 segments, darker toward the root (sward self-occlusion), drying blades with straw tips, hue variation per blade.
- The worldgen golden hash is re-pinned (quantized `ba2a615f535c61b2`, exact `ea7adcb6dbcc6967`). Only the vegetation stage changed; the instance counts are the same.

### Added (P4: vegetation wind and impostors)

- `Effect::VegetationWind` ("vegetation wind"): vertex wind in the G-buffer pass for culled batches with `InstanceBatch::wind > 0` (`MeshEntry::wind`) and for draw items of `vegetationWind.materialMask`. It combines a height-weighted bend with gust waves along the wind, a per-plant sway and a per-vertex flutter, and keeps the stem length. Motion vectors include the sway (`vWindDelta`). Speed and direction follow the weather system when one is rendered. CPU twin `vegetationWindOffset()` in `render/vegetation_wind.hpp`, shader `deferred/vegetation_wind.glsl`; wind clock `DeferredRenderer::windTime`.
- `Effect::Impostors` ("impostors"): `render::Impostor` bakes a mesh into an N-view atlas (albedo + coverage, normal + depth, premultiplied, mipmapped). `InstanceBatch::setImpostor()` (`MeshEntry::impostor` / `impostorDistance`) draws far instances as camera-facing quads with a view crossfade, mip-compensated alpha test and per-pixel depth (shadows, AO and fog see the crown). Split by camera distance on the GPU (culler distance bands) or on the CPU; with the effect off, all instances are meshes.
- Both off by default; `kEffectCount` 41 → 43. Scene params `vegetationWind*` and `impostorDistanceScale`, and `MeshEntry` `wind` / `impostorDistance`, are serialized.
- Tests: `fuhglgraphics_tests` (`test_vegetation_wind.cpp`) and the new `fuhglgraphics_gl_smoke_vegetation`. Screenshot tool `fuhglgraphics_vegetation_screenshot`, image `docs/images/p4_vegetation_compare.png`.

### Added (P3: physical atmosphere and cloud shadows)

- `Effect::Atmosphere` ("atmosphere"): a physically based sky (Rayleigh, Mie and ozone single scattering with an analytic Chapman transmittance and approximate multiple scattering) for background pixels. It adds aerial perspective on lit geometry (distant terrain fades into blue haze; `aerialScale` air metres per world metre, default 4). Directional lights are tinted by the transmitted sunlight, so a low sun is warm and dim. The scene ambient comes from the sky hemisphere, and the volumetric clouds take their lit and shade colours from the atmosphere.
- `Effect::CloudShadows` ("cloud shadows"): the sun light marches the volumetric cloud slab toward the sun, so clouds cast moving shadows on the ground. It needs `Effect::Sky` with volumetric clouds (a weather system).
- Both off by default; `kEffectCount` 39 → 41. Settings and CPU twins (`atmTransmittance()`, `atmIntegrate()`, `atmSkyRadiance()`, `atmLightTint()`, `atmSkyAmbient()`) are in `render/atmosphere.hpp`, the shader is `deferred/lighting/atmosphere.glsl`. Scene params `atmosphere*` and `cloudShadowStrength` are serialized.
- Changed: the volumetric clouds are now anchored in the world (camera position and height count), not to the view ray alone.
- Tests: `fuhglgraphics_tests` (Chapman vs numeric, transmittance, phases, blue noon / red sunset sky, light tint, ambient) and the new `fuhglgraphics_gl_smoke_atmosphere` (blue sky, aerial perspective near vs far, warm low sun, cloud shadows darken the ground, switched-off effects leave the frame unchanged, toggles). Screenshot tool `fuhglgraphics_atmosphere_screenshot`, image `docs/images/p3_atmosphere_compare.png`.

### Added (P2: terrain layers and material wear)

- `Effect::TerrainLayers` ("terrain layers"): in the lighting pass the terrain material ID (`DeferredRenderer::terrainLayers.materialId`, default 1 like `TerrainComponent`) becomes a blend of grass, dirt, rock and mud. The masks come from slope, height above `mudLevel`, moisture (sim field when `wetnessFromSimField` is on, else noise) and noise patches. Layers meet along their relief (height blend). A detail normal from the blended relief fades out with distance. Rock is triplanar.
- `Effect::SurfaceWear` ("surface wear"): edge wear on convex edges (curvature from G-buffer normals and depth, silhouettes rejected), grime in concave corners and AO cavities, moss and dust on upward faces, for the material IDs in `surfaceWear.materialMask`.
- Both off by default; `kEffectCount` 37 → 39. Settings and CPU twins (`terrainLayerWeights()`, `terrainHeightBlend()`, `wearCurvature()`, `surfaceWearMasks()`) in `render/surface_layers.hpp`, shader `deferred/lighting/surface_layers.glsl`. Scene params `terrainLayer*` and `wear*` (serialized).
- Tests: `fuhglgraphics_tests` (layer weights, height blend, curvature, wear masks, mask), new `fuhglgraphics_gl_smoke_surface_layers` (grass top / rock sides / mud ground, crate untouched, wear on/off and masked). Screenshot tool `fuhglgraphics_surface_layers_screenshot`, image `docs/images/p2_surface_compare.png`.

### Added (P1: camera post — eye adaptation, AgX, vignette, film grain)

- New toggleable effects `Effect::AutoExposure`, `Effect::Vignette`, `Effect::FilmGrain` (`kEffectCount` 34 → 37; names "auto exposure", "vignette", "film grain"; all off by default). They work like every other effect: `setEffectEnabled()`, the scene effect list, the HUD, MCP. `warnedMask_` is now 64-bit (effects past index 31 shifted out of range).
- `render/camera_exposure.hpp`: settings `DeferredRenderer::autoExposure` (eye adaptation) and `DeferredRenderer::cameraLook` (vignette and grain strength), with pure CPU twins (`adaptLogLuminance()`, `autoExposureFactor()`, `meteringWeight()`, `vignetteFactor()`). The new 1x1 feedback pass `exposure` (`deferred/exposure.frag`) meters the HDR frame after TAA (center-weighted log2 luminance, 32x32 samples). It adapts frame-rate independently, brightening faster than it darkens. `exposure` then acts as exposure compensation. `resetAutoExposure()` drops the history.
- `TonemapOperator::Agx` (`"agx"`, value 4): AgX tonemapping (Wrensch fit) with hue-stable rolloff for bright saturated light (fire, sunsets). CPU twin `tonemapAgx()`.
- Scene `EffectParams`: `autoExposureKey/MinEv/MaxEv/SpeedUp/SpeedDown`, `vignette`, `filmGrain` (strengths; serialized, settable via `render_set_param`).
- Tests: `fuhglgraphics_tests` (AgX, adaptation, exposure clamp, vignette), `fuhglgraphics_gl_smoke_tonemap` (AgX frame, a dim scene adapts to the bright one, vignette darkens the corners, grain keeps the mean, switched-off effects leave the frame unchanged, on/off toggle of all three).

### Added (Water 2.0: rivers and waterfalls)

- `water/river.hpp`: `traceRiver()` traces a river down any height function. The course descends with inertia, a 9-candidate lookahead and seeded meander, and its water surface never rises. The river ends in a sink (lake), at the bounds or at the sample cap. Hydraulics: discharge grows along the course, depth follows hydraulic geometry, speed follows Manning (`manningSpeed()`), width comes from continuity, and white water starts at `rapidsSlope`. Waterfalls need a drop of `fallMinHeight` within `fallMaxRun` with one sheer step. A fall has a ballistic throw (`waterfallThrow()`), an impact speed, a plunge pool with decaying foam, and spray points. Meshes: flowing ribbons cut at the lips, and ballistic curtains. Vertex color is the world velocity, uv is foam and depth. `RiverCarver` carves the bed, banks, levees and plunge pools and answers `waterAt()`.
- `water/flow_water.hpp`: `FlowWaterMaterial`, `FlowWaterItem`, `flowPhase()` and `flowVertex()`. Additive API: `scene::FlowWaterComponent`, `FrameData::flowWater`, and `DeferredRenderer::setFlowWater()` with the render-graph pass `flowWater` (after the lake, before the particles). Shaders `deferred/flow_water.vert` and `.frag`: flow-mapped ripples stretched into streaks, SSR with sky fallback, Beer-Lambert refraction over the real water thickness, foam cells, contact foam, soft banks, and streaked waterfall sheets.
- Lake fix: the planar reflection stores sky as alpha 0 and geometry as alpha 1. `water.frag` mixes sky and reflection by that alpha (the sky was counted twice), and `reflection.frag` adds hemispheric sky light.
- Preview `fuhglgraphics_river_screenshot` (`--shot wide|falls|rapids|all`) and showcase `fuhglgraphics_apocalypse_showcase` (mountain lake valley, sun and god rays, clouds, vegetation and grass, burning village, smoke and embers, 90 zombies; `--calm` gives the valley before the end). GL smoke tests `fuhglgraphics_gl_smoke_river` and `_apocalypse`. Unit tests in `tests/test_water_flow.cpp`.
- Docs: `docs/world/rivers.md`, an updated `docs/rendering/water.md` and a showcase section. Images in `docs/images/water2/` and `docs/images/showcase/apocalypse*.png`.

### Added (PA-3: the grown world)

- **PA-3a** `procedural/weathering.hpp`: `weatherMesh()` and `weatherProp()` age any vertex-colored mesh or prop. Effects: convex edge wear, grime in crevices and at wall feet, moss and lichen on sheltered top faces, damp streaks, rust (metal only), silvering wood and soot above `SootSource`s. Rules per `WeatherSurface` (`weatherSurfaceOf(PropMaterial)`). Curvature is measured on the welded surface. Optional `refine` splits large faces without changing the shape. Emissive slots stay clean.
- **PA-3b** `procedural/overgrowth.hpp`: `growOvergrowth()` grows ivy (climbing, branching, lobed double-sided leaves, wrapping over wall tops), roots (from top edges or given points) and hanging vines on any host meshes. Surface walkers use a triangle grid for closest-point snapping and ray casts. Supports seasons, explicit seeds and a region box.
- **PA-3c** `procedural/ruin_level.hpp`: `generateRuinLevel()` leaves a PA-1b dungeon level to time. Walls break along their courses, rubble lies at the wall feet, trees grow in rooms and heave the floor, doors and props decay, and a meadow grows around the ruin. Soil and grass, overgrowth and weathering follow, with seasons.
- **PA-3d** `procedural/cave_level.hpp` (generator version 2): optional underground stream (spring waterfall, channel through the tunnels, cascades, end pool, foam, `flow` mesh with a downstream `v`, `CaveStream` data, `spring` and `river_mouth` sockets), crystal grottos and glowing fungi (emissive materials, colored lights), drip spots (`CaveDrip`) and fog banks (`CaveFog`). `materials` has 8 entries and `CaveMaterial` has `emissive`. Fixes: loop tunnels respect `heightVariation`, and chamber base steps never overshoot it.
- **PA-3e** `procedural/cave_fauna.hpp`: `generateCaveCreature()` builds bats (finger joints with wing membranes and a scalloped trailing edge, flying or roosting), spiders (eight four-segment legs, eight eyes, fangs), olms (red external gills, paddle tail) and blind cave fish. Each is built joints first, then bones, muscles and skin from the layered anatomy SDF, then color. `populateCave()` places them in a cave level (roosting colonies under ceilings, spiders on dry floor, olms in pools, fish in the stream facing upstream). `generatePlacedCreature()` builds the creature of a placement.
- **PA-3f** `procedural/village.hpp`: `generateVillage()` grows a village: a square with a well, main roads that follow the terrain and lanes, and houses from `HouseGenerator` placed by age along the roads with their doors toward the road. It levels the terrain, adds era road surfaces, a paved square, paddock fences, trees, grass, props and lights, and weathers and grows ivy on old houses. `paintHouses` gives untextured house colors. `villageHouseTransform()` returns a house's world transform.
- Preview `fuhglgraphics_grown_world_screenshot`: scenes `weathering`, `overgrowth`, `ruin`, `village` (`--view street`), `cave` and `fauna` (`--creature`). `fuhglgraphics_cave_level_screenshot` takes `--river`, `--crystals`, `--mushrooms` and `--fauna`. GL smoke tests `fuhglgraphics_gl_smoke_grown_*` and `_cave_river`. Unit tests in `fuhglgraphics_test_grown_world` and `fuhglgraphics_test_cave_level`.
- Docs: `docs/world/weathering.md`, `overgrowth.md`, `ruins.md`, `cave-fauna.md` and `villages.md`, plus a PA-3d section in `cave-levels.md`. Journey tutorial `docs/tutorials/08-grow-a-world.md` and German `docs/de/tutorials/pa3_gewachsene_welt.md`. Images `docs/images/pa3_*.png`.

### Added (PA-1c: grown cave levels)

- `procedural/cave_level.hpp`: `generateCaveLevel()` builds natural cave dungeons from one SDF meshed with marching cubes: irregular chambers (entrance, exit, hall, pool, grotto) and winding tunnels with loops, floor height steps between chambers with smooth tunnel ramps, raised ledges, fused rock pillars, hollows with puddles and pools, slick boulders and pebbles, stalagmites/stalactites, wet/damp/mossy vertex shading. Five meshes with materials (rock, wet floor, slick stone, formation, water), period floor lights and props, sockets, `topologyHash` and `contentHash`. Optional cutaway for a top-down view.
- `fuhglgraphics_test_cave_level` (unit), GL smoke tests `_cave_level` and `_cave_chamber`, preview `fuhglgraphics_cave_level_screenshot`; docs `docs/world/cave-levels.md`, images `docs/images/pa1c_*.png`.

### Added (PA-1b: furnished period dungeon levels)

- `procedural/dungeon_level.hpp`: `generateDungeonLevel()` builds furnished levels for the medieval, antique and modern periods. Rooms take 1×1, 2×1 or 2×2 grid cells and have typed roles (entrance, exit, hall, chamber, storage, vault, workshop, with BFS depth). Era architecture uses tiles aligned to the world grid, masonry courses, stucco with dado and frescoes, or plaster/concrete, plus door frames, pilasters and buttresses, cornices and hall columns. The entrance has a stair flight, the exit a stairwell. Passages get period door props sized into the wall openings. Period props are placed per room recipe (walls, corners, tables with seats, table tops, wall mounts, hanging lights) with 3D occupancy. Output: lights, sockets (entrance, exit, room centers, spawn points, portals), `topologyHash` and `contentHash`. `generatePlacedProp()` regenerates a placement's prop. `generateDungeon()` is unchanged.
- `fuhglgraphics_test_dungeon_level` (unit), GL smoke tests `_dungeon_level` and `_dungeon_room`, preview `fuhglgraphics_dungeon_level_screenshot`; docs `docs/world/dungeon-levels.md`, images `docs/images/pa1b_*.png`.

### Added (PA-2c: standalone antique and modern props)

- `procedural/period_props.hpp`: `generateAntiqueProp()` and `generateModernProp()`, 25 kinds each in the PA-2b families (antique: klismos, sella curulis, kline, tripod table, throne, armarium, panel/temple door, hatch, lattice gate, sickle, dolabra, hoe, trident, quern, amphora, pithos, hydria, arca, basket, oil lamp, candelabrum, laterna, tripod brazier, polycandelon; modern: desk, office chair, sofa, bed, bookcase, bar stool, flush/glass/sliding door, floor hatch, claw hammer, wrench, screwdriver, cordless drill, step ladder, wheelie bin, oil drum, jerrycan, cardboard box, toolbox, desk/floor/pendant lamp, wall sconce, work light). Ids `antique/...` / `modern/...`.
- `procedural/prop_asset.hpp`: shared output types (`PropAsset`, `PropFamily`, `bakeProp()`, `propMaterialAllowed()`); `PropMaterial` appended Marble, Terracotta, Gold, Glass, Steel, Aluminum, Plastic, Rubber, Ceramic, Cardboard, Lamp. `MedievalPropData` derives from `PropAsset`; medieval output and content hashes unchanged.
- `fuhglgraphics_test_period_props` (unit), GL smoke tests `_antique_lineup`, `_modern_lineup`, `_modern_open`; the props preview takes `--era`; docs `docs/world/period-props.md`, images `docs/images/pa2c_*.png`.

### Added (PA-2b: standalone medieval props)

- `procedural/medieval_props.hpp`: `generateMedievalProp()` builds 25 CPU-only medieval kinds in five families (furniture: trestle table, bench, stool, chair, bed, shelf; doors: plank door, arched stone door, trapdoor, portcullis; tools: hammer, axe, pitchfork, shovel, anvil; containers: barrel, chest, crate, bucket, sack; lighting: candlestick, lantern, wall torch, brazier, chandelier). Output: stable ID `medieval/<family>/<kind>`, PBR material slots (only admissible medieval materials), up to 3 LODs with triangle counts and switch fractions, hinged/sliding parts (door leaves, lids, portcullis grille), sockets, collider hints, light hints and a content hash. Parameters: seed, scale, variation, wear, wood tone, radial detail, LOD count, lit. `bakeMedievalProp()` merges a LOD in the rest pose. No engine, ECS, prefab, editor or existing API changed.
- `fuhglgraphics_test_medieval_props` (unit) and `fuhglgraphics_gl_smoke_medieval_lineup` / `_open` (gl_context); preview `fuhglgraphics_medieval_props_screenshot` (lineup, LODs, open parts, variants) with screenshots in `docs/images/pa2b_medieval_*.png`; docs in `docs/world/medieval-props.md`.
- Medieval props, more detail at LOD 0: chamfered edges, grain/mottling and contact-shadow vertex shading, turned wood, iron straps with scroll ends, studs/rivets/locks, ashlar stonework and per-kind details (rush seat, bearded axe, barrel bung/tap, glowing coals, wax drips, chandelier scrolls/chains). LOD 1/2 unchanged. Screenshot flag `--stack`; new images for furniture, doors and containers.

### Added (Raspberry Pi port, PI-4 foundations)

- `render/frame_renderer.hpp`: `IFrameRenderer` (create/resize/`renderFrame(FrameInputs)`/output/effect gating/`kind()`); `DeferredRenderer` implements it, `render()` is unchanged. The Low-Tier `LowRenderer` (on the FuhGLCore ForwardRenderer) is NOT implemented yet.
- `render/hardware_tier.hpp`: `HardwareTier` + `detectHardwareTier()` (moved here from `world/`, still usable as `world::HardwareTier`), `effectAllowedOnTier()` (Low keeps tonemap, upscale, shadows, CSM, particles, water, sky, HUD) and `effectSupported(effect, DeviceInfo, tier)` = GL version gate + tier gate.
- `GpuProfiler`: GPU timer queries are only used when the device reports them (`gl::Features::timerQuery`), not merely because the entry points resolved.

### Added (Raspberry Pi port, PI-5: tier scaling)

- `world/tier_profile.hpp`: `HardwareTier` (Low/Mid/High) with `detectHardwareTier(version, features)`, `tierProfile()` (streaming radius, upload budget and slices, LOD steps, draw distances, worker threads, CPU cache, decor density, max texture size) and `applyTierToWorldGen()`. Only decorative counts change (`clutterCount`, `grassBlades`); terrain, climate, settlements, roads, buildings, trees, bushes and rocks never do (P10). `test_tier_profile` pins identical per-stage hashes (Terrain..Vegetation) on all tiers. All values are provisional, not measured on a Pi.
- `chooseTextureCodec(features)`: BC (desktop) > ASTC > ETC2 > raw. Only the choice exists; there is no ETC2/ASTC encoder yet.
- `WorldGenParams::progress` (stage + fraction for a loading bar) and `WorldGenParams::cancel` (checked between stages, sets `GeneratedWorld::cancelled` / `WorldGenReport::cancelled`; a running stage is not interrupted).

### Added (Raspberry Pi port, PI-6: ARM64 CI, determinism, benchmark)

- CI: `build-and-test` also runs on a native Linux ARM64 runner (`ubuntu-24.04-arm`): unit tests including the golden world hashes, layering/doc checks, MCP smoke. macOS (Apple arm64) already covered the hashes on ARM; this adds GCC on aarch64.
- `fuhglgraphics_bench_worldgen` (label `bench`): generates the preset world, prints per-stage times (median) and the world hash; CI (Linux x86-64 and ARM64) fails if the hash differs from the pinned value or the median exceeds 15 s. Frame-time and idle-load benchmarks are not included: they need the Low-Tier renderer (PI-4).
- Morph SIMD audit: the AVX2 path used `fmadd` while SSE2/NEON/scalar round twice, so builds with `-mavx2 -mfma` produced different last bits. It now uses mul + add; `test_character` requires SIMD == scalar reference bit for bit. Checked with SSE2 and with `-mavx2 -mfma` builds.

### Added (Raspberry Pi port, PI-3: GLSL variants)

- The embedded `#version 330 core` shaders now also run as **GLSL 1.40** (desktop GL 3.1, Mesa V3D on the Pi 4) and **3.10 es**. The conversion lives in FuhGLCore (`gl::makeGlslVariant()`, applied by `Shader::compile()` below GL 3.3 or with `FUHGL_GLSL_TARGET=330|140|310es`); on GL >= 3.3 the shader text is unchanged. `ShaderLibrary` adds the GLSL target to the program-binary cache key for non-330 targets (the 330 key is unchanged).
- Compute and other `#version 430` shaders are not converted and stay GL >= 4.3 (CPU fallbacks: particles, GPU skinning, instance culling, see `effectSupported()`).
- Test `gl_smoke_shader_variants`: every standalone 330 vertex/fragment shader compiles headless as 330, 1.40 and 3.10 es; the set of 430 shaders is pinned. CI additionally runs the renderer smoke tests with `FUHGL_GLSL_TARGET=140`. Programs the renderer assembles in C++ (G-buffer, lighting, SSR) are covered by that CI step, not by the standalone test. With the 3.10 es target a program that mixes a 430 stage with a converted stage fails to link; that combination only exists on GL >= 4.3 desktop contexts.
- `deferred/upscale.frag`: explicit `float(i - 1)` instead of an implicit int-to-float conversion (GLSL ES forbids it; result unchanged).

### Added (editor: CSG, world generator, weather, ambient life, population)

- **World tab** in the editor with four panels: CSG recipe editor (parts, operations, resolution, UVs; Create / Load / Update undoable), world generator with all `procedural_worldgen` settings and presets, weather (type, parameters, time of day, auto-advance) and the ambient-life runtime (birds, fish, butterflies, fireflies, particles) on the generated world. *Add* menu: Cylinder, Cone, Torus, CSG shape. German translations included. Docs: `docs/editor/world-generation.md`.
- **CSG shapes in the shape-spec system** (`scene/solid_shapes.hpp`): `scene_add_shape` accepts `cylinder | cone | torus | csg` (parts with `union | subtract | intersect`, max 16 parts); they round-trip through `.fasset` and are pickable. `EditorDocument::replaceShape` swaps a node's mesh undoably.
- **Humans and creatures in generated worlds** (`procedural/spawn.hpp`): `planSpawns` (deterministic: humans in settlements and on roads, creatures by biome, never in water / on steep ground / in buildings) and `buildSpawnPrototype`; new MCP tool `world_spawn_life` (tool count 49 -> 50) and `humans` / `creatures` arguments on `procedural_worldgen`. Bodies are meshed once and shared.
- `procedural_worldgen` takes the missing knobs (era, civic buildings, season, water level, lake radius, octaves, noise scale, warp, height exponent, terraces, tree distance, grass, life zones, wet roads, road surface, wind speed / gusts / direction). Generated worlds are kept by the editor document so they can be populated later; `EditorDocument::weatherSystem()` exposes the scene's weather.
- Editor: the weather node drives sky, fog and lighting in the viewport (`frame.weather`); the right panel is a bit wider by default so the extra tab fits.
- Tests: `test_solid_shapes`, `test_spawn` (plan rules, determinism, tool round trip, undo) and the World tab in `editor_smoke`.

### Added (editor documentation and tutorial)

- `docs/editor/user-guide.md` (complete manual: layout, viewport, gizmos, inspector, menus, shortcuts, assets, animation, profiler, console, log, formats, undo, language, headless), `docs/editor/console-cookbook.md` (recipes executed against the real editor), `docs/editor/extending.md` (menu item / inspector field / command / MCP tool) and `docs/tutorials/07-editor.md` (30-minute walkthrough). Screenshots in `docs/images/editor/` come from the real `EditorApp` (1920 x 1080).
- Corrected documentation: left drag orbits and right / middle drag pans (the pages had it the other way round); File > Export glTF and Add > Empty node are listed.

### Fixed (editor)

- File > Open / Save as / Import / Export dialogs were invisible: the root column layout squeezed the floating panel to height 0 at the bottom edge. `EditorRootLayout` leaves `Panel` children at their rect. `editor_smoke` checks the dialog rect and closing.
- `water_get_params` / `water_set_params` / `water_set_sea_state` in the console failed after `water_add_to_scene` (every console call builds a fresh tool host). `EditorDocument::makeToolHost()` now finds the first water surface in the scene.
- File > New scene (and Open) kept the previous document's effect stack (for example bloom stayed on); the root effects are reset with the rest of the content.

### Added (shader library: material permutations)

- `DeferredRenderer::materialPermutations` (opt-in): the G-buffer pass compiles one program per feature set of the drawn materials (albedo texture / normal map / height map / sim tint) via ShaderLibrary defines (`MAT_STATIC`, `MAT_TEX`, `MAT_NORMAL`, `MAT_HEIGHT`, `MAT_SIMTINT`), lazily and through the program-binary cache. Materials without a height map no longer run the parallax march. `materialVariantCount()` reports the compiled sets. The default path and the image are unchanged (bit-identical, `gl_smoke_material_permutations`).

### Added (G5 particle resource reuse)

- `ParticleSystem::reset(cfg)` restarts a system in its owning GL context without
  recreating shader programs, VAOs or buffers; all particle slots, counters,
  CPU state, emission fraction, seed and simulation time are reset.
- Per-system capacity is bounded; CPU saturation no longer draws stale or
  out-of-range instance data, and the compute path counts recycled slots correctly.
  Unit tests and the forward framebuffer smoke cover reset, replay and saturation.

### Added (G5 particle age curves)

- Optional `EmitterConfig::sizeOverLife` with 2–16 validated normalized keys.
  Shared forward/deferred billboard shader scales the integrated size using
  the individual particle's age; simulation, existing resources and default
  sizing remain unchanged. Unit and real framebuffer tests cover the feature.

- Optional independent `EmitterConfig::alphaOverLife` multiplies birth alpha
  by the normalized age curve in the shared vertex shader. Existing fades,
  blends, simulation and default output remain unchanged, including clouds,
  thermal sparks, flames and streaks. Zero hides but does not kill a particle;
  unit and real framebuffer tests cover the feature.

- Optional independent `EmitterConfig::colorOverLife` with bounded, validated
  RGB factors over individual age. Multiplies the result of legacy shading
  before blending, including thermal flames and clouds; opacity, simulation,
  and instance layout remain unchanged. Unit and framebuffer smokes cover
  individual channels, neutral restoration, and resource reuse.

### Added (G5 particle spawn bursts)

- `ParticleSystem::update(dt, burstCount)` and the matching `CpuSim::emit`
  overload emit a bounded number of additional particles on the current
  positive tick. The continuous-rate accumulator, existing shaders and
  buffers are reused; CPU drops excess births, GPU recycles slots, and
  neither path queues dropped counts. Unit and forward framebuffer smokes
  exercise exact births, combined rate, reset/replay and saturation.

### Added (G5 billboard textures)

- Optional caller-owned RGBA8 sprite texture via `ParticleSystem::setSpriteTexture`
  for both forward and deferred billboards; standard UV color/alpha modulation,
  lazy shader variants, reset isolation and restored texture/sampler bindings.
  Existing untextured shaders and simulation remain unchanged.

### Added (G5 ribbons and beams)

- Bounded `render::RibbonGeometry` from explicit world-space points and a
  context-local `RibbonRenderer` using one reusable program/VAO/VBO. Joined
  variable-width RGBA strips, deterministic edge-on fallback, alpha/additive
  soft-edge blending and depth testing without depth writes. The existing
  transparent-pass GL-state guard is shared with forward particles. CPU
  geometry and real forward framebuffer tests cover limits, occlusion and replay.

- Deferred HDR ribbons: optional borrowed `FrameInputs::ribbons` (64 paths
  per frame) in the existing particle pass before bloom, using a lazily
  built depth-sampling shader variant with matching opaque jitter and
  internal pixel coordinates. Forward remains sampler-free; Low ignores
  ribbons. The native/WebGL deferred smoke covers scene occlusion, replay,
  the effect gate, bounded input and split G-buffer resize. The particle
  pass copies same-size HDR texels exactly, rather than filtering UVs;
  other copy paths retain their existing sampling.

### Changed (shader library: particles and character GLSL as files)

- The remaining GLSL literals (particle billboard/emit/integrate, character morph, pose driver, skinning, skin/eye pixel, SSSS) moved to `shaders/particles/` and `shaders/character/`, looked up with `shader::embeddedSource(name)`; the build embeds `.comp` files as well. Shader text is byte-identical except two ASCII-only comment fixes.

### Added (UI: German translation)

- `ui/i18n.hpp`: `tr()`, `setLanguage()`, `retranslate(root)` - English text is the key, German table with 42 entries (menus, panels, tabs, buttons, dialog titles, status texts). Untranslated text (user data, log lines) is left alone; retranslating is idempotent and reversible.
- The 8x8 font draws the German letters (a/o/u umlauts in both cases and sharp s): `Font::toGlyphs` maps those seven UTF-8 code points to glyph slots 1..7, composed in the Batch2D atlas from the base glyphs; every other non-ASCII code point still renders as one `?`.
- Editor: View menu entries "English" / "Deutsch" switch the language live; `--lang en|de` sets it at start. New `test_ui_i18n` (round trip, idempotence, no `?` in any German string).

### Added (editor: OS file drop)

- Files dropped onto the editor window are opened (`.fasset`) or imported (`.glb`/`.gltf`) via `EditorApp::dropFiles`, using FuhGLCore's new `Window::setDropCallback` (F53: Win32 `WM_DROPFILES`, X11 XDND, Cocoa drag destination). Guarded by `FUHGL_WINDOW_DROP_F53`, so older cores still build. `editor_smoke` covers `dropFiles`.

### Changed (documentation restructuring: topic-based docs, new README)

- `README.md` rewritten (pillars RENDER / GENERATE / SIMULATE / BUILD / CONTROL, quick start, architecture); `docs/` is now organised by topic (`getting-started`, `concepts`, `rendering`, `world`, `editor`, `tutorials`, `developer`, `project`). Former root documents moved with `git mv` semantics: `ARCHITECTURE.md` -> `docs/developer/architecture.md`, `USER_GUIDE.md` -> `docs/concepts/user-guide.md`, `DEVELOPMENT.md` -> `docs/developer/development.md`, `REQUIREMENTS.md` -> `docs/project/requirements.md`, `EDITOR*.md` -> `docs/editor/`, `docs/project/`, world feature documents -> `docs/world/`. G-numbers are kept as references in `docs/project/feature-index.md`.
- Module layering: `procedural/noise.hpp` moved to `math/noise.hpp` (namespace `fuhglgraphics::math`); `procedural/noise.hpp` stays as a forwarding header with `using` declarations, so existing code compiles unchanged. This removes the `render` -> `procedural` dependency.
- Corrected documentation claims that did not match the code (CMake minimum 3.20; MCP `sim_*` / `weather_*` / `asset_*` tools need host bindings that the shipped hosts do not provide).

### Added (module layering guard)

- `tools/check_layering.py` + `tools/layering_baseline.json`: fails when a new module-to-module include edge appears; CI step "Layering check".

### Added (12e: burnt-down trees and bushes stay as charred remnants)

- With the live simulation coupled to the `WorldStreamer`, a vegetation placement that no longer survives and stands on a burn scar (`char > 0.35`) is drawn as a charred remnant (same LOD chain, dark matte material, material ID from the batch setup) instead of vanishing; drought-withered plants still thin out. One extra `InstanceBatch` per prototype, created on first burn. `StreamStats::charredInstances`; `gl_smoke_streaming` checks it.

### Added (per-pixel rain wetness from the live sim field)

- `DeferredRenderer::wetnessFromSimField` (opt-in, default off): with a bound sim atlas (`setSimFields`) the G22/G38 wetness film, darkening and puddles use the per-cell surface-wetness channel at each pixel's world position instead of the global camera sample; outside the grid the global amount applies. Lighting and SSR share the same code (`wetness.glsl`, atlas on texture unit 29, needs 30 units). Default output is unchanged (wetness reference shots bit-identical). `gl_smoke_sim_fields` checks off = sim-independent, dry grid = no film, rained grid = darker per pixel.

### Fixed (point-light cube shadows never shadowed)

- The lighting shader compared the radial distance / far plane against the cube map's raw perspective depth (FuhGLCore's `cubeShadow`), which is always larger, so every point-light cube shadow evaluated to "lit". It now linearizes the stored depth with the face's near/far (new `uShadowNear`) and compares the distance along the face axis (`pointCubeShadow()` in `shaders/deferred/lighting/pbr.glsl`). VSM cube moments are unchanged. `gl_smoke_clusters` checks that a slab shadows the ground and that a shadow light with index 120 works on the clustered path (lights > 64).

### Changed (shader library: GLSL as files)

- The renderer's 38 GLSL blocks moved from C++ literals (`deferred_glsl.hpp`, `fx_glsl.hpp`, removed) to files under `shaders/` and are embedded at build time by `cmake/EmbedShaders.cmake` (`shader::embeddedShaders()`). Behaviour is unchanged: reference screenshots are bit-identical, all tests pass. Comments in the GLSL are ASCII-only now; `test_shader_library` checks the embedded set.

### Added (rendering 2.0: clustered lighting for glass)

- With `lighting.clusteredLights` the G45 glass pass reads the same cluster lists as the lighting pass (all point/spot lights of the pixel's cluster, the sun stays on its own term) instead of the first 8 lights. Default path unchanged. `gl_smoke_clusters` checks that a 9th light lights the glass only on the clustered path.

### Added (MCP + editor: profiler)

- MCP tool `render_graph_info` (`ToolHost::renderGraph` / `renderStats`): passes with inputs/outputs/CPU+GPU ms, execution order, resources + VRAM, temporal and cluster stats; editor **Profiler** tab (`formatProfile`). Tests: `testRenderGraphInfoTool`, smoke.

### Fixed

- `docs/images/g32_lineup_*.png` references regenerated: the body-measurement / dimorphism changes of the character pipeline PR changed the lineup renders and main's docs-screenshots check was red since (PSNR 18-26 dB); local render reproduces CI exactly.

### Added (monster references: zombie, demon, winged demon)

- `HumanMode::Demon` (+ `HumanModeParams::wings`) after the monster reference, layer by layer: tail and wing joints (rig joints), horns, muscular build on the lofted skin, pointed ears, back spines, claws, hooves, fangs, wing membranes (`Skeleton::membranes`, triangle-fan SDF over the posed joints), loose ragged shorts with belt.
- `Clothing::Pants` (bare torso, legwear to a jagged hem, belt) and `addHumanPants()` (loose skin-layer trouser tubes); the zombie look now follows its reference (dark trousers torn at mid-shin, bare torso, greener skin). Dirt stains scale with the dirt amount.
- `CharacterBakeOptions::mode` bakes fantasy modes into character assets; `character_screenshot ... monsters` renders the reference sheets; MCP `procedural_creature` takes `mode: "demon"` and `wings`.
- Warrior / vampire build changes now reach the lofted skin (`scaleLoft`); the mode floor fix only counts meshed nodes.

### Changed (body measurement sheet "Koerper_Bauanleitung")

- Human skin built 1:1 after the sheet (`src/procedural/human_sheet.cpp`, data `human_sheet_data.hpp` from `Koerper_Masse.json`): trunk = loft of the `rumpf_profil` superellipses (exponent 2.3, monotone cubic between rows, posed along the spine joints), arms/legs = round tubes from the `glieder` radius profiles, transitions (neck, trapezius, buttocks, breasts) as `TissueLayer::Skin` shapes, hands/feet from the tissue body. Replaces the muscle hull + fat offset for humans (`LoftSkin` on `Skeleton`). Joints/skeleton/muscles stay as rig and anatomy layers below. Voxel IoU 0.67/0.67 -> 0.76/0.76.
- Voxel comparison: `tools/silhouette/voxel_body.cpp` (voxelized body), `voxel_hull.py` (visual hull of the sheet views + JSON trunk, IoU / per-band volumes / slices), `voxel_fit.py` (bounded proportion fit). Fixes from it, layer by layer: blueprint chest depth and waist; shoulder joints higher, narrower, behind the centre (sheet joints within 0.2 cm), neck joint z -0.012 m; acromion, sternum top, clavicle heads and C7 placed back/lower; trapezius slope lower, upper/lower trapezius thinner, upper chest back. Shoulders were 3-4 cm too high, neck base up to 8 cm too deep; voxel IoU 0.64/0.65 -> 0.67/0.67.
- Bind pose is the rigging A-pose of the sheet: upper arm and forearm 40 deg from vertical (`kHumanArmPoseRad`); human clips start from relaxed arms (`humanArmRestPosture`, `kHumanArmRestRad`), zombies raise them from there. Arm and flank skin no longer fuse in the bind mesh. `character_screenshot ... sheet` renders the A-pose.
- Joints: ankle joint 0.047 H, knee halfway ankle-hip (sheet 0.281 H); neck and head centre moved back over the spine (head sat ~2 cm forward in profile).
- Skeleton: C7 placed just behind the neck centre (the cervical spinous processes stood out as a hump at the nape).
- Muscles: soleus ends higher and closer to the bone, thinner Achilles tendon and ankle flesh (lower leg ~0.5 cm less deep).
- Female waist blueprint 0.128 x 0.092 H.
- Female waist/flanks (skeleton -> muscles): chest blueprint 0.182 H, conical rib cage (lower ribs narrower), latissimus/latWing/serratus follow it, ilium and gluteus medius lower; hips 0.245 H. Sheet deltas: waist +2.7 -> +1.2 cm, hip line 0.985 m +2.4 -> +0.5 cm.
- Muscles: `lumbarMass` (thoracolumbar fascia / quadratus lumborum) fills the lower back; the midline no longer sinks ~6 cm above the sacrum, no step where the buttocks begin. g32 lineup references regenerated.
- Adults are 8 head heights (sheet: man 1.795 / 0.225 m, woman 1.675 / 0.21 m); upper arm 0.168 H (was 0.186 H); hip joints 0.26 x hip width off centre, knees/ankles slightly outside the hips (sheet stance); narrower, shallower waists; female hips +0.01 H; pelvis core reaches lower (crotch).
- Tools: `bauanleitung_compare.cpp/.py` (joints, trunk cross sections, limb radii vs. `Koerper_Masse.json`), `bauanleitung_overlay.py` (silhouette over the sheet's surface views); `silhouette_profile` takes the extra leg stance as 3rd argument.

### Changed (human sexual dimorphism, reference sheets)

- Adult averages per sex: larger male hands/feet; male sloping forehead, broad square chin, lower jaw angle, larger nose, thinner lips, lower straighter brows; female vertical rounded forehead, narrower tapered jaw, small rounded chin, smaller nose, fuller lips, higher arched brows, slightly larger eyes.
- Skull (anatomy): male supraorbital ridges, larger mastoids, ~90 deg gonion, lower rectangular orbits, broad mental protuberance; female rounder orbits, obtuse jaw angle, pointed chin.
- Face vs. reference comparison: painted vermilion outline with a cupid's bow (two peaks, centre notch) instead of the prim-distance band, darker/redder lips that project a little; ear lobes tucked to the head; mandible line no longer in the soft lower-face blend and the head joins the neck with a smaller radius (crisper jaw line); slimmer almond eye fissure, thin brows, slimmer nose.
- `CharacterBakeOptions::nude`; `character_screenshot <prefix> sheet` renders orthographic front/side/back A-pose sheets on white with even lighting (same scale for both sexes).

### Changed (human anatomy: feet, head)

- Foot flesh replaces the toe/heel/ankle joint blobs (heel pad, sole rays, instep, five toes); metatarsals mirror per side.
- Face layout matched to the reference heads (eyes at half head height, narrower eyes/nose/mouth, protruding lips, projecting chin); `character_screenshot <prefix> faces` head close-ups.
- Eye region: thinner, set-back lower lid (no eye bags), socket carve no wider than the lids, cheekbones lateral of the eyes; lip paint tight to the lips, shorter mouth slit, smaller lips.
- Eyeball spheres skip the zero-area pole triangles (their winding was rounding noise).
- Tissue bodies: the sculpted head is its own SDF channel without the fat offset (thinner ears/nose, smaller skull), matched against `tools/silhouette/reference_head` (`head_profile.cpp`, `head_compare.py`); slimmer neck.
### Added (editor: animation playback)

- Animation tab: clips of imported glTF assets, Play/Pause/Stop; `EditorDocument::playAnimation/pauseAnimation/stopAnimation/tickAnimation` (poses by node name, CPU + GPU skin palettes, rest pose restored on stop). Smoke test plays the glTF fixture's `spin` clip.

### Added (editor: file browser + thumbnails)

- Assets tab is a real file browser (folders, Up/Refresh, current path) with a 128 px preview: images are decoded, glb/gltf/.fasset are rendered by `editor::AssetThumbnailer` (private small renderer, cached). `EditorApp::browseTo/previewAsset/assetPath/assetIsDir`; smoke test covers navigation + thumbnails.

### Fixed

- `.fasset` projects lost all geometry on save (`"mesh": null` for every entry). Procedural meshes now keep their resolver spec (`scene::sceneToJson(scene, MeshSpecFn)`, `EditorDocument::meshSpecs_`); glTF meshes still need re-import.

### Added (rendering 2.0: temporal framework)

- `render::TemporalHistory` (`render/temporal.hpp`): the renderer's shared temporal state (frame counter, previous viewProj, history-valid flag, counted reset reasons) replacing the scattered `frameIndex_` / `prevViewProj_` resets; `DeferredRenderer::temporal()`.
- **Automatic camera-cut detection** (`DeferredRenderer::temporalConfig`: `detectCuts`, `cutDistance` 100 units, `cutAngleDeg` 75): a teleport or violent turn drops the TAA history instead of ghosting for ~1 s. Tests: `test_temporal`, `gl_smoke_temporal` (first frame after the cut == fresh renderer; ghosting without detection). Default screenshots unchanged (bit-identical) except `g28_voronoi_crystals.png`: its second shot teleports the camera, so the reference used to contain a TAA ghost of the first shot; it is now rendered from a clean history (reference regenerated).

### Added (rendering 2.0: clustered lighting)

- `render::LightClusters` (`render/light_clusters.hpp`): CPU clustered light culling (64 px tiles x 16 exponential depth slices, sphere-AABB binning, global list for directional / unbounded lights), packed into RGBA32F textures; deterministic.
- `DeferredRenderer::lighting.clusteredLights` (opt-in, default off): the lighting pass loops the lights of the pixel's cluster via `texelFetch` instead of the 64 UBO lights (up to `maxClusteredLights` = 1024 lights; GL 3.3, texture units 26..28); `clusterStats()`. The default path is unchanged (G9 screenshot bit-identical; shading moved into a shared `lightContribution`).
- Tests: `test_light_clusters` (brute-force equivalence on 4 000 samples x 301 lights, determinism, packing) and `gl_smoke_clusters` (clustered == UBO loop, max diff 0; independent of tile/slice config; 300 lights; timings). Measurements in docs/ARCHITECTURE.md 16b.

### Removed (Qt)

- **All Qt code is gone:** `tools/asset_creator/` (Qt6 asset creator, ~2 200 lines), `editor/gl_viewport_widget` (`QOpenGLWidget`), `tests/test_editor_widget.cpp`, `FuhGlGraphics.pro` / `asset_creator.pro` (qmake), the CMake option `FUHGLGRAPHICS_WITH_QT` (and its `find_package(Qt6)` / config-template dependency), the CI Qt jobs (Linux Qt matrix leg, asset creator smoke, Qt build for the glTF demo - it now uses the normal build, PNG/JPEG decode is built in since G2b). Replacement: `fuhglgraphics_editor` (Qt-free). Not ported (listed as open in docs/EDITOR.md): glTF thumbnails, animation playback, UI translations, external-process MCP client.
- `tools/asset_creator/mcp_server.py` + test moved to `tools/mcp_reference/`; `docs/editor/overview.md` replaced by `docs/EDITOR.md`.
- Editor: File -> "Export glTF (.glb)..." (`io::exportSceneGlb`).

### Added (Editor 2.0: shortcuts + asset browser)

- Editor "Console" tab (replaces the Qt chat/MCP panel): `help`, `tools`, `<tool> {json}` run through the in-process MCP catalog on the document's command stack (undoable). The external-process MCP client is dropped - external LLM clients use `fuhglgraphics_mcp_server`.
- Editor: global shortcuts Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z / Ctrl+S / Ctrl+O / Ctrl+N / Ctrl+Q (`EditorApp::handleShortcut`, via `WindowInput::onUnhandled`); undo/redo release the focused field so the inspector shows the restored value.
- Editor "Assets" tab: lists `.fasset` / `.glb` / `.gltf` under the project dir (or cwd, depth <= 3); double-click opens a scene or imports a glTF; rescanned when the project changes. Smoke test extended.

### Added (Editor 2.0: Qt-free editor app)

- `tools/editor` (`fuhglgraphics_editor`): the first Qt-free editor - Window + G41 UI + G3 renderer on top of `editor::EditorDocument`. Menu bar (File/Edit/Add/View), scene `TreeView`, `PropertyGrid` inspector (name, position/rotation(deg)/scale, light), tabs (Assets/Log), console `TextArea`, status bar. Viewport: orbit/pan/zoom, click picking, translate/rotate/scale gizmo, keys W/E/R/F/Delete. Every edit is a command (undo/redo, edit log); shapes/lights via the MCP tools; `.fasset` save/open. CLI: `fuhglgraphics_editor [project.fasset] [--screenshot out.png --frames N --select NODE]` (headless with `FUHGL_BACKEND=surfaceless`).
- `EditorDocument::resolveShape` / `bindPickData`: shapes (box/quad/sphere) keep their CPU triangles so scene tools, demo scene and opened documents are pickable.
- Test: `fuhglgraphics_editor_smoke` (label `gl_context`; skipped without GL) drives the whole editor with UI events: picking, inspector edit + undo/redo, add/delete, save/open round trip.

### Added (Editor 2.0: MenuBar, ContextMenu, TextArea)

- `ui::MenuBar` / `ui::ContextMenu` (`ui/menu.hpp`): drop-down and right-click popups on the UiRoot popup mechanism; items with action callback, shortcut hint, check marks, separators, disabled state; keyboard (Up/Down/Left/Right/Enter/Esc), hover switching between menus; `ContextMenu::openAt` clamps into the window. One menu level (no sub-menus yet).
- `ui::TextArea` (`ui/text_area.hpp`): multi-line editor / log view - caret + selection (keyboard + mouse drag), Up/Down with preferred column, Home/End/PageUp/PageDown, word jumps, clipboard (wired by `UiRoot::focus`), wheel + scrollbar indicator, UTF-8 code-point stepping; `readOnly`, `append()`, `stickToBottom`, `maxLines` for logs/chat. No undo / wrapping yet.
- G41 screenshot: menu bar with open File menu, console TextArea. Test: `test_ui_menu_textarea`.

### Added (Editor 2.0: TabView, SplitView, PropertyGrid)

- `ui::TabView` (`ui/containers.hpp`): tab bar + pages (`addPage<T>(title)`), `current` property, click + Left/Right keys, only the current page is laid out/visible.
- `ui::SplitView`: two panes with a draggable divider (horizontal/vertical, `ratio`, min sizes, resize cursor, keeps the proportion on resize); nest for docking-style layouts.
- `ui::PropertyGrid` (`ui/property_grid.hpp`): inspector = scrolling list of collapsible categories with float / int / bool / string / enum / vec3 / colour rows (keyed; `set*()` updates without callbacks and never overwrites a field being edited; clamping, number validation, `setReadOnly`).
- `ui::LineEdit::committed` now also fires when the field loses focus with a changed text (inspector style); Enter resets the baseline so it fires once.
- G41 screenshot shows the tabbed inspector and a split view. Test: `test_ui_containers`.

### Added (Editor 2.0: Qt-free editor core)

- `editor::EditorDocument` (`editor/document.hpp`): model of an editing session without Qt - scene + mesh arenas + `command::SceneEditor` (selection, undoable edits, edit log), `.fasset` new/open/save, glTF import, MCP `ToolHost`, asset cache, monotonic `revision()` / `dirty()` (front ends poll instead of Qt signals).
- `editor::GizmoOverlay` moved from `tools/asset_creator` into the library (`editor/gizmo.hpp`, Qt-free); the asset creator keeps a compatibility alias. Test: `test_editor_document`.

### Added (Editor 2.0: TreeView)

- `ui::TreeView` (`ui/tree_view.hpp`): hierarchical list with expand/collapse, single selection (`selected` = node id), keyboard (arrows, Home/End, PageUp/Down, Enter, Space) and mouse (arrow, double click), lazy children (`loadChildren`), scrollbar, O(1) `add()`/`find()` (id index, owned `unique_ptr` children: stable node addresses), only visible rows drawn (100k rows: build 3.7 ms). The G41 screenshot shows a scene tree.
- Test: `test_ui_tree_view`.

### Added (Editor 2.0 groundwork: UI <-> Window)

- `ui::WindowInput` (`ui/window_input.hpp`): attaches a `fuhgl::Window` to a `UiRoot` (mouse, wheel, keys with modifier tracking, Unicode text, resize/HiDPI pointer scale, system clipboard, hovered-widget cursor shape, `onUnhandled` hook); `toUiKey()`, `toWindowCursor()`.
- `ui::CursorKind` + `Widget::cursorKind()` (Button/Checkbox/Slider/ComboBox/ListBox: hand, LineEdit: I-beam).
- Requires FuhGLCore F52 (`FUHGL_WINDOW_TEXT_F52`, `#error` guard). Test: `test_ui_window_input`.

### Added (B4f: shader library through the asset database)

- `ShaderLibrary::attachAssets(db, prefix)`, `assets()`, `watchSource()`; lookup override dir > database > embedded; database content-hash change tracking in `pollChanges()` (hot reload of project shaders).
- `AssetDatabase::readSource()` (raw source text of a project file).
- Tests: `test_shader_library` (db layer), `gl_smoke_shader_library` (renderer hot reload from the database).

### Added (12e: simulation integration)

- `world::SimulationRuntime`: fixed-step driver (frame clamp, backlog cap, pause), weather or manual drivers, field-atlas upload, `FireComponent` node pool.
- `WorldStreamer::setSimulation()`: terrain chunks sample the live sim atlas (`simTint`); vegetation instances are re-filtered via `WorldSimulation::survives()` every `StreamParams::simVegetationInterval` steps (default 0 = off; `StreamStats::vegetationRefilters`).
- Tests: `testSimulationRuntime` (frame-split independence, cap, pause, fire nodes), GL smoke block in `gl_smoke_streaming`.

### Added (B3d: scene queries on the runtime view)

- `scene/scene_query.hpp`: `findNodes()` over the RuntimeView records (name/component/depth/subtree/AABB box/sphere filters, nearest-first sort) + path helpers.
- MCP tools `scene_find`, `scene_select` (`ToolHost::selection`), `scene_inspect`, `scene_query`; 101k nodes answer in 0.2–3 ms.

### Added (B4e: glTF materials/images/animations as derived assets)

- glTF importer v3: the derived blob gets an `FGGX` trailer (`assets/gltf_pack.hpp`) with the used decoded images (GLB-embedded included), materials, per-primitive material indices and animation clips; the mesh pack is unchanged (old readers ignore the trailer).
- `GpuAssets::requestMaterials()` / `requestAnimations()` + `GpuMaterialAsset` / `GpuAnimationAsset` (async, dedup by derived key, registry-tracked textures, reload/release/clear).

### Fixed

- Windows: `character_screenshot` uses `_putenv_s` instead of `setenv` (build error under MSVC).
- docs-screenshots: g32 lineup references (faces, humans, skinned, walk, wounds) re-rendered after the skeleton-first anatomy change (they were below the 28 dB PSNR gate).
- `gl_smoke_gpu_assets`: the reload check compared against a freed asset pointer (allocator-dependent, failed on CI); the old derived key is now stored before the reload.

### Added (streaming upload, F51)

- `ChunkMeshData::spheres`: bounding spheres of all LOD levels are computed on the worker threads; the GL thread no longer scans vertices (needs FuhGLCore `FUHGL_MESH_UPLOAD_F51`).
- `StreamParams::uploadSliceBytes` (opt-in, with `uploadBudgetMs`): sliced `glBufferSubData` upload, worst single step ~0.06 ms instead of ~1.6 ms for the largest level. Same resident set as before (test in `gl_smoke_streaming`).

### Added (skeleton-first human anatomy, work in progress — see docs/CHARACTER_PIPELINE.md)

- Humans are built from bones → muscles → fat → skin (`human_anatomy.cpp`); tissue nodes (`TissueLayer`) are non-joint nodes after `Skeleton::jointCount()`.
- `Anatomy::view` (skin / muscles / skeleton), `paintAnatomyView()`, `HumanLook::nude`, anatomy triptych mode in the screenshot example (A-pose).
- Fixed: SDF cull margin of long tissue ellipsoids (straight seams in the skin).
- Silhouette matching against reference sheets (`tools/silhouette/`): slimmer limb muscles, narrower latissimus/serratus, flatter belly and back, smaller buttocks/hip fat, adult leg length 0.52 H; anatomy triptych in the reference A-pose.
- Open: torso shape, hip/thigh transition, hands/feet, ears.

### Added (character pipeline, step 4 — see docs/CHARACTER_PIPELINE.md)

- `character/character_ssss.hpp`: separable screen-space subsurface scattering (sum-of-Gaussians skin profile kernel, depth/normal/non-skin aware 1D passes, GLSL + CPU reference) and the character LOD controller (distance bands with hysteresis, screen-size feature gating, vertex budget, SSSS pass skipping).
- Skin/eye/hair pixel shaders write the scatter width in the diffuse alpha and the world normal to a third target.
- `examples/character_screenshot`: SSSS passes and the LOD controller; with/without SSSS portraits.

### Changed (proportion sheet as the ideal, eyes, ears)

- The frontal thirds sheet is now the reference ideal: brows +0.111, eyes +0.033, nose base -0.172, mouth line -0.298 head heights; interpupillary 0.30, mouth width 0.25.
- Fixed: the eyeball meshes had inward winding and were back-face culled, so the coarse painted body eye showed instead of the eye shader. Eyeball radius 1.08 x the eye node; finer tessellation; test for outward winding.
- Almond eye fissure as a `SkeletonNode::lateCarve` (cut after the lids are united, before the eyeballs): wide opening with lid margins; larger visible iris (0.58), smaller pupil, weaker amber pupillary zone; darker, fuller brows.
- Ears ~22 % smaller and close to the head (stand-off ~12°), round attached lobe; slimmer nose; women's lower face tapers to the chin; full lips; portraits rendered frontally.

### Changed (frontal proportion sheet)

- Vertical layout = 60 % photo measurements + 40 % a frontal thirds sheet (its eyes sit higher than in all photos and the classical canon, so it is not taken alone): brows +0.084, eyes +0.008, nose base -0.197, mouth line -0.307 head heights; interpupillary distance 0.29, mouth width 0.24.
- Upper lid covers the top of the iris, slimmer nose tip and wings, neck narrower than the jaw (visible jaw line).

### Added / Changed (head region at fine resolution)

- `refineHeadRegion()` / `stitchRegionMesh()`: the head is meshed separately at ~1.2 mm (LOD0) / ~2 mm (LOD1) and stitched into the body along a neck plane (exact clipping + zipper, closed 2-manifold); `CharacterBakeOptions::headResolutions`.
- `procedural::sampleFieldAdaptive()`: narrow-band, multi-threaded field sampling for marching cubes (identical mesh, ~3x faster); used by `extractSurface()`.
- `SkeletonNode::structural`: unlinked nodes that stay body volumes (not overlays).
- Human heads: no head->child link capsules (they put a half-head-height sphere into every head: egg shape, cheek crease lines), `faceMass` volume, distance-weighted overlay blending, anatomical mouth (tubercle, tapering lips, mouth slit), auricle with helix/scapha/lobe/concha standing off the head, linked nose wings; tapered, thinner strand hair (4200/2000/800 strands).

### Changed (more photo references: profiles, passport photo)

- Ears on the measured skull side (ray-marched, they were buried in the wider skull), top at the brow line and lobe at the nose base (front and profile photos); jaw angle below / slightly in front of the ear lobe.
- Closed mouth line at 0.775 of hairline..chin (-0.315 head heights), mouth width ~0.85 x interpupillary distance, less lip protrusion; lid fissure ~0.42 x eyeball diameter; cheek apple halfway between eye and nose base (it pushed the lower lid up).
- Hair: receding temples on adult men (paint + strand roots), short styles with short back/sides and a longer swept-back top, thinner short-hair ribbons.
- `examples/character_screenshot` also writes a male portrait.

### Changed (face proportions from photo measurements)

- Vertical face layout measured on photos of adults (hairline..chin = 0..1: brows 0.31, eyes 0.40, nose base 0.65, mouth line 0.75): brows +0.07, eyes 0.0, nose base -0.21, mouth line -0.30 head heights; hairline +0.30 (paint + strand roots).
- Interpupillary distance 0.28, nose wings ~0.16, mouth ~0.2, jaw ~0.46 head heights; face paint (brows, under-eye shade, crow's feet, blush) follows the eye/brow nodes; the face probe uses the final blend radii (lips no longer sink into the soft lower face).

### Changed (human heads + hair)

- Face layout by real proportions: nose base ~1/3 and mouth line ~1/2 of the way from the eyes to the chin (mouth was too high), slender nasal dorsum with a small tip and set-back wings (was bulbous), face frame pitched up 0.12 rad, projecting chin.
- Skull: no neck->head taper capsule (chin and neck formed a cone; the neck column now ends at the skull base), shorter skull ellipsoid + occiput/forehead/cheekbone/jaw-line/maxilla volumes, adult breadth 0.66 / length 0.92 head heights (was a ball/egg), thicker neck, larger eyeballs, cheek fat moved up.
- Hair: `HumanBlueprint::strandHair` replaces the sculpted hair cap with a scalp layer; character assets append `generateHair` strand locks per LOD (3000/1600/700/0/0, wider clumped ribbons, rigid under body morphs), shaded with a Kajiya-Kay two-highlight hair model; strands fall closer to the head, child roots collide with the scalp, eyes/brows kept free.

### Added (character pipeline, step 3 — see docs/CHARACTER_PIPELINE.md)

- `character/character_shading.hpp`: skin pixel shader (triplanar detail normals with distance/mip fade, zone-rotated wrinkle maps driven by expression weights, cavity/AO specular occlusion, dual-lobe GGX, thin-part translucency) and eye pixel shader (cornea refraction, iris POM, clear coat, limbus, tearline AO, zombie milkiness), LOD permutations, std140 uniform mirrors, skin/eye submesh split, CPU mirrors of the BRDF and iris refraction.
- `character/character_textures.hpp`: procedural tileable pore / wrinkle normal maps, iris albedo + height, mip chains, BC4/BC5/BC7 (mode 6) encoders + decoders.
- Bake: per-vertex wrinkle zone masks, cavity, SDF AO, translucency, roughness offset; dedicated eyeball meshes per LOD; eye geometry and crease directions in the materials. VS outputs bind-space position/normal and skin rotation.
- Changed: generated assets no longer list 4K albedo/normal/cavity atlas descriptors (no unique UVs); `CharacterBakeOptions::textureSize` now sizes the tiling maps (default 512).

### Added (character pipeline, step 2 — see docs/CHARACTER_PIPELINE.md)

- `character/character_skinning.hpp`: dual quaternion skinning vertex shader with pose-space correctives (GLSL 4.30, LBS fallback for far LODs), PSD driver compute shader (bone-vector dot products), exact CPU models, 32-byte skin vertex stream, corrective/body-morph GPU packing.
- Corrective bake (humans: elbow/knee/shoulder flex + abduction/hip per side, biceps bulge; creatures: every knee/elbow) against the posed anatomy SDF; `PoseDriver` gains name + sculpted local rotation; `CharacterBakeOptions::correctives`.
- Test `fuhglgraphics_character_shaders` (label "shader"): offline GLSL compile when glslangValidator is installed.

### Added (character pipeline, step 1 — see docs/CHARACTER_PIPELINE.md)

- `character/character_asset.hpp`: realtime character asset (SoA/aligned streams, unorm16 skin, target-major dense/sparse morph deltas, skeleton with inverse bind matrices + dual quaternions, linear joint regressor, PSD driver layout, BC7/BC5 material descriptors, LOD feature bits, clips).
- `character/character_morph.hpp`: SIMD blendshape morphing (SSE2/AVX2+FMA/NEON), vertex-major half-float GPU packing + GLSL 4.30 compute shader (+ CPU emulation), joint retargeting (`J = J_base + Σ w ΔJ`), retargeted clip sampling, LBS/DQ skinning palette.
- `character/character_bake.hpp`: `bakeHumanCharacter` / `bakeCreatureCharacter` (5 LODs, body/face/expression/zombie-decay targets on one topology via skeleton transfer + SDF projection; clips idle/walk/run, zombies idle/walk/attack with raised arms as animation instead of bind pose).
- `procedural::AnatomyField`: reusable anatomy SDF evaluator (noise tables built once, tetrahedral gradient).
- Tests `tests/test_character.cpp`.

### Added (C5b — instanced house prototypes, opt-in)

- `StreamParams::instancedHouses`: pooled city houses are drawn as culled LOD instance batches
  per (house prototype, part) instead of baked chunk meshes (batch keys `houseProtoKey()`).
  Test world: chunk meshes 525 → 133, chunk GPU geometry 87.8 → 28.9 MiB. Needs C5 pools;
  unpooled houses and landmarks stay baked. Streamer `protoPlacements_` is now a map.

### Added (G32 — human fantasy modes: robot, warrior, vampire)

- `HumanModeParams { mode, strength, seed, boneArmor, exposedMechanics }` +
  `HumanMode { Normal, Robot, Warrior, Vampire }` in `procedural/humangen.hpp`: four transforms
  that replace the same stages the zombie mode replaces — `modeSkeleton` (robot: upright rigid
  build, flat actuator housings at the joints, no hair; warrior: broader shoulders, +15 % limb
  radii, appended bone plates for shoulder/forearm/shin; vampire: longer limbs and neck, high
  cheekbones, pointed ears, fangs, feet kept on the floor), `modeAnatomy` (hard machined shell vs
  crisp muscle grooves vs thin sinewy layers), `modeLook` (armor plating with seam lines and
  exposed actuators vs bare scarred skin vs alabaster skin with visible veins; new
  `Clothing::None` for the bare study) and `modeGait` (stiff/precise, heavy, gliding).
  `strength` 0 is a plain human. MCP `procedural_creature` (`preset: "human"`) gained
  `mode` + `modeStrength`. Unit test `testHumanModes`.
- Fixed: the beard mask in `paintHuman()` had no head-local bound and painted the whole front of
  the body in hair color once skin was visible (previously hidden by clothing).

### Added (C5 — city house pools, opt-in)

- `WorldGenParams::cityHouseVariants` (default 0 = unchanged): city houses share quantized
  prototype meshes (`GeneratedWorld::housePrototypes`, `PlacedMesh::housePrototype`,
  `GeneratedWorld::houseOf()`). 240 m city: 462 → 108 MiB, 5.3 → 1.7 s generation
  (`cityHouseVariants = 1`). Resolved by streaming, MCP `procedural_worldgen`
  (`cityHouseVariants`) and `worldgen_screenshot` (`--city-house-variants`).

### Added (B4d — asset browser MCP tools)

- `asset_list`, `asset_info`, `asset_import` over `ToolHost::assets` (AssetDatabase): list/filter,
  detail with dependencies/dependents, incremental scan + import. Qt-free.

### Added (B4c — PNG/JPEG textures in the asset database)

- `.png`/`.jpg`/`.jpeg` importer (v1): decodes via `io::decodeImage` into the `FGGT` RGBA8
  derived format (`assets::packTextureRGBA8`); `GpuAssets::requestTexture()` works on image
  sources directly. Raw `FGGT` sources pass through. Docs: stale B4b "images not decoded" note fixed.

### Added (B3c — runtime view change tracking)

- Opt-in incremental `RuntimeView::update()` via `Scene::setChangeTracking(true)` and
  `Node::touch()` / `markContentChanged()` (revision stamp). Default off: behaviour and
  output unchanged. Idle frame O(1); one moving leaf at 100k nodes 0.66 ms vs 31.8 ms full.
  `touch()` wired into scene/terrain commands, animation playback and deserialization.

### Changed (A5 — full frame render graph)

- `reflection`, `shadows` and `gbuffer` are self-targeted passes of the render graph
  (FuhGLCore F50 `setPassSelfTargeted()` + stable `resolvePassOrder()`), executed, culled and
  timed together with the post chain; `render()` shrank by the three inlined blocks
  (`renderShadows()`, `renderGBufferPass()`, per-frame inputs in `frame_`). Images are
  byte-identical (7 reference scenes), profiler scopes unchanged, `postGraphInfo()` ==
  `frameGraphInfo()` (whole frame). Requires FuhGLCore with F50 (`#error` otherwise).

### Added (G2b — PNG/JPEG decoding in the core; glTF textures without Qt)

- `io/inflate.hpp` — one-shot DEFLATE (RFC 1951) + zlib (RFC 1950) decompressor:
  stored/fixed/dynamic Huffman blocks, overlapping back-references, FCHECK + Adler-32
  validation, FDICT rejected, explicit output limit as the decompression-bomb guard.
- `io/png.hpp` — PNG decoder for the whole colour-type/bit-depth matrix glTF exporters
  emit: gray/RGB/palette/gray+alpha/RGBA at 1/2/4/8/16 bit (16-bit samples reduced to the
  high byte), all five row filters, tRNS as palette alpha or colour key, CRC-validated
  chunks, unknown *critical* chunks and Adam7 rejected with a message instead of a wrong
  image.
- `io/jpeg.hpp` — baseline/extended-sequential JPEG: Huffman + float separable IDCT,
  8/16-bit quantisation tables, 1 or 3 components, any H/V sampling factors (4:4:4 / 4:2:2
  / 4:2:0 / 4:1:1), restart intervals, JFIF APP0 and the Adobe APP14 transform (0 = RGB,
  1 = YCbCr). Progressive (SOF2), arithmetic coding, 12-bit precision and CMYK/YCCK are
  rejected explicitly. The IDCT basis is built through `dmath::cos`, so a decoded image is
  bit-identical on every platform.
- `io/image.hpp` — `ImageData` (RGBA8, top-down, the one layout the renderer consumes),
  `sniffImageFormat()` (magic bytes, not the file extension or glTF `mimeType`) and
  `decodeImage()` as the single entry point; both decoders are pure CPU, need no GL context
  and report `bool` + reason instead of throwing.
- `GltfAsset::decodeImage` no longer needs Qt: the `QImage` branch is gone, glTF textures
  now decode in every build (including `FUHGLGRAPHICS_WITH_QT=OFF`), and an undecodable
  image logs the decoder's reason and falls back to the material's color factors as before.
- `tests/test_io_image.cpp` (≈ 1 800 checks) covers the inflate matrix (stored/fixed/
  dynamic blocks, output limit, corrupt Adler-32, truncated input), the PNG matrix (every
  colour type and bit depth, all five filters, palette tRNS, gray/RGB/16-bit colour keys,
  CRC damage, rejected interlace) and the JPEG path against fixtures written by independent
  encoders (libjpeg via Pillow, zlib level 9): flat 4:4:4 to ±1 LSB, 4:2:0 gradient and a
  grayscale ramp to ±3 LSB on reference sample tables, progressive/damaged input rejected.
  All fixtures are generated (REQUIREMENTS N7) — `tests/png_fixture.hpp` encodes PNGs with
  stored DEFLATE blocks and the expected RGBA8 expansion, so no third-party asset is
  vendored.
- Measured on the sandbox x86-64 (GCC 14, `-O2`, 1024×1024, 20 runs each): PNG RGB8
  from 1.4 MB of zlib data 64.8 ms (16.2 MPix/s), PNG RGBA8 71.9 ms (14.6 MPix/s), JPEG
  4:2:0 q85 65.1 ms (16.1 MPix/s) — a load-time cost per texture, and the reason the
  decoders stay one-shot and allocation-light.

### Fixed (P3b — cross-machine world determinism: `std::hypot` **and** FMA-contracted header code)

- CI on #84 exposed that the P3 wiring was incomplete: the golden world hash failed on
  Linux **and** macOS while the machine that pinned it passed, and one rock sat on a road.
  Two separate holes:
  - the generator sources still called `std::hypot` (64 sites) and `std::cosh` (3 sites,
    bridge catenary). `hypot` is not correctly rounded and its last bits differ per libm
    (glibc rewrote it, macOS differs). `dmath::hypot` (scaled `sqrt`, overflow-safe) +
    `dmath::cosh` (on `dmath::exp`) close it; `weather.cpp` (sun/moon path, wetness lag)
    is converted too, so the 12c bit-identical continuation holds across machines as well.
  - the per-source `-ffp-contract=off` list could not work: `dmath` and the noise are
    header-inline, so every TU emits its own weak copy and the **linker** picks one per
    program. TUs outside the list (`mcp/tool_catalog_procedural`, `world/streaming`,
    `scene/*`, `render/*` …) were still contracted, and on an FMA-capable target (Apple
    arm64, Ubuntu's x86-64-v3, `-march=native`) the picked copy kept one rounding per
    multiply-add: the terrain's `simplex2` came out 1 ulp off, the erosion amplified it
    into a different layout (different rock/clutter counts, worldgen shots at 8–23 dB
    PSNR) — while the *quantized* terrain hash still matched. Now
    `add_compile_options(-ffp-contract=off)` covers the whole tree, and
    `#pragma fp_contract(off)` in `deterministic.hpp` + `procedural/noise.hpp` covers MSVC.
- Golden hash re-pinned (quantized `9777cdc95ce294fa` unchanged, exact `5cd60b4ae6164c28` →
  `226d377ce411262f`) — the deterministic instances land inside the quantization, so the
  generated *content* is unchanged and only the last bits moved. The test now prints its
  actual hash **and the exact hash after every stage**, so a platform failure names both the
  value and the stage to look at.
- Vegetation/rock scatter refuses carriageway cells outright
  (`GeneratedWorld::kVegetationRoadMaskLimit`, shared with the test) instead of only
  thinning the density — "no tree/rock on the road" is now a structural invariant.
- Verified with two compilers instead of assumed: GCC 14 (x86-64 baseline, no FMA) and
  clang 22 on an FMA-capable native target (which reproduces the macOS CI hash before the
  fix) now agree on the exact hash of *every* pipeline stage and on the golden hash; Release
  == Debug as well, 7 584 331 checks green. The PSNR references are re-rendered from the CI
  artifact of this change.

### Added (13g — material + effect command sets)

- `command/scene_commands.hpp` grew the material/effect command sets (the editor
  inspector and the MCP tools share them):
  - `SetMaterialCommand`: one MeshEntry's material fields (albedo/metallic/roughness/ao/
    emissive, any subset) — old values captured at construction, undo restores them;
  - `SetEffectEnabledCommand`: one effect on a node's effect stack — undo restores the
    previous enabled state;
  - `SetEffectParamCommand`: one EffectParams field by name (the public
    `scene::setEffectParam` mapping) — the old value captured via `effectParamToJson`,
    undo writes it back, unknown names are rejected at construction.
  All three serialize to the JSON replay format (`setMaterial`/`setEffectEnabled`/
  `setEffectParam` records) and `createSceneCommand()` rebuilds them.
- MCP tools: `scene_set_material` (out-of-range mesh index is an error, not a clamp),
  `scene_set_effect`, `scene_set_effect_param` — undoable when the host has a command
  stack, direct mutation without (backwards compatible). Cost: the command stack's own
  ~3.6 µs/execute (measured 13b), no additional overhead per command type.
- Tests: `testMaterialEffectTools` (subset semantics, undo/redo round trips, out-of-range
  and unknown-name errors, per-node effect toggle distinct from the global root stack).

### Added (13f — terrain command set + MCP terrain tools)

- `command/terrain_commands.hpp`: `TerrainBrushCommand` — brush edits on a
  `TerrainComponent` heightmap as undoable commands (modes raise/lower/flatten/set,
  disc brush with falloff exponent over node-local CENTERED coordinates like
  `heightAt`). The affected region's OLD heights are captured at construction (the
  gizmo-drag flow: mutate live, then push); undo restores them bit-identically.
  `rebuildLod()` re-uploads the meshes best-effort — guarded by `gl::isInitialized()`
  (the vao bind is unguarded in FuhGLCore; without a context the CPU heightmap stays
  correct and a later rebuild picks the edit up).
- MCP tools: `terrain_query` (grid info + height probe, subtree search for the
  component) and `terrain_brush` (undoable through the host's command stack; direct
  apply without).
- Measured: brush capture+apply on a 129×129 heightmap (r=8, no GL rebuild) 4.0 µs/op —
  interactive; the LOD rebuild (GL upload) comes on top when a context exists.
- Tests: `runTerrainCommandTests` (raise/flatten/undo bit-identical/redo, stacked
  brushes in reverse order, off-map brush rejected, heightAt consistency) +
  `testTerrainTools` (query + undoable brush via `command_undo`/`command_redo`,
  unknown-mode/off-map errors).

### Added (13e — world-state tools + undoable world generation)

- `sim_save` / `sim_load`: the 12c FGWS world-state files (simulation + weather, the
  world itself is regenerated from seed + params and hash-verified) over MCP. `sim_load`
  through a command stack is **undoable** — the pre-load state is kept as an in-memory
  blob (the 12c `serialize`/`deserialize`) and restored on undo.
- **`GenerateWorldCommand`** (13e): `procedural_worldgen` with `attach` runs generation +
  attach as ONE undoable command when the host has a stack — the attach logic lives in
  the shared `attachGeneratedWorld()` (direct path unchanged). Undo detaches the whole
  world subtree keeping it alive; redo re-attaches it unchanged; the command log records
  the edit. Not JSON-serializable yet (full-params replay record: TODO).
- Measured (landscape 17×17 test world): generation + attach 63.4 ms, undo **0.001 ms**,
  redo **0.000 ms** — undo/redo is an O(subtree) detach/attach, ~4 orders of magnitude
  below regeneration; and with the dmath layer a RE-generation would be bit-identical
  anyway.
- Tests: `testWorldCommandTools` (save/step/load round trip with hash + step-count
  identity, undoable load through the stack, attach/undo/redo of the world subtree,
  same-params determinism of the world hash across two hosts).

### Added (13d — MCP simulation + weather API on the command seam)

- New MCP tools over `ToolHost::simulation` / `ToolHost::weather`:
  - query: `sim_stats` (aggregates + state hash + paused), `sim_get_cell` (field values at
    a world position via the new read-only `WorldSimulation::fieldAt()`), `weather_get`
    (target type, transitioning, time of day, live parameters);
  - control: `sim_set_params` (any SimParams subset — **undoable** through the command
    stack, the before-state is captured), `sim_step` (1..1000 fixed steps; drivers default
    to the bound weather via `SimInputs::fromWeather`, arguments override), `sim_ignite`,
    `sim_pause` (new `WorldSimulation::setPaused()` — step() ignores calls while paused),
    `weather_set` (params subset + optional type transition — **undoable**).
- `AI -> MCP -> Command -> Validation -> Engine`: parameter and weather edits through the
  stack get undo/redo/audit-log/replay for free; without a bound stack the tools mutate
  directly (backwards compatible). `sim_step`/`sim_ignite` are deliberately not undoable
  (dynamic state) — documented in the tool descriptions.
- Tests: `testSimWeatherTools` (clean refusal without a binding, stats/cell query,
  undoable parameter + weather changes through the stack, pause gates `sim_step`,
  ignition bool contract, unknown type error).

### Changed (17 — world pipeline wired to the deterministic math layer) ⚠ world hashes changed

- The world pipeline sources now route ALL transcendentals through the `dmath::` layer
  (no libm in the result bits): `worldgen.cpp`, `roadgen.cpp`, `citygen.cpp`, `house.cpp`,
  `landmarks.cpp`, `clutter.cpp`, `lifegen.cpp`, `vegetation.cpp`, `grass.cpp`,
  `bridgegen.cpp`, `building_materials.cpp`, `ambient_life.cpp`, `lsystem.cpp`, `sdf.cpp`,
  `world/simulation.cpp` — ~95 call sites in 15 files. The tree compiles with
  `-ffp-contract=off` (GNU/Clang; MSVC via `#pragma fp_contract(off)` in the headers — see
  P3b above, which closed the remaining `std::hypot`/`std::cosh` and FMA-copy gaps), so the
  same seed + parameters produce the same world on every machine/compiler — the CI ≠ local
  divergence (§10) is fixed at the source.
- **The world hashes changed** (every world generated by earlier builds differs from the
  same seed now — the content is still valid, the values are just a different, now
  deterministic sample). Procedural reference shots (landscape/worldgen/vegetation/…)
  must be re-rendered once by CI. Sim state files (12c) stay compatible (values, not
  hashes).
- `test_worldgen_determinism` pins the **golden world hash** for its fixed landscape
  parameters (quantized `9777cdc95ce294fa`, exact `226d377ce411262f` — see P3b): any machine where
  generation would diverge fails the test, and the stage report names the first diverging
  stage.
- Not yet wired: the creature asset generators (`creaturegen`/`humangen`/`hairgen`/
  `creature`/`creature_rig`, 43 sites — asset-level, not part of the world hash).
- Measured: `generateWorld` landscape 65×65: 65.9 → 62.3 ms/run (-O2) — no regression;
  the glibc dispatch cost disappears and transcendentals are not the generation
  bottleneck.

### Added (13c — SceneEditor, the Qt-free editor core layer)

- `command/scene_editor.hpp`: `SceneEditor` — one editing session over a scene graph:
  selection by lazy name path (undo-safe, no dangling node pointers), create/delete/
  transform operations all through the command stack, `replayLog()` (the currently
  applied commands as JSON replay records; non-serializable commands skipped) and
  `replay()` (records back through the stack). The editor/MCP/AI share this one edit
  path; the core stays Qt-free.
- `CreateNodeCommand` grew an initial-TRS variant: creation + transform are ONE undoable
  command; the record carries `t`/`r`/`s` and `createSceneCommand()` parses them.
- Selection semantics: deleting a subtree clears the selection when the selected path
  points inside it (exact match or descendant prefix); a cleared selection is the scene
  root; after an undo it stays cleared.
- Tests: `test_scene_editor` (create/select/undo/redo with node identity + TRS restore,
  ancestor/sibling/nonexistent delete selection semantics, replayLog round trip into a
  fresh scene + replay determinism, non-serializable commands skipped, error path keeps
  the applied prefix).
- Measured: 3.69 µs createNode / 3.21 µs setTransform through the editor (200k ops,
  -O2) — the command stack's own cost dominates; editor bookkeeping is noise.
- Repo hygiene: the files existed since ae1f585 but were not compiled (missing
  `replayLog()`, missing TRS constructor) — now built, tested and registered.

### Added (13b — MCP scene tools over the command system)

- `ToolHost::commands` (opt-in `command::CommandStack*`): when bound, the scene mutation
  tools (`scene_add_node`, `scene_remove_node`, `scene_set_trs`, `scene_add_shape`,
  `scene_add_light`) execute through undoable commands — the
  `AI -> MCP -> Command -> Engine` seam; null keeps the previous direct mutation
  (backwards compatible).
- New tools `command_undo` / `command_redo` / `command_log`: undo/redo over the host's
  stack and the recent audit trail (sequence, command, action, ok, err) — the AI sees and
  can revert exactly what it changed.
- Node addressing stays by name (first match); the commands capture name paths for the
  JSON replay, so MCP edit sessions are reproducible (`replaySceneCommands`).
- Tests: `testCommandBackedSceneTools` (undo/redo round trips incl. subtree
  preservation, subset TRS semantics, no-stack backwards compatibility, determinism:
  same tool-call sequence on two fresh scenes -> identical command logs + trees).
- Measured: `scene_add_node` via `callTool` 0.59 us direct vs 3.62 us with the command
  stack (20k calls, -O2) — the overhead is the stack itself (matches the 3.3 us/command
  of 13a); edit-time only, no per-frame render cost.

### Added (P3 — deterministic math layer)

- `math/deterministic.hpp`: the `fuhglgraphics::math::dmath` namespace — bit-identical
  transcendentals (`sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `exp`, `log`,
  `pow`, `sqrt` + `bitsOf`/`fromBits`), header-only, pure CPU, no GL. Every function:
  argument reduction to a small interval (IEEE-exact `fmod`/`frexp`/`ldexp`/`floor`),
  a fixed-order Horner polynomial in float, exact reconstruction. No libm contributes
  to the result bits — glibc's CPU-dispatched implementations were the documented source
  of CI ≠ local world divergence (ARCHITECTURE.md §10). Accuracy: sin/cos ~2e-7,
  tan ~2e-7 relative (pole branch via `cot(pi/2 - a)` with a double-precision pi/2
  subtraction), exp/log ~1e-7, pow a few 1e-6. Cross-compiler bit-identity additionally
  needs `-ffp-contract=off` (FMA contraction would change bits per compiler).
- Tests: `test_math_deterministic` (accuracy vs libm ~1e-6 on the same machine,
  identities, edge cases, monotonicity, bit-stable repeats) and
  `test_worldgen_determinism` (same seed ⇒ bitwise-identical heightmap/splatmap + equal
  per-stage world hashes, seed change ⇒ different hash) in the `fuhglgraphics_tests`
  aggregate.
- Measured (2M calls, -O2, single thread): dmath is 1.1–3.5x slower than glibc's libm
  (sin 9.8 ns, exp 11.5 ns, log 5.6 ns, pow 20.5 ns, atan 7.3 ns per call) — generation-
  time cost, acceptable for the determinism guarantee; the sinks of the benchmark agree
  with libm to 7 digits as a cross-check.
- Not yet wired: the worldgen/world/simulation call sites still use `std::` transcendentals
  (~180 sites in 21 files); wiring them changes world hashes (world version bump + reference
  shot re-render) and is the next Phase 17 step.

### Added (Phase 13a — command system core)

- `command::Command` / `command::LambdaCommand` / `command::CommandStack`
  (`command/command.hpp`): the Qt-free core command system — validate → execute → push,
  undo/redo with redo-tail truncation, bounded undo depth, bounded log (LogEntry with
  sequence/command/action/ok/err). All editor/MCP/AI state changes go through commands
  (AI → MCP → Command → Engine).
- `command/scene_commands.hpp`: scene-graph command set — `CreateNodeCommand`,
  `DeleteNodeCommand` (the deleted subtree stays alive inside the command; undo restores
  it unchanged), `SetTransformCommand` (before-state capture at construction + a
  drag-start constructor for the gizmo-drag flow).
- JSON replay format: commands serialize via `toJson()`; `createSceneCommand()` rebuilds
  from a record (node addressing by name path) and `replaySceneCommands()` replays a
  record list — the record list is the reproducible edit log.
- Tests: `tests/test_command.cpp` (stack semantics, validation gate, depth limit, log
  bound, subtree preservation, gizmo-drag flow, replay determinism, error indexing).
- Measured: 3.3 µs per execute/undo/redo (1M ops, LambdaCommand worst case) — edit-time
  only, no per-frame render cost.

### Added (12d — live simulation fields on the GPU)

- `gpu::SimFieldTexture` (`gpu/sim_fields.hpp`): one RGBA16F atlas over the
  `WorldSimulation` cell grid (moisture, surface wetness, vegetation, char), re-uploaded
  (sub-image) when the simulation advanced — 90 µs CPU / 128 KiB per upload on the 128²
  reference grid.
- The G-buffer pass samples the atlas for opt-in items (`MeshEntry::simTint`,
  `DeferredRenderer::setSimFields()`), applying the same drought/burn-scar tint as
  `WorldSimulation::surfaceTint()` in-shader — burn scars/drought render live instead of
  baked per shot.
- `worldgen_screenshot --live-sim`: the wildfire shot steps the simulation during the
  warmup frames and samples the atlas live (deterministic).
- Tests: `test_sim_fields` (packing, interleaving, determinism) +
  `gl_smoke_sim_fields` (pristine vs. burnt frame darker, no GL error).

### Added (C4 — streaming cities)

- `StreamParams::streamCities` (opt-in): the cities (`GeneratedWorld::cities`) use the same
  chunk streaming pipeline as terrain/vegetation/props/buildings instead of attaching at
  once.
- `prepareCityChunks()` cuts all cities into per-chunk parts once at streamer setup
  (slabs by triangle centroid, placed objects by position); read-only afterwards, shared
  with the worker threads via `shared_ptr`.
- `ChunkMeshKind` 12 → 17 (`CityGround`, `CityRoads`, `CityPavements`, `CityDistricts`,
  `CityWalls`); `ChunkMeshData` carries `city`/`cityBuilding` tags; `EntrySetup` grew to
  `(entry, kind, building, city, cityBuilding)`.
- Tests: `testCityStreaming` (preservation, determinism, tagged builds) + updated
  `gl_smoke_streaming`.

### Added (12c — simulation serialization)

- `io/binary.hpp`: `BlobWriter`/`BlobReader` — little-endian, bounds-checked blob I/O with
  FNV-1a integrity checksums, shared by the engine's versioned binary formats (mesh_pack
  refactored onto it).
- `WorldSimulation::serialize()/deserialize()` ("FGSIM"): params, grid, static + dynamic
  fields, step/counters, trailing checksum — the restored simulation evolves bit-identically
  (randomness derives from seed/step/cell).
- `WeatherSystem::serialize()/deserialize()` ("FGWX"): params + blend, sky time,
  auto-advance, lightning state and the splitmix RNG state — bit-identical continuation.
- `saveWorldState()/loadWorldState()` ("FGWS"): simulation + weather in one reproducible
  file; corrupt files are rejected (checksums) and modify neither object.
- Tests `test_world_simulation.cpp::testSerialization` (roundtrip, continuation identity,
  corruption rejection, file container).

### Added (B4b — GPU asset pipeline)

- `assets/mesh_pack.hpp`: the binary derived formats of the GPU asset pipeline (pure,
  unit-tested) — mesh pack `"FGGM"` (packed `MeshData` primitives) and raw RGBA8 texture
  `"FGGT"`.
- glTF importer **v2**: the derived data of `.gltf`/`.glb` is now the packed geometry
  instead of a source pass-through (old entries invalidated, one-time re-import); external
  buffer/image URIs remain tracked dependencies. glTF images are not decoded yet (Qt-free
  decoder comes with the editor roadmap's PNG/JPEG step).
- `gpu/gpu_assets.hpp`: `GpuAssets` — derived → GPU stage: `requestMeshes`/`requestTexture`
  (resident object or async load), `update()` completes loads on the GL thread, **dedup by
  derived key** (identical derived data shares the GL meshes), `release`/`clear`,
  `reloadIfChanged` recreates only when the derived key changed, `stats()`, registry
  tracking (Geometry bytes + per-texture `TrackedResource` records).
- Tests `test_gpu_assets.cpp` (formats + bookkeeping without GL) and
  `gl_smoke_gpu_assets.cpp` (async create, dedup, reload, registry, GL-error-free).

### Added (B3b — runtime scene view)

- `scene/runtime_view.hpp`: `RuntimeView` — flat pre-order linearization of the scene graph
  (node pointer, parent index, depth, world matrix per record), rebuilt when the graph
  structure changes (new global `scene::graphStamp()`, bumped by every node/component
  add/remove) and updated linearly per frame: pre-order world matrices, reverse pre-order
  world AABBs — identical values to the former recursive `Node::updateWorld()` (removed;
  the flat view is the single implementation).
- `Scene::fillFrame()` walks the flat records instead of recursing through the node tree
  (culled subtrees are skipped by depth; camera search is a flat scan; output unchanged).
  `Scene::runtimeView()` exposes the records for tests and future GPU-culling consumers.
- Measured (Release, this container): 100 000 nodes — update 5.9–7.9 ms, fill 9.1–14.8 ms.
- Tests: deep-chain matrix/AABB equivalence, structure-stamp invalidation, frustum-culling
  parity, printed 100k-node measurement (`tests/test_scene_runtime.cpp`).

### Added (A5 step 1 — whole-frame render graph introspection)

- `DeferredRenderer::frameGraphInfo()`: the whole-frame snapshot — the pre-graph passes
  (reflection → `refl`, shadows → `shadowMaps`, gbuffer reads `shadowMaps` and writes the
  G-buffer textures) merged in front of the post chain with one combined execution order
  and per-pass timing from the profiler scopes. The reflection → water dependency is now
  declared in the post graph itself (`water` reads the `refl` external). `postGraphInfo()`
  is unchanged; the editor's RenderGraph panel and the future MCP `render_graph` tool can
  switch to `frameGraphInfo()`.
- `tests/gl_smoke_profiler.cpp`: asserts the frame snapshot (references, order
  shadows → gbuffer → lighting → present, ran flags); `test_profiler.cpp`: empty frame
  graph for a renderer that was never created.

### Added (status audit — see docs/ARCHITECTURE.md §0)

- `docs/ARCHITECTURE.md` gains a consolidated system status matrix (DONE / PARTIAL / TODO /
  DEFERRED / EXPERIMENTAL over the whole engine), the dependency graph between the open
  points, the measured performance bottlenecks and the technical-debt list.
- `docs/WORLD_STREAMING.md` documents the C3a/C3c opt-ins (`uploadBudgetMs`, `cacheBytes`,
  `instancedVegetation`), the streaming telemetry (`stats()`, GPU registry) and the fact
  that cities are not streamed yet.

### Fixed (tests)

- The citygen unit tests kept up to six `CityWorld`s (~190 MB of meshes each) alive at once
  and were OOM-killed on 6 GiB machines; `testCitygenRoads` now keeps at most two alive and
  compares road meshes by an FNV-1a vertex hash instead of full vertex vectors. All checks
  preserved; full unit suite passes (7.58 M checks).

### Added (engine consolidation, Milestone A1 — see docs/ARCHITECTURE.md)

- **Frame profiler** `render/gpu_profiler.hpp`: `GpuProfiler` with nested CPU + GPU scopes (`GL_TIMESTAMP` query pairs, non-blocking 3-frame ring, KHR_debug group per scope), `FrameCounters` (draw calls, triangles, instances, passes run/skipped), `ProfileAccumulator` (32-frame window mean/max), `formatFrameProfile()` / `frameProfileToJson()`. `DeferredRenderer::profiler()` records `reflection` / `shadows` / `gbuffer` / `post` (+ one child per executed post pass) / `hud`.
- **Render-graph introspection** `render/render_graph_info.hpp`: `DeferredRenderer::postGraphInfo()` (resources with size/format/VRAM estimate, passes with inputs/outputs/ran-last-frame/averaged timings, compiled order), `renderGraphToDot()`, `renderGraphToJson()`.
- `docs/ARCHITECTURE.md`: module layering, phase-0 baseline, measured findings (7 of 14 executed post passes are no-op copies when their effect is off; 17 full-res RGBA16F chain targets), Milestone A/B/C plan.
- Tests `tests/test_profiler.cpp`, `tests/gl_smoke_profiler.cpp`.

### Changed (Milestone A2 — generic post-pass bypass)

- `DeferredRenderer` routes the post graph per frame: every pass has a rule (active? / pass-through?); inactive pass-through passes (gi, ssr, water/particles/fire/haze/glass without content, volumetric, bloom, flare, taa, upscale at render scale 1, ca, dof) are no longer executed as full-screen copies — readers are redirected to the upstream resource (`chainSource()`, also for custom `PostPass` inputs). SSAO/HBAO write their neutral 1.0 once after being switched off and are skipped afterwards. Default scene: 6 instead of 14 post passes, frame GPU time −35 % (llvmpipe). Replaces the hand-written bypass ternaries (`transparentsOutput()` removed).
- Behaviour change: the output texture of a bypassed pass is not written any more; use `DeferredRenderer::chainResource(name)` / `postGraphInfo()` (`Resource::aliasOf`, `Pass::passthrough`, dotted alias edges in the DOT export) instead of reading e.g. `postGraph().texture("hdrB")` directly. Images differ from before by ≤ 1 LSB almost everywhere (the old copies were not lossless).

### Added (world eras: Medieval, Antique + civic buildings)

- `WorldGenParams::era` (`procedural/era.hpp`): era rule layer for houses (half-timbering, period materials, storey caps, no modern installations), roads (cobble / Roman paving, torches, no lane markings), bridges (no steel), city streets. See `docs/WORLD_ERAS.md`.
- `procedural/landmarks.hpp`: ornamented church and temple, manor / villa, market hall / basilica / shopping hall, school, castle / fort / palace, masonry city walls with gate towers; `WorldGenParams::civicBuildings` places the era's buildings in cities and a castle on a hill. `worldgen_screenshot --era`, new shots `_world_landmark.png`, `_world_castle.png`.
- Night water: reflections mirror the procedural weather sky; water body + foam are lit (no glow at night).

### Changed (road + bridge quality)

- Road ribbons: dense stations (≤ ½ terrain cell) and columns (≤ 0.5 m), conservative terrain height (never pierced by the terrain mesh — the saw-toothed edges are gone), vertical edge skirts, class lift against z-fighting, terrain normals, wear noise, gravel shoulders, highway lane markings, along/across UVs. Bench carving at full strength under the whole ribbon; the splat verge is a worn grass/gravel/sand mix instead of a pale sand halo. Ruts never dip below the terrain.
- Bridges: wood/steel decks get open railings (posts + top/mid rail) instead of solid parapet walls; stone parapets/planks vary per course.
- `worldgen_screenshot`: new `<prefix>_bridge.png` close-up (landscape mode), per-stage world hash in the log (CI vs local determinism diagnosis), pipeline street camera stands on a street edge.
- Test `testRibbonQuality` (no ribbon vertex below the terrain, skirts, lane paint, max edge < 1.2 cells, deterministic extrusion).

### Changed (phase 16a — lighting quality, rendering 2.0)

- **sRGB albedo decode** in the G-buffer pass (authored colors were lit as linear and gamma-encoded twice → washed-out scenes). Every rendered image changes (more contrast and saturation); all screenshot references re-rendered.
- G-buffer normals `GL_RGB10_A2` instead of RGBA8 (no banded highlights).
- `DeferredRenderer::lighting` (`LightingParams`): multiple-scattering energy compensation, specular occlusion, geometric specular AA, hemisphere ambient + specular without IBL, minimum roughness — all on by default, each switchable. Test `tests/gl_smoke_lighting.cpp`.
- `docs/EDITOR_ROADMAP.md`: plan for the Qt-free editor 2.0 + MCP overhaul.

### Added (phase 12b — world simulation in the picture)

- `WorldSimulation::vegetationHealth()`, `survives(x, z, id)` (seeded thinning of burnt/withered vegetation), `surfaceTint()` (burn scars → ash, drought → straw). `worldgen_screenshot --mode wildfire` → `docs/images/g46_wildfire.png` (drought, wind-driven fire front as G44 fires, burn scar, thinned trees). The worldgen screenshot loop forwards `FrameData::fires` to the renderer.

### Added (phase 12a — coupled world simulation)

- `world::WorldSimulation` (`world/simulation.hpp`): a shared grid state over the generated world (soil moisture, surface wetness, biomass, fire, char) where weather, water, vegetation and fire act on each other — rain soaks and wets, sun/wind dry, runoff keeps valleys wet, drought wilts, dry fuel burns, wind drives the spread, lightning ignites, rain extinguishes, lakes are firebreaks. `SimInputs::fromWeather()`, `fireSources()` → `render::FireSource`, `applyTo(EffectParams, camera)` (local G22 wetness), `stats()`, `hash()` (deterministic). 128×128 cells: 0.31 ms per step. Tests `tests/test_world_simulation.cpp`.

### Changed (phase 11b — parallel vegetation stage)

- World generation builds the tree/bush meshes on a thread pool after the (unchanged, sequential) placement — `WorldGenParams::workerThreads` (0 = auto). Worlds bit-identical for any thread count; 400 m world 984 → 398 ms on 4 cores.

### Added (phase 11a — world pipeline stages)

- `procedural::WorldStage`, `generateWorld(params, &WorldGenReport)` (per-stage ms + cumulative hash, `firstDivergence()`), `WorldGenParams::stopAfter` (previews) and `WorldGenParams::stageHooks` (custom stages on the shared world data). Worlds unchanged. MCP `procedural_worldgen`: `stopAfter`, `vegetationVariants`, result `stages` + `worldHash`. Tests `testWorldPipeline`, MCP pipeline checks.

### Added / Fixed (phase 17 — determinism)

- `procedural::worldHash()` / `WorldHash` (exact + quantized hash, per-stage parts) — same seed + params ⇒ same hash, also when generated concurrently.
- Fix: GPU particle emission mixed the invocation index into the seed; the `atomicAdd` slot assignment varies, so particle fields (rain, storm, fire, ...) differed between runs. Seeded by slot now — bit-identical replays; `g38_weather_rain/storm` references re-rendered.
- Fix: four `std::sort` calls with ties (road sites, river sources, house rooms/openings; one non-transitive comparator) left the order to the standard library — deterministic tie-breaks / `stable_sort` (worlds unchanged on this platform).

### Added (Milestone C3c — instanced vegetation streaming)

- `world::StreamParams::instancedVegetation`: prototype trees/bushes become per-chunk instance lists (`ChunkData::instances`, `ChunkInstances`) instead of baked chunk geometry; the streamer keeps one shared LOD chain (simplified on a background thread) + one culled LOD `InstanceBatch` per prototype (`WorldStreamer::instanceBatches()`, `setBatchSetup()`), `preload()` waits for them. 400 m world: `buildChunk` 395 ms / 25.8 MiB → 2 ms / 0.3 MiB, settle after a camera jump ~880 → ~30 ms.
- Fix: `InstanceBatch::setTransforms(nullptr, 0)` returned early instead of emptying the batch.

### Added (Milestone C3b — vegetation prototype pools)

- `procedural::WorldGenParams::vegetationVariants` (default 0 = unchanged): trees/bushes share meshes per ecology bucket × seed variant (`PlacedMesh::prototype`, `GeneratedWorld::vegetationPrototypes`, `GeneratedWorld::meshOf()`); identical placement, deterministic. 400 m world: vegetation data 462 → 56–91 MiB, `generateWorld` 907 → 245–304 ms. Streaming, MCP and `worldgen_screenshot` (`--vegetation-variants`) resolve meshes via `meshOf()`. Test `testVegetationPrototypes`.

### Added (Milestone C3a — streaming budget + region cache)

- `world::StreamParams::uploadBudgetMs` (time-sliced uploads, one LOD level per step, chunks attached when complete) and `cacheBytes` (LRU region cache of CPU chunk data, zero-copy on unload); `WorldStreamer::stats()` / `StreamStats`, `setGpuRegistry()` (resident geometry in the GPU registry), `ChunkData::buildMs` / `byteSize()`. 400 m world: worst upload frame 19 → 9 ms, returning to an area 883 → 195 ms. Defaults unchanged.

### Added (Milestone C2b — LOD instance batches)

- `InstanceBatch::create(LodMesh&)`: per-instance LOD by camera distance (`lodLevel()`), GPU path with one culler per level on FuhGLCore F49 distance bands (CPU path without F49); `cull(viewProj, cameraPos)`, `visibleCount(level)`, `levelCount()`. Culled scene mesh entries with `MeshEntry::lod` become LOD batches.

### Added (Milestone C2a — culled scene instancing)

- `scene::Instancing::culled` (serialized): instanced mesh entries become persistent `InstanceBatch`es in `FrameData::instanceBatches`, uploaded only when node or instances change (`InstanceBatch::uploads()`). Used by the `worldgen_screenshot` / `vegetation_showcase` grass layers. 50k grass instances, 5 858 visible: G-buffer 24.1 → 7.4 ms on llvmpipe.

### Added (Milestone C1 — culled instance batches)

- `render/instance_batch.hpp`: `InstanceBatch` (one mesh × many transforms) frustum-culled per frame — GPU path on FuhGLCore's `GpuCuller` (compute + indirect draw, GL ≥ 4.3), CPU fallback with a compacted instance buffer; `cullSpheres()` (pure). `DeferredRenderer::setInstanceBatches()` (G-buffer culled, shadows full); profiler counter `instanceBatches`. 40k instances: 40 001 → 2 draws, G-buffer 62.8 → 40.6 ms on llvmpipe, pixel-identical. Tests `tests/test_instance_batch.cpp`, `tests/gl_smoke_instancing.cpp`.

### Added (Milestone B4a — asset database)

- New module `assets/` (`assets/asset_database.hpp`): `AssetDatabase` with stable 128-bit ids in `.fggmeta` sidecars, scan (added/modified/removed, size+mtime fast path, content hash), importers with dependency tracking (shader `#include` graph, glTF external URIs, pass-through, custom via `registerImporter()`), content-addressed incremental import (`<cache>/derived/<key>.bin`), persistent index (`assetdb.json`), import settings, `load()` / `loadAsync()`, `dependents()`. Test `tests/test_asset_database.cpp`.

### Changed (Milestone B3a — scene runtime hot paths)

- `Scene::fillFrame()` −56 % instructions (20k nodes): inline preset materials persist and are synced in place (no per-frame allocation), `FrameData` vectors keep their capacity, exact centre/extent world AABBs instead of 8 transformed corners, `Component::asMesh()/asWater()/asTerrain()` instead of `dynamic_cast`, direct TRS composition in `Node::localMatrix()`. Images unchanged. Test `tests/test_scene_runtime.cpp`.

### Added (Milestone B2a — material blocks)

- `render/material_block.hpp`: std140 `MaterialBlock` (base color, emission, metallic/roughness/AO, parallax, texture flags, transmission/IOR, custom), `materialBlockFrom()`, `MaterialInstance` (parameter overrides on a base material), `MaterialBlockBuffer` (per-frame dedup + one UBO upload, `glBindBufferRange` per draw), GLSL `material/block.glsl` with aliases for the old uniform names.
- G-buffer pass reads material parameters from the block (4 instead of 14 uniforms per draw, no per-draw name lookups, texture re-binds only on change); `DeferredRenderer::setMaterialInstances()`; profiler counter `materialSlots`.
- Tests `tests/test_material_block.cpp`, `tests/gl_smoke_materials.cpp`.

### Added (Milestone B1 — shader library)

- New module `shader/` (`shader/shader_library.hpp`): `ShaderLibrary` with named embedded sources + directory overrides (`addSource`, `source`, `setSourceDirectory`, `exportSources`), preprocessor (`#include` relative/root, `#pragma once`, cycle/missing errors with file:line, `#version` hoisting, defines), `mapCompilerLog()` (Mesa/NVIDIA/generic logs → `file:line:col`), program-binary cache in memory and on disk (`setBinaryCacheDirectory`, content-addressed, falls back to compiling on rejected binaries), hot reload (`pollChanges`, `generation`), `ShaderStats`, `dependenciesOf()`.
- `DeferredRenderer` builds all programs through the library (`setShaderLibrary()` / `shaderLibrary()`), reuses them across resize/render-scale changes, `reloadShaders()` / `reloadShadersIfChanged()` (a failing edit keeps the old programs). Resize 240 ms → 2.8 ms, second-process start 289 → ~80 ms with the disk cache (llvmpipe, driver cache off). The lighting shader's string concatenation became an `#include` composer. Removed the internal `compilePostFs()` / `compileWaterMat()` helpers.
- Tests `tests/test_shader_library.cpp`, `tests/gl_smoke_shader_library.cpp`.

### Added (Milestone A4 — GPU resource registry)

- New module `gpu/` (`gpu/gpu_resources.hpp`): thread-safe `GpuResourceRegistry` (name, category, kind, lifetime, GL name, extent/format/samples, bytes; live + peak per category; `shared()` default), move-only RAII `TrackedResource`, `trackTexture()` / `trackRenderbuffer()` (with KHR_debug object labels) / `trackBytes()`, `textureBytes()`, `formatGpuMemory()`, `gpuMemoryToJson()`.
- `DeferredRenderer` registers all its textures/renderbuffers (`FGG.gbuffer.*`, `FGG.reflection.*`, `FGG.output.ldr`, dummies) and size-tracks the post-graph allocation and the shadow maps; `setGpuRegistry()` / `gpuRegistry()`.
- Tests `tests/test_gpu_resources.cpp` (unit incl. thread safety), `tests/gl_smoke_gpu_resources.cpp` (exact per-category bytes, labels, resize/MSAA re-registration, registry empty after destruction).

### Changed (Milestone A3 — transient aliasing, needs FuhGLCore F48)

- The post graph shares textures between resources with disjoint lifetimes (FuhGLCore F48 `setAliasingEnabled`): at 1920×1080 300.6 MiB / 20 textures → 94.9 MiB / 7 textures, frames bit-identical. Pass-through passes are declared to the graph (`setPassThrough`), `hdr`/`ssao`/`hbao` are persistent; no undeclared reads in any test. `DeferredRenderer::setTransientAliasing()` (default on), `RenderGraphInfo::{aliasing, allocatedTextures, allocatedBytes, undeclaredReads}`. Guarded by `FUHGL_RENDER_GRAPH_F48` — with an older FuhGLCore the renderer behaves as before.
- Behaviour change (aliasing on): chain textures other than `hdrTexture()` / `texSsao()` / `hbao` are not valid after `render()`.

### Fixed

- **MSAA G-buffer had no colour attachments** (`DeferredRenderer::create(w, h, samples > 0)`): the multisampled textures were attached with `glFramebufferTexture2D(GL_TEXTURE_2D)` → `GL_INVALID_OPERATION`, every MSAA frame rendered dark/unlit. Now attached with `glFramebufferTexture`; `gl_smoke_render` asserts no GL error and a matching frame on all drivers (it previously excused the error on software rasterizers).
- Build warnings: unused `puddleStrength` parameter in `wetnessFactor()`, unused `cross2()` / `polyArea()` in the Voronoi generator.
- **G44 volumetric point lights were always on**: the merge put the `volumetricPointLights` gate into the lighting pass (which has no such uniforms) while the volumetric fog pass scattered the first 4 point lights unconditionally — every scene with torches/point lights + volumetric fog got bright halos (docs-screenshots G27/G28/G29/G31 life+birds/G32 showcase failed the PSNR gate). The fog pass now honours the opt-in factor again.
- **docs-screenshots**: `g31_worldgen_{birds,life,world_meadow,world_village}.png` were checked in from local renders, but the world generator is compiler-dependent (same seed, different world under the CI's GCC 15), so they never matched CI. Replaced by the CI renders (PR #69 run 46305245974), like the other g31 references.
- **CI**: `cmake --build -j` without a job count let make start every compile at once; the Linux runners ran out of memory and died mid-build (gl-smoke, ubuntu build). All builds now use `-j 4`.
- **G41 2D UI layer**: children were placed relative to the parent's outer rect instead of its content area (container padding and the `Panel` title bar were ignored — panel titles overlapped the first row); `Batch2D` scissors only took effect at flush time (whole batch unclipped or wrongly clipped — `LineEdit`/`ListBox` contents spilled out); font atlas glyphs bled into their neighbours under bilinear filtering and text was not pixel-snapped; multi-byte UTF-8 drew one garbage glyph per byte; `Font::wrap()` looped forever when `maxWidth` was narrower than one glyph; widget `fontScale` was ignored when rendering (layout and rendering used different sizes); `Signal::emit()` was undefined behaviour when a slot connected/disconnected; rounded fills got square outlines and radii larger than half the rect broke the SDF; `Slider::normalized()` divided by zero for `min == max` and the handle overhung the track; hidden children still took layout space; focus/hover/capture pointers dangled after removing or hiding widgets; `Batch2D::end()` restored a fixed blend func instead of the saved one and did not restore viewport/scissor box; `makeOverlayPass` kept its GL objects in a function-local static (destroyed after the context at exit); the G41 tutorial mapped `pickUv` hits with `y = v * h` (upside down; correct is `(1 - v) * h`, now `WorldSurface::uvToPixel`); `docs/images/g41_ui.png` was referenced but missing.
- **G39b ambient particles**: the respawn RNG never advanced (every respawn landed on the same spot), `respawn` was a `float`, flutter frequency grew with the particle index (fast jitter for high indices). Insect swarms piled up at the downwind rim of their zone and teleported at the boundary; boids sampled the wind only at the flock center and could fly into terrain/water.
- **G32 creature generator** (see docs/CREATURE_GENERATION.md §10): body-radius allometry 3× too fat; feet/belly sunk below the ground; bipeds built with front legs and a horizontal torso; eyes/ears buried in the skull; link capsules labeled with the child's body part (whole shins colored as hooves); gravity sag inflating everything near the ground; absolute blend radii; unwrap/bake axis at y = 0 (half the uvs unused, belly textured like the back); convex curvature shade up to 2× (washed-out white); size-dependent crumpled normal maps; nearest/clamped/seamed pattern sampling; dead spot preset and saturated stripe preset; sideways knee IK, detached feet on far footholds, feet in the ground, toes not following; no-op breathing.

### Added

- **G41 UI, second iteration**: new widgets `ComboBox` (popup above the tree), `ScrollArea` (wheel bubbling from children, draggable scrollbar, focus scrolls into view), `Separator`, `RadioGroup` (bindable index for `RadioButton`s, now drawn as circles); movable `Panel`s (drag the title bar, raised to front); tooltips (`Widget::tooltip`, `Theme::tooltipDelay`); `LineEdit` placeholder / `maxLength` / password mode / mouse + Shift selection / Ctrl word jumps / horizontal scrolling / UTF-8-aware editing; `ListBox` keyboard navigation, scrollbar, hover row, `activated` (double click / Enter); `Slider` `step`, wheel, PageUp/PageDown/Home/End; `Button`/`Checkbox` keyboard activation; `Label` word wrap + multi-line; `ProgressBar::showText`; `Image` tint / uv / pixel 9-slice borders. `UiRoot`: Shift+Tab, Key/Char/Wheel event bubbling, `dispatch()` returns whether the UI consumed the event, `remove()` / `forget()`, HiDPI `scale`, popups. `Batch2D`: rounded AA outlines, `fillCircle` / `strokeCircle`, per-segment scissor, `drawCalls()`, `begin(w, h, scale)`. `Container::find<T>(name)` / `remove()` / `raise()`, `GridLayout::rowHeight`, `lightTheme()`. `WorldSurface::uvToPixel()` / `dispatchPointer()`. `examples/ui_screenshot` shows the full widget set (`docs/images/g41_ui.png`); new unit tests + GL scissor / state-restore smoke checks.
- Behaviour change: `HBoxLayout`/`VBoxLayout`/`GridLayout::padding` now default to 0 (the container already pads) and `UiRoot::root` has no padding.
- **G39c ambient life in village + world mode**: `worldgen_screenshot --mode village|world` (incl. `daycycle` / `rain`) runs the `AmbientLifeSystem` in every shot (global per-frame hook in `renderToPng`). `adaptLifeZones()` moves ground-level zones out of the flattened village / cities/villages and adds a swallow flock above each; the `_world_meadow.png` shot gets a butterfly + pollen zone in front of the lens. `AmbientLifeParams::nearCullDistance` (critters closer than 1.2 m to the viewer are skipped).
- **G39c ambient life runtime** (`procedural/ambient_life.{hpp,cpp}`): `AmbientLifeSystem::fromWorld(world)` runs all life zones on one shared wind with a fixed-step accumulator and builds per-frame geometry (`buildMesh(body, glow, viewer)`): gulls/swallows with beating, banking wings, fish with wiggling tails, butterflies, blinking fireflies (`fireflyGlow()`), tumbling leaves/seeds and pollen/snow/sand/spray particles. Sims are terrain-aware (`GroundHeightFn`; boids `ground`/`minAltitude`/`maxY`/`maxClimb`/`wanderWeight`, insects `ground`/`minHover`/`maxHover`, particles `ground`/`maxAge`/`setCenter()`), export `flapPhases()`, insect `velocities()`, particle `spins()`/`ages()`/`variations()`. Worldgen: butterfly meadow picked by flatness/altitude/house distance, meadow pollen/leaf zone, separate firefly cell, swallow flock over the main settlement. `worldgen_screenshot` renders the life layer in the landscape shots plus `<prefix>_life.png` / `<prefix>_birds.png`. Tests `testSimsTerrainAware`, `testAmbientParticlesFollowAndRng`, `testAmbientLifeSystem`.
- **G43 sea state ("Seegang")** — new `water/sea_state.{hpp,cpp}`: `SeaState` (Beaufort or U10, fetch, depth, spreading, swell) → `seaStateStats()` (CEM/JONSWAP fetch-limited Hs/Tp, fully developed cap, peak wavelength with finite-depth dispersion, Monahan whitecap coverage, Douglas code) → `generateSeaWaves()` (log-band JONSWAP spectrum, Mitsuyasu spreading, random phases, trochoidal factor) → `applySeaState()`. `GerstnerWave::phase`, `WaterSurface::kMaxWaves` 8 → 32, `sampleHeight()` (buoyancy), `jacobianAt()`, `gridSpacing()`. Water shader: Jacobian whitecaps, crest transmission, point-light glitter, open-sea depth (`bottomlessDepth`), ripple distance fade — new parameters default to the old look. MCP `water_set_sea_state`. Example `sea_state_screenshot` (`g43_sea_beaufort{3,6,9}.png`).
- **G44 physically based fire + heat haze** — new `render/fire.{hpp,cpp}`: `blackbodyRgb()` / `blackbodyLuminance()` (Planck × CIE 1931), `airRefractiveIndex()` (Gladstone–Dale), plume model (`plumeExcessTemperature`, `plumeRadius`, `fireTemperatureAt`), `heatHazeDeflection()` CPU twin, `fireFlicker()`, `fireLight()`. `Effect::Fire` (raymarched blackbody flame volume with tongues + soot) and `Effect::HeatHaze` (ray-bending integral through the turbulent plume) via `DeferredRenderer::setFires()` / `scene::FireComponent` / `FrameData::fires`. Particles: `EmitterConfig::temperature` (blackbody-cooled embers, physical flame-sprite colors). Volumetric fog: point-light in-scatter (`volumetricPointLights`, opt-in, serialized).
- **G45 glass** — new `render/glass.{hpp,cpp}`: `GlassMaterial` + presets, `GlassItem`, exact `fresnelDielectric()`, `cauchyIor()` / `dispersionIors()` (Abbe number), `glassTransmittance()` (Beer–Lambert), `refractDir()`, `paneLateralShift()`. `Effect::Glass` forward pass (after particles/fire/haze) with dispersive refraction, thin shells vs. solid lens bodies, frosted blur, GGX highlights and reflections; `DeferredRenderer::setGlass()` / `scene::GlassComponent` / `FrameData::glass`.
- **Zombie cave showcase** `examples/zombie_cave_screenshot` — dark wet SDF cave lit only by a campfire (G44 fire + haze + fire light + embers), a G32 zombie behind the flames, one lurking in the tunnel, lantern / bottle / crystal ball (G45), puddle, G40 horror grade (`g44_zombie_cave_{wide,haze,fire}.png`, `g45_zombie_cave_glass.png`).
- Tests: `tests/test_fx_physics.cpp` (sea state, blackbody, plume/haze, glass optics, components), `tests/gl_smoke_fx.cpp` (fire / haze / glass / sea-state passes), MCP sea state.

- **G42 world streaming** (`world/streaming.hpp`, `docs/WORLD_STREAMING.md`): `world::WorldStreamer` splits a `GeneratedWorld` into chunks that are built on worker threads (`ChunkScheduler`, nearest first) and uploaded within a per-frame budget. Unloading uses hysteresis (`loadRadius` / `unloadRadius`). Terrain patches come with LOD levels (grid steps) and crack-hiding skirts. Trees, bushes, rocks, clutter and road props are statically batched per chunk with F47 LOD chains and a faceted low-poly far level. Buildings keep individual LOD chains, roads and bridges are cut per chunk, and small kinds have per-kind draw distances. `EntrySetup` hook for materials/textures. Tests: `test_world_streaming.cpp`, `gl_smoke_streaming.cpp`. `fuhglgraphics` now links `Threads::Threads`.

- **`MeshComponent::addLodMesh(LodMesh&)`** — one call to draw a mesh through its LOD levels (entry `mesh` = level 0, `lod` = levels). Pairs with FuhGLCore F47 `fuhgl::render::makeLodMesh()` / `lowPoly()` to give generated props, rocks and buildings automatic LODs or a low-poly look.
- **G32 strand hair + large zombie wounds** — new `procedural/hairgen.{hpp,cpp}`: `generateHair()` (guide strands rooted on the ray-marched scalp inside the hairline, stiffness/comb/gravity growth with SDF collision and a face keep-out, clumped children with curls, tapered double-sided ribbons with volume normals; short/long/bald-fringe/infant styles, full beards, thinned zombie hair) + `appendMesh()`. Zombie mode: `ZombieParams::bigWounds` — ragged wound carve nodes (`SkeletonNode::wound`) with exposed ribs/teeth/limb bones (`BodyPart::Bone`), depth-based flesh/fat-rim/bruise coloring for humans and creatures. MCP `procedural_creature` `hair`. `creature_lineup` wound closeups (`g32_lineup_wounds.png`, `--only wounds`), hair on all humans. Test `testHairAndBigWounds`.
- **G32 detailed faces** — carve nodes (`SkeletonNode::carve`: eye sockets, nostrils, ear conchas) and unlinked overlay features (`linkToParent = false`: eyelids, brows, cheekbones, nostril wings, lips, jaw angles) united after the carving with size-derived blend radii; eyeballs united last; per-node `blend` now honoured by `anatomySdf` (crisp head); features placed on the ray-marched real skin surface; `paintHuman` iris/limbus/pupil, lash lines, shaped brows, lips + mouth line, facial hair (stubble/beard), ageing lines; `extractSurfaceRegion()` detail-region meshing; `creature_lineup` portrait grid + `--only <shot>`.
- **G32 rigging + skinning** — new `procedural/creature_rig.{hpp,cpp}`: every generated creature/human/zombie gets a rig from its skeleton graph (`buildRig`: joints + inverse bind matrices + bone chains), joint rotations from positional gait poses (`solveRigPose`, shortest-arc bones), per-vertex skin weights (`computeSkinWeights`, 4 influences, graph-local), mesh-space palettes for G14 `GpuSkinner` / CPU `skinMeshCpu` (`rigPalette`), baked loopable gait clips (`bakeGaitClip`, `sampleClipPose`) and a skinned, animated glTF writer (`exportRiggedGlb`, round-trips through `io::loadGltf`). MCP `procedural_creature` `exportGlb` + `joints`. `creature_lineup` skinned shot (`g32_lineup_skinned.png`) + `--glb <dir>`. Test `testRig`, MCP rig export.
- **G32 humans + zombie mode** — new `procedural/humangen.{hpp,cpp}`: humans of any sex and age on the creature pipeline (`HumanTraits` → `deriveHumanBlueprint()` growth curve / age proportions / puberty-weighted dimorphism / ageing → `buildHumanSkeleton()` → `deriveHumanAnatomy()` → `extractSurface()` → `paintHuman()` UV-free clothing/skin/hair/eyes by age → `deriveHumanGait()` with arm swing). Zombie mode for creatures and humans: `ZombieParams`, `zombifySkeleton()`, `zombifyAnatomy()` (wounds carved into the flesh layers), `zombifyPalette()`, `zombifyLook()`, `zombifyGait()`. Also `deriveAnatomy()`, `deriveGait()`, `paintSurface()`, `applyPose()`, `BodyPart::{ArmUpper, ArmLower, Hand, Hair}`, `SurfaceMaterial::Hair`, `Skeleton::Prim::node`. MCP `procedural_creature` presets `g32` / `human` + `zombie`. Example `creature_lineup` (`g32_lineup_*.png`, CI-gated). Tests `testCreatureFixes`, `testGaitFixes`, `testHumans`, `testZombie`, MCP human/zombie.
- **G38 rain, thunderstorms, volumetric clouds, surface-dependent wetness** — `Effect::Sky` raymarches a self-shadowed volumetric cloud layer (storm towers, wind drift, flash inside the clouds; `DeferredRenderer::volumetricClouds` / `volumetricCloudSteps`, the flat layer stays as fallback). `render::WetSurface` (`sealed` / `porous` / `vegetation` / `wood` / `dry`) per material ID via `DeferredRenderer::setWetSurface()`, vegetation recognized by albedo (`wetnessVegetationFromAlbedo`); puddles on flat sealed ground with a flat water normal; the SSR pass reflects with the wet roughness. CPU twin `render::wetSurfaceResponse()`. Particles: `EmitterConfig::spawnBox` (spawn volume) and `EmitterConfig::streak` (velocity-aligned motion-blur streaks); `weather::rainVolumeConfig()` (rain around the camera). `worldgen_screenshot --mode rain` (`g38_world_rain_{street,village,storm,after}.png`) and `--only <shot>`.

- **G38 day/night cycle + realistic sky effects** — `WeatherSystem::setDayOfYear()` (seasons via solar declination), `setMoonPhase()`, `nightFactor()`, `moonDirection()` / `moonIllumination()` / `moonIntensity()` / `moonColor()`, `keyLight()` (sun by day, moon by night — shadows continue), `starVisibility()`, `godRayStrength()`, `environmentLightScale()`; eye adaptation in `exposureScale()`. `Effect::Sky` draws a moon disc (phase terminator, maria, halo) and a twinkling star field; clouds glow orange-pink at a low sun and turn dark after dusk; clouds fade into the horizon haze (no projection streaks). CPU twins `render::SkyNight`, `skyStarField()`, `skyMoon()`. `EffectParams::godRays` / `godRayStrength` / `godRayDecay` / `godRaySamples`; the weather scales god rays, lens flare and anamorphic streaks. `DeferredRenderer::resetTemporalHistory()`. G19 serializes day of year + moon phase. `worldgen_screenshot --mode daycycle` (`g38_world_daycycle_{dawn,noon,sunset,night}.png`, lit windows + lanterns at night); `weather_screenshot --doy --moon --yaw` with CSM shadows, HBAO, god rays, lens flare; new references `g38_weather_{dawn,night,moonrise}.png`.

- **G37 vegetation: life forms, species, grass** — `PlantHabit` (Tree / multi-stem Shrub / Palm) and `CrownShape` species families (round, oval, columnar, conical, umbrella, weeping, emergent, dome) picked from the environment + seed; `EcoEnvironment::waterProximity` / `shade`; foliage clusters on all young twigs (`leavesPerTwig`, `foliageReach`, species `leafHue`); palms (curved trunk + fronds). New `procedural/grass.hpp`: `makeGrassTuft()` (meadow / lush / dry / alpine tufts, double-sided blades, flowers), `scatterGrass()` over a generated world (focus discs, one instanced layer per kind). `scene::InstanceLayout::Explicit` + `Instancing::transforms` / `instanceCount()`. `WorldGenParams::season`. World bushes and city park shrubs come from the vegetation system; trees use the world's wind, the local stand density, water proximity; worldgen_screenshot grass via `scatterGrass`; vegetation_showcase shows the plant zoo + grass kinds.
- **Building material texture sets** (`procedural/building_materials.{hpp,cpp}`, pure CPU): seamless albedo + height (1 = surface) + normal maps per `FacadeMaterial` (running-bond brick, rough plaster, ashlar stone, wooden boards, adobe, formwork concrete) and per new `RoofMaterial` (clay pantiles, slate, wood shingles, thatch, standing-seam metal, membrane), with real-world tile sizes (`facadeTileMeters` / `roofTileMeters`). `worldgen_screenshot --mode houses` showcase (`g31_houses.png`, `g31_house_facade.png`, `g31_house_timber.png`).
- **G31 world generator "aus einem Guss"** (`WorldGenParams::Mode::World`, `procedural::worldPresetParams(seed)`): one `generateWorld()` call composes a whole world on one terrain — WFC cities on leveled plates (site score: flatness, water under the plate, chamfer distance to lake/river, centrality, biome; rounded-square smoothstep blend ring `cityPadBlend`) with a street gate (`procedural::openCityGate()`: lot cells up to the first street become a straight gate street, the reached cell is upgraded end→street→T→cross / end→corner; gate side faces the other settlements and needs dry land outside), villages (`villageCount`, `housesPerVillage`; softly leveled core, town houses around the green) and hamlets, ONE G38 road network over all hubs, surface maps recomputed on the leveled terrain. New result types `SettlementKind`, `Settlement::{kind, city, roadHub}`, `PlacedCity` (city-local meshes + origin, cells, gates) in `GeneratedWorld::cities`. `RoadInput::keepOut` (A* keep-out mask, no desire paths into it). MCP `procedural_worldgen` gets `mode: "world"` (+ `cityCount`, `villageCount`, `housesPerVillage`). Example `worldgen_screenshot --mode world` (alias `panorama`, part of `both`) replaces the hand-composed panorama: `g31_worldgen_{world_map,panorama,world_gate,world_village}.png`. Tests: `testWorldMode`, `testOpenCityGate`, `testCityHousesFaceStreets`, `testHamletHousesFootprints`, MCP world mode.

- **G41 2D engine / UI layer** (new `ui/` module, namespace `fuhglgraphics::ui`, Qt-free core, GL 3.3): `ui::Batch2D` batched 2D renderer (one dynamic VBO + one shader: quads, textured quads, SDF rounded rects, lines, embedded 8x8 font atlas from `fuhgl::render::font8x8Glyph`, scissor stack); `ui::Font` metrics + word wrap; platform-neutral `ui::Event` input; Qt-free `ui::Signal` / `ui::Property<T>` + `bindTwoWay`/`bindOneWay` for backend↔GUI data flow (change-only + re-entrancy guard, loop-free); widget tree (`ui::Widget`/`ui::Container`) with Free/HBox/VBox/Grid layouts and `ui::Theme`; widgets Label, Button, Checkbox, RadioButton, Slider, ProgressBar, LineEdit (caret/selection/clipboard/validator/commit), ListBox, Panel, Image (9-slice); `ui::UiRoot` (event dispatch, hover/press/capture, Tab focus, layout pass, render). G3 deferred-renderer integration: `ui::makeOverlayPass` (screen-space overlay as a G40 custom post pass after the tonemap) and `ui::WorldSurface` + `WorldSurface::pickUv` (UI rendered into an offscreen texture bound as the albedo of a 3D screen mesh — a menu on a 3D monitor model; G18 `scene::pick` ray hits are mapped to surface UV so clicks reach the widgets). Tests: `tests/test_ui.cpp` (pure CPU) and `tests/gl_smoke_ui.cpp` (headless GL; skips 77 without GL); example `examples/ui_screenshot`; G41 tutorial en/de (`docs/en|de/tutorials/g41_ui_2d.md`); REQUIREMENTS.md G41 row.

- **G38 bridge generation rework** (`procedural::BridgeGenerator` in new
  `procedural/bridgegen.{hpp,cpp}`, wired into `RoadGenerator`): bridge runs are detected over
  water (`h < waterLevel`) AND deep dry ravines, analyzed in `RoadGenerator::generate()` into
  `RoadPath::spans` (shore anchors = first stable points above water + `floodMargin`, span =
  anchor distance, deck base = `max(anchors, water + deckClearance)`, parabolic clearance rise
  for navigable rivers `flow ≥ navigableFlow`). The bridge type is picked from span + tech
  level (`RoadGenParams::bridges.techLevel`, worldgen sets it to the average settlement
  importance) + local biome: < 10 m / village / forest → wood beam bridge (piles + cross
  beams), 10–60 m / stone region → stone arch bridge (half-sine arches + piers in the riverbed),
  deep ravine → suspension bridge (pylons + catenary main cables `y = a·cosh(x/a)` + hangers,
  no piers in deep water), > 60 m / high tech → steel truss. The deck is a closed cross-section
  loop (curbs, drainage gutters, parapets on both sides); piers/piles are raycast straight down
  to the ground so they always reach the riverbed; massive abutment blocks anchor both bridge
  heads in the banks and `carveTerrain()` blends the shore land smoothly up to the deck
  approach height (smoothstep, water + border ring untouched; bridge points get no bench
  carve). Entrance props per type (bollards, stone lions, watchtower, toll house). Lighting
  pass: new `kLightFragBridgeWaterline` chunk — on bridge meshes (G-buffer material ID 10) the
  band just above `uWaterLevelWorld` (`worldPos.y − uWaterLevelWorld`) goes dark, wet
  (roughness → 0.08) with algae/moss; renderer members `waterLevelWorld` /
  `bridgeWaterlineStrength` (+ `scene::EffectParams`, gated on `Effect::Weathering`), CPU
  twins in `render/wetness.hpp`. Example/MCP attach bridges with `materialId = 10`. Docs:
  `docs/ROAD_GENERATION.md` §5, `docs/de/tutorials/g38_roads.md`. Tests:
  `tests/test_procedural_roadgen.cpp::testBridgeSpansTypesAndGeometry` (anchors, span, type
  selection per scenario — wood/arch/truss/suspension/ravine —, deck parabola, shore blending,
  props), `tests/test_wetness.cpp` (waterline band twins).
- **G40 — flexible custom post passes + comic look** (`render::DeferredRenderer`): new
  `PostPass` registry (`addPostPass` / `removePostPass` / `setPostPassEnabled` / `postPass` /
  `postPassNames`) appends user-defined passes to the final chain of the post graph
  (`tonemap` -> [custom passes] -> `comic` -> `present`), ordered by resource dependencies.
  The `"@chain"` input placeholder resolves at runtime to the previous *enabled* pass's
  output (`"ldr"` first), so disabling a chain pass falls through without stale reads.
  `drawFs()` is now public for custom-pass callbacks. All named stage resources
  (`gAlbedo`..`gDepth`, `hdr`..`hdrF`, `taa`, `up`, `ca`, `dof`, `ldr`) are reusable as pass
  inputs or via `postGraph().texture(name)` + the typed accessors. The `tonemap` pass now
  writes the `"ldr"` graph resource and a new no-output `"present"` pass copies the chain
  end into `output()` (fixes the LIFO ordering trap for no-output passes). Structural pass
  changes rebuild the GL resources like `resize()`; runtime toggles use
  `RenderGraph::setPassEnabled` (FuhGLCore re-compile verified: `compile()` re-resolves
  order + reallocates, but the renderer uses the cleaner full-`Impl` rebuild instead).
  Built-in example: **`Effect::ComicLook`** (kEffectCount 30 -> 31) — final pass after the
  tonemap with posterized cel colors + Sobel ink edges from the G-buffer normal/depth;
  params `comicLevels` / `comicEdgeStrength` / `comicEdgeThreshold` / `comicSaturation` /
  `comicInkColor` on the renderer and in `scene::EffectParams` (+ G19 serialization).
  Tests: `tests/test_postpass.cpp` (registry, no GL), `tests/gl_smoke_comic.cpp`
  (comic on/off pixels + custom pass on/off fallback); example `examples/comic_screenshot`
  (`fuhglgraphics_comic_screenshot`, CI `docs-screenshots` renders
  `docs/images/g40_comic_{on,off,levels3}.png`); tutorial
  `docs/en|de/tutorials/g40_custom_post_passes.md`.
- **G31 worldgen screenshot `--mode tropical`** (`examples/worldgen_screenshot`): renders
  `docs/images/g31_worldgen_tropical_sunset.png` — a tropical seaside fishing village at
  sunset with light cloud cover. One big sea bay + a flattened beach plateau from
  `procedural::generateWorld` (hot/humid shore climate → jungle vegetation), Village-style
  houses with dusk-lit windows + lantern point lights, dense planting around them (tree
  ring + garden bushes), and a G38 `WeatherComponent` (~17.9 h, partly cloudy, damp) that
  drives the sun light, the `Effect::Sky` procedural sky and the volumetric clouds via
  `DeferredRenderer::render(..., frame.weather)`. Full framework effect stack: HDR chain +
  ACES tonemap, CSM + contact shadows, IBL, HBAO, SSR, bloom, volumetric fog, god rays,
  lens flare + anamorphic streaks, GI, subsurface scattering, wetness and chromatic
  aberration. The CI docs-screenshots job renders the same shot; the G31
  tutorials (en/de) embed it.
- **G12 P5 polishing** (`tools/asset_creator/`, design: `docs/editor/overview.md` §9): 3D gizmo
  on the selected node — `GizmoOverlay` (`gizmo.{hpp,cpp}`) renders translate/rotate/scale
  parts (arrows/rings/center cube from FuhGLCore solids, emissive flat colors) as extra draw
  items appended to the document's `FrameData`, so the gizmo shares the G3 G-buffer depth;
  picking runs via `scene::pick` (G18) on a gizmo-only `scene::Scene`. View menu or `T`/`R`/`S`
  switches the mode; a drag mutates the node TRS live and pushes one undoable command
  (`makeGizmoDragCommand`) on release. glTF **thumbnails** in the asset browser:
  `thumbnailer.{hpp,cpp}` renders an offscreen `DeferredRenderer` preview per `.gltf/.glb`
  and caches it as PNG in `<project>/.cache/thumbs` (G11 cache folder); a proxy model on the
  `QFileSystemModel` supplies the icons; thumbnails are generated once the GL context is up
  and on every project (re)load. **Animation playback** in the viewport (View → Play
  animation / `Space`): every `scene::AnimationComponent` player is advanced per painted
  frame with continuous re-rendering; the node TRS captured at play start is restored on
  stop. Docs: `docs/editor/overview.md`, `docs/project/requirements.md` (G12), G12 tutorials en/de,
  `i18n/asset_creator_de.ts`.
- **G12 P5 — glb export**: new `io::exportSceneGlb` (`include/fuhglgraphics/io/glb_export.hpp`,
  `src/io/glb_export.cpp`, pure CPU, no GL): exports a `scene::Scene` as glTF 2.0 binary —
  nodes (name + TRS + children; one child node per mesh entry carrying the entry's
  `localOffset` as TRS), meshes (interleaved POSITION/NORMAL/COLOR_0/TEXCOORD_0 + uint32
  indices, POSITION min/max) and pbrMetallicRoughness materials from the entry params.
  Entries without CPU `meshData` are skipped and counted. Round-trips through `io::loadGltf`
  (unit test in `tests/test_io.cpp`: export → load → mesh/material/node checks + skip count +
  error path). Asset creator: File → "Export glTF (.glb)..." (no GL context needed); shape
  nodes now keep CPU `meshData` in the document arena so they export too. Docs:
  `docs/editor/overview.md`, `docs/project/requirements.md` (G12), G12 tutorials en/de,
  `i18n/asset_creator_de.ts`.
- **G38 weather system — renderer side (A3–A9)** (`weather/weather.hpp` core was A2; design:
  `docs/WEATHER_SYSTEM.md`, tutorials `docs/{en,de}/tutorials/g38_weather.md`): new
  `render::Effect::Sky` + `render::Effect::Lightning` (kEffectCount 28 → 30) with a shared
  weather uniform block in the G3 lighting pass. `Effect::Sky` replaces the sky cubemap/gradient
  for background pixels with a procedural sky (day/night gradient by sun elevation, HDR sun disc
  + halo, wind-scrolled 2D fBm cloud layer driven by cloudCoverage/cloudDensity; CPU twins in the
  new `render/sky.hpp`). G21 volumetric coverage is driven by the weather via the single-source
  mapping `WeatherSystem::applyVolumetricParams()`; G22 wetness couples to the lagged ground
  wetness (`max(wetnessAmount, weather.wetness)`); the tonemap exposure scales with
  `exposureScale()` (storms darken the frame). `Effect::Lightning` adds the sky-flash uniform +
  a temporary point light at the bolt for 1–2 frames during a strike, plus the optional G26
  L-system bolt mesh `weather::makeLightningBolt(seed, dir, length)`. Rain: `weather::rainEmitterConfig()`
  / `weather::makeRainEmitter()` configure a G5 emitter (spawn ∝ rainIntensity, wind vector).
  Scene wiring (A7): `scene::WeatherComponent` → `FrameData::weather` →
  `DeferredRenderer::render(..., weather)` (applies sun/ambient/fog/lights to the frame copy);
  `Scene::fillFrame()` applies the state to `frame.view` + `frame.effects.params`; G19
  serialization of the full weather state. Demo + CI (A8): `examples/weather_screenshot`
  (`--weather clear|partly|overcast|rain|storm`, `--tod`, `--transition`, `--frames`, `--flash`)
  rendered by the `docs-screenshots` job as `docs/images/ci/g38_weather_*.png`. Tests:
  `tests/test_weather.cpp` extended (rain emitter, bolt mesh, exposure/volumetric mapping, sky
  twins, seed) + new `tests/gl_smoke_weather.cpp` (sky on/off, weather states, rain + wetness,
  flash-frame brightness); `test_serialize.cpp` covers the weather component round-trip.
- **G39 ambient life** (`procedural/clutter.{hpp,cpp}` + `procedural/lifegen.{hpp,cpp}`,
  integrated as step 5 of the G31 landscape pipeline; design: `docs/AMBIENT_LIFE.md`,
  tutorials `docs/{en,de}/tutorials/g39_ambient_life.md`):
  - G39a `procedural::ClutterGenerator`: causal clutter scattering from the world data —
    rockfall at cliff feet (slope map, nothing in the water), pebbles/driftwood in riverbeds
    and reeds at the waterline (flow map + shore band), parent-child litter under every tree
    (branches/cones/bark/leaf piles; mushrooms on the wet north side, humidity-weighted),
    weeds/gravel/roof tiles/crates in a ring around buildings, weed tufts/gravel at the frayed
    road-mask rim. Weighted poisson-disk sampling + high-frequency fbm cluster mask
    (`clusterThreshold`) → nests instead of uniform scatter. Output `GeneratedWorld::clutter`
    (kind + local mesh + placement, deterministic per seed); `WorldGenParams::clutterCount`
    (default 700, 0 = off) + `clutterParams` for the per-kind budgets. The scatter runs after
    the G38 road carving and reads the final terrain + road mask.
  - G39b `procedural/lifegen.hpp`: shared 3D `WindField` (base flow + traveling sinus gust
    fronts `gustWavelength`/`gustSpeed` + fbm turbulence — echoed as
    `GeneratedWorld::windParams` so the app can mirror the same formula in the vertex shader
    for grass/tree sway, so a gust sweeps through grass, branches and drifting leaves in
    order), `BoidsSim` (separation/alignment/cohesion + wind advection + soft bounding sphere,
    fixed-step deterministic) for bird flocks/fish schools, curl-noise `InsectSwarm`
    (divergence-free tumbling paths), biome-mapped `AmbientParticleSim`
    (`ambientKindFor`: desert/rock→sand, snow/taiga→snow dust, coast→spray, forest→leaves/
    seeds, grassland→pollen) with respawn, and `LifeZone` descriptors that
    `generateWorld(Landscape)` derives from the world maps (`WorldGenParams::lifeZones`):
    bird flock at the lake centroid, fish school at the strongest sub-water flow, insect
    swarm over a meadow/forest cell, fireflies in the wettest forest, ambient particles at a
    dominant-biome cell.
  - `examples/worldgen_screenshot` bakes the clutter into one static mesh (vertex colors per
    kind) in landscape/village/panorama mode (village + panorama re-scatter on the flattened/
    road-carved terrain via the final heightmap + road mask) and prints the life zones;
    MCP `procedural_worldgen` gained a `clutterCount` param and attaches the baked clutter
    mesh; reports `clutter`/`lifeZones` counts. New ground-level close-up shots
    `<prefix>_clutter.png` (hamlet building/road rim, aimed at the nearest building-ring item)
    and `<prefix>_shore.png` (densest flat reed nest at the waterline) are rendered by
    `--mode both` and checked in as `docs/images/g31_worldgen_clutter.png` /
    `g31_worldgen_shore.png` (referenced by the g39 tutorials).
    Tests: `tests/test_procedural_clutter.cpp`, `tests/test_procedural_lifegen.cpp`,
    `testLandscapeAmbientLife` in the worldgen suite (6,428,626 checks, 0 failures).
- **G38 organic road/path network** (`procedural/roadgen.{hpp,cpp}`, integrated in the G31
  landscape pipeline; design: `docs/ROAD_GENERATION.md`, tutorials `docs/{en,de}/tutorials/g38_roads.md`):
  `procedural::RoadGenerator` routes a highway/country-road/desire-path hierarchy between
  sites with an A* least-cost search whose movement cost is the terrain physics — quadratic
  slope cost (`slopeWeight*slope^2`) plus a `criticalPenalty` above a class-specific critical
  slope (highway ~15 deg) so steep hillsides automatically produce switchbacks; water costs
  `waterCost` except at shallow+narrow fords (`fordMaxDepth`/`fordMaxFlow` -> `fordCost`), and
  path segments forced across deeper water are flagged as bridges; swamp/forest/rock cost
  extra and existing roads get an `existingRoadDiscount` so new paths merge instead of running
  parallel. The raw grid path is smoothed by a Catmull-Rom resample + iterative min-curve-radius
  clamp per class, then extruded with a class cross-section (crowned highway with shoulders and
  ditches, country road with two wheel ruts + grass ridge, narrow trodden trail); bridge runs
  become a flat deck + posts in a separate mesh. `carveTerrain()` cuts the road bench into the
  uphill side and fills the embankment on the downhill side (water and border ring untouched).
  Output masks per cell: `mask` (noise-frayed road edges — shader edge blending + scatter
  suppression), `rutMask` (wheel ruts — puddles after rain), `bridgeMask`, and a Dijkstra
  distance field exposed as `roadDistanceAt(x,z)` for creature fast routes; props along the
  spline (milestones, lanterns near settlements, way signs at junctions, guard walls at steep
  drops). In `generateWorld(Landscape)` the closed loop runs: terrain+climate pick
  `settlementCount` sites (flat, dry, biome-suitable, near-water bonus; `importance` from
  flatness+water proximity drives the hierarchy), the G38 network connects them and carves the
  terrain, the road mask is merged into the splatmap (dirt replaces grass), `housesPerSettlement`
  G31 village houses are placed per settlement off the road corridor, and the G37 tree/rock
  scatter is suppressed on the road while bushes grow as weeds at the frayed edges
  (`settlementCount = 0` disables the whole phase). New `GeneratedWorld` fields: `settlements`,
  `bridges`, `roadProps`, `roadMask`, `rutMask`, `bridgeMask`, `roadDistance`,
  `roadDistanceAt()`; landscape road ribbons go into the existing `roads` mesh.
  `examples/worldgen_screenshot` renders roads/bridges/props/hamlet houses in landscape mode.
  Tests: `tests/test_procedural_roadgen.cpp` (A* slope detour, ford vs. bridge, merge discount,
  spline min-radius, hierarchy+carving+meshes+determinism) and
  `testLandscapeSettlementsAndRoads` in `tests/test_procedural_worldgen.cpp`
  (fuhglgraphics_tests: 6,417,825 checks, 0 failures).
- **G38 water crossings are bridges only + reworked worldgen screenshots**: a road never runs
  through water at ground level anymore — every path point below the water level is flagged
  `bridge` and rendered as a bridge/steg deck above the water (`max(terrain, waterLevel+0.7)` +
  posts); shallow/narrow spots (`fordMaxDepth`/`fordMaxFlow`/`fordCost`) now only make the A*-
  prefer them as bridge locations. Terrain carving already skips water cells, so the riverbed
  under a bridge stays intact. Test: every sub-water path point must carry `bridge = 1`.
  `examples/worldgen_screenshot` landscape mode now renders two images: `<prefix>_landscape.png`
  (overview framed at the most important hamlet, looking along its main road) and the new
  `<prefix>_roads.png` (street-level close-up: road ribbon, ruts, houses, milestones/lanterns,
  bridges over water); CI renders both via `--mode both`. Docs updated (ROAD_GENERATION.md,
  g38 tutorials en/de, README rows point at `g31_worldgen_roads.png`).
- **G31 panorama screenshot mode** (`examples/worldgen_screenshot --mode panorama`, also part
  of `--mode both`, rendered by CI as `g31_worldgen_panorama.png`): one scene combining a big
  vegetated landscape (420 G37 trees, 520 bushes, instanced grass, lake + 18 rivers) with a WFC
  city placed on a flattened pad at a riverbank (strongest flow channel far from the lake) and a
  HouseGenerator village on the lake's south shore — connected by a G38 least-cost road whose
  water crossings render as bridges. Camera: vista from behind the city toward the lake.
- **G31 HouseGenerator BuildingContext rules** (`procedural/house.hpp`): a small
  `BuildingContext` (temperature, precipitation, humidity, water proximity, wealth, density,
  biome, local material, soil color) now drives the architecture automatically —
  climate->form (steep gable/hipped + wide eaves + gutter in rain/snow, flat roof + parapet in
  arid heat, small windows + shutters + light high-albedo walls when hot, big windows + chimney
  when cold, stilts over a stone foundation in flood zones), local resources->material
  (`resolveFacadeMaterial`: forest->Wood+timber frame, rock->Stone+slate, clay/river->Brick+red
  tiles, desert->Adobe, metropolis->Concrete), socio-economy (low density->1-2 storeys+garden
  fence, high density->block-edge + 4-6+ storeys + ground-floor shop front with display
  windows/sign band, wealth->cornices vs. wall patches + wall-jitter). New `HouseSpec` fields:
  `hasParapet/onStilts/hasShopFront/hasFence/hasPatches/hasCornice/roofHeight/roofOverhang/
  windowScale/stiltHeight/context`. `generateWorld` (WFC city) and `generateCityWorld`
  (pipeline) fill the context per house from the climate/zone maps (shared `biomeFromClimate`
  Whittaker lookup). New `Effect::Weathering` (lighting pass, building material IDs 5..8):
  moss/lichen on north+up faces, soil-colored splash plinth in the lowest ~2 m, vertical rain
  streaks on walls; params in `scene::EffectParams` (`weatherStrength/Humidity/BaseY/
  RainStreaks/SoilColor/MossColor`). Tests: climate/material/socio-economy/stilt rules in
  `tests/test_procedural_house.cpp` (864,862 checks, 0 failures; worldgen/citygen 102,748 checks,
  0 failures).
- **G31 organic houses** (`procedural/house.cpp`): additive building history (core + docked
  volumes: overhanging upper floor on struts, stair tower with CSG cone roof, garage/annex/bay),
  roof penetrations (solar panels + flush roof windows on the slopes), controlled imperfection
  (chamfered/beveled wall edges `Params::bevelEdges`, low-freq fbm3 vertex warp `warpAmount`
  with sagging roof ridge, micro-jitter on shutters + tilted chimneys), visible statics
  (protruding soil-colored plinth on every house, corner pilasters, lintels + recessed reveals
  on windows/door), and human clutter (`Params::clutter`: CSG flower boxes with sphere flowers,
  AC unit, CSG satellite dish, CSG firewood stack, clothesline at the fence) plus humidity-driven
  ivy growth on the front wall (`Params::ivy`). `Effect::Weathering` additionally chips plaster
  on walls (material ID 5) exposing brick-colored masonry (`weatherBrickColor`). CSG solids come
  from FuhGLCore `fuhgl/render/solid.hpp` (marching tetrahedra). `CityGenParams::houseClutter`
  scales prop density for large pipeline cities. Tests: `testOrganicFeatures` (house suite
  4,334,828 checks, 0 failures; worldgen 29,420 + citygen 73,328, 0 failures).
- **G37 ecophysiological vegetation generator** — `procedural/vegetation.{hpp,cpp}`
  (`procedural::VegetationGenerator`): plants are grown from the same environmental
  parameters as terrain and buildings (`EcoEnvironment`: temperature/humidity like the G31
  climate maps, plus wind exposure/direction, stand density, season). Space Colonization
  Algorithm toward light attractors (lone tree → broad oak-like crown; dense stand →
  self-pruned lower branches, tall straight trunk, small top crown), climate-to-geometry
  rules (`deriveGrowthForm`: wet → huge thin drip-tip leaves, dry → small waxy leaves /
  thorns / succulent trunk, cold/snow → needle tree with conical drooping crown, wind →
  constant wind vector on the growth direction + reduced height / ground cover), Da Vinci
  pipe model (`applyPipeModel`: R^n = Σ r_i^n, n≈2) for branch radii, and procedural leaf &
  bark texturing (`VegetationMaterial` + baked vertex tints: young light-green shoots vs.
  dark old leaves, autumn/drought chlorophyll ramp green→yellow→orange→red-brown, G33
  `Effect::Subsurface` backlighting through thin leaves via `MeshEntry::subsurface`, bark
  cracks via vertically stretched simplex noise, moss on the wet weather side). Per-vertex
  growth attributes are packed into uv (uv.x = age/radius, uv.y = wet-side factor) for
  custom shaders. G31 `generateWorld` landscape trees are now grown from the per-cell
  climate maps (slope/altitude → wind exposure, spacing → stand density). Design doc
  `docs/VEGETATION_GENERATION.md`, unit tests `tests/test_procedural_vegetation.cpp`,
  demo `examples/vegetation_showcase` (six environments side by side), tutorials en/de,
  CI renders `docs/images/ci/g37_vegetation_*.png`.

### Fixed

- **Material-ID gated lighting effects never fired**: the G-buffer stores the material ID RGBA8-normalized (id / 255), but the lighting pass compared the raw channel against 4.5 / 9.5 etc. — G31 building weathering (moss, splash stain, rain streaks, plaster chips) and the G38 bridge waterline were never applied. The ID is now decoded (`* 255`). Screenshots with `Effect::Weathering` change accordingly.
- **SSR ignored wetness**: the reflection pass read the dry G-buffer roughness, so wet streets never reflected; it now applies the same wetness response as the lighting pass.
- **Weather visuals**: lightning point light / sky / fog flash toned down; rain and thunderstorm distance fog thinned (~70–100 m visibility instead of ~30 m); rain drew round dots instead of streaks.

- **G38 weather rendering**: the renderer replaced the weather's sun with the first directional light (at night the moon → a bright day sky at night); `exposureScale()` was applied twice (via `EffectParams::exposure` and in the tonemap pass — ~x10 at night; `applyTo(EffectParams&)` no longer writes the exposure); the volumetric pass scattered the static day sky gradient instead of the weather ambient; a static daytime IBL probe lit night scenes; the lightning point light multiplied its color by 60 on top of its intensity (white-out); the clear-day volumetric base density gave ~300 m visibility (washed-out frames); the wind direction blended the long way round across ±π.

- **G37 space colonization stalled / killed trees**: a tip consumed one attractor per iteration without growing (narrow crowns stopped at a handful of nodes), every tip grew every iteration regardless of light (node explosion up to the cap), and self-pruning cut a stem node that a side branch had overtaken (the whole tree died). Now the classic algorithm (attractors pick their nearest node, picked nodes grow towards the mean direction, leader climbs while no node sees light) and nodes with children are never pruned. Leaves / needles / thorns are double-sided (back-face culling made half of every crown invisible). Grass was effectively invisible (16k 3-cm boxes spread over the whole world, most of them hidden by the height callback).
- **G3 parallax occlusion mapping inverted every relief**: the documented height convention is 1 = surface / 0 = deepest, but the G-buffer POM loop (and its CPU twin `render/parallax.hpp`) stopped at `layerDepth >= h`, i.e. treated the height as depth — mortar joints stood out and bricks sank, cobblestones looked like blobs. Now the ray marches to the surface depth `1 - h`, plus an occlusion refinement between the last two layers. Note: FuhGLCore's own deferred renderer (`src/render/deferred.cpp`) contains the same loop.
- **G31 hydraulic erosion** read one cell past the row when a droplet reached `x == g-1` (bounds test `> g-1` instead of `>= g-1`).
- **G13 water: land painted white at distance** — the manual depth test of the water pass used a fixed tolerance in non-linear depth (`+0.0002`), which spans meters far from the camera, so shore land just above the water line was overdrawn by the water surface with full shore foam. A second occlusion test in linear world distance (relative epsilon) fixes it; all landscape screenshots with water are affected.

- **G25 marching-cubes demo** showed see-through holes: the cave SDF reached the volume
  boundary, so the iso-surface was open there and the pipeline's back-face culling made the
  interior invisible. The demo field now keeps positive near the box border (falloff), so the
  surface closes inside the volume; crystals raised above the ridge and emissive/bloom
  strengthened so they visibly glow. Refs `docs/images/g25_marching_cubes_*.png` re-rendered
  + compressed; the closed-volume gotcha is documented in the G25 tutorials (en/de).
- **G30 creature look**: eyes no longer bloom into bright balls (smaller 0.06 spheres, embedded
  into the head, glossy dark albedo + dim amber emissive below the bloom threshold); the skin
  is no longer lumpy (geometry detail `detailAmp` 0.035 -> 0.02 default, higher frequency, fewer
  octaves) and the baked pattern now reads (worley scale cells with dark borders + per-cell tint,
  wider stripes, lower normal-map `bumpStrength` 1.5, calmer fog/volumetric/bloom in the demo).
  Curvature gain lowered to 3 in the demo so vertex-color shading darkens folds without blotching.
  Refs `docs/images/g30_creature_*.png` re-rendered + compressed.
- **G26 L-system leaves** were square quads; `L` now emits two crossed leaf-shaped kite quads
  (pointed tip at 1.35x leafSize along the heading, narrow base) — regression test
  `testLeafShape` asserts the tip extent. Refs `docs/images/g26_lsystem_*.png` re-rendered.
- **G26 L-system presets** drew vertical sticks instead of trees: the rules used only `+`/`-`,
  which in the 3D turtle is a roll around the heading and never changes the drawing direction
  (heading starts at +Y). Presets (`makeTree` variants 0-2, `makeFern`, `makeBush`) now combine
  roll with pitch (`&`) — e.g. `F -> FF+[+&F-FL]-[-&F+FL]` — so branches spread in 3D.
  Regression test `testPresetsSpread3D` asserts every preset's horizontal spread > 30% of its
  height. Reference screenshots `docs/images/g26_lsystem_*.png` re-rendered (crown closeup
  camera reframed); tutorials en/de document the roll-vs-pitch pitfall.

### Changed

- **HouseGenerator realism**: walls and roofs carry METRIC planar UVs (bricks/planks/tiles keep their real size on every wall piece, POM is continuous); roofs have fascia, verge boards and a soffit; gable / lean-to end walls are facade at the wall plane (no roof tiles on the gables) and the lean-to front gap is closed; stone relief boxes replaced by the texture set; timber houses with board cladding + corner boards or log construction with crossed log ends (`spec.logCorners`), pile dwellings on timber piles with a deck; roof covering per facade + climate (`spec.roofMaterial`, `resolveRoofMaterial`, `PlacedMesh::roofMaterial`); climate-aware materials (`resolveFacadeMaterial`): hot + humid sites get timber / painted plaster + thatch, never stone; stone only on cold / rocky sites; 4+ storeys never timber/adobe; random facades without a site hint are brick/plaster/timber (no blind stone); real rooms (floorplan, openings, FuhGLCore CSG slabs/frames/doors/furniture) for every style incl. highrises.
- **G31 procedural algorithms reviewed and improved**: settlement houses are placed road-facing (front door towards the road via the road-distance gradient; frontage band first), never overlap (footprint radius from the real house params) and stand on leveled pads (no house hangs over a slope); road ribbons are built after the pads on the final terrain; trees, bushes, rocks, clutter and road props keep off house footprints and city plates (before, trees grew through hamlet houses); WFC city houses face an adjacent street (before: random rotation of the symmetric block tile) and the city tile set gains an L-bend `cornerES` tile; the continentalness spline knots are placed relative to `waterLevel` and the relief modulation only acts above the water line (fixed knots put most plains under water — ~70 % water at `waterLevel` 0.3); hydraulic erosion spreads erosion/deposition bilinearly over the 4 cells around the droplet and an uphill step only fills the pit (single-cell writes made needle spikes/pits); thermal erosion is double-buffered (no scan-direction bias); the rock splat band is relative to the 99.5th slope percentile (an outlier no longer washes out all rock), the snowline is relative to the water level, riverbed sand uses `flow²`. All G31 screenshots re-rendered.

- Re-compressed all 86 reference screenshots in `docs/images/` losslessly with
  `docs/compress_png.py` (per-row filter + zlib 9): 57.5 MB -> 18.1 MB, pixels byte-identical
  (verified by SHA-256 over decoded RGBA and by re-rendering G24/G27/G28/G29 references at
  PSNR >= 28 dB), so the CI perceptual diff is unaffected.

### Added

- **G12 — asset creator Qt tool + MCP layer** (design: [docs/editor/overview.md](docs/editor/overview.md)):
  - Qt-free MCP library module `mcp/` (`include/fuhglgraphics/mcp/`, `src/mcp/`): `mcp::jsonrpc`
    (JSON-RPC 2.0 line-delimited build/parse/framing/id-matching on `io::Json`),
    `mcp::tool_catalog` (`toolsListJson()`/`callTool()` over a `mcp::ToolHost`) and
    `mcp::mcp_server` (`handleLine`/`runServer`: initialize, notifications/initialized,
    ping, tools/list, tools/call). The catalog exposes **scene ops** (`scene_*`),
    **deferred-render settings** (`render_list_effects`, `render_set_effect`,
    `render_get_settings`, `render_set_param(s)` — every `render::Effect` and
    `scene::EffectParams` field), **G13 water** (`water_add_to_scene`, `water_get_params`,
    `water_set_params`) and the **procedural functions G24–G31** (`procedural_noise`,
    `procedural_marching_cubes`, `procedural_lsystem`, `procedural_wfc`,
    `procedural_voronoi`, `procedural_sdf`, `procedural_creature`, `procedural_worldgen`;
    `attach:true` adds generated meshes as scene nodes via the host's GL resolvers).
  - `tools/mcp_server/` → Qt-free executable `fuhglgraphics_mcp_server` (stdio MCP server,
    headless: data tools fully, attach reports `attached:false` without GL).
  - `tools/asset_creator/` → Qt6 tool `fuhglgraphics_asset_creator` (CMake option
    `FUHGLGRAPHICS_BUILD_TOOLS`, qmake `asset_creator.pro`): MVC — scene tree + inspector
    (TRS, per-node effect toggles, EffectParams, G13 water params) + asset browser (left
    dock), G3 `DeferredRenderer` viewport with orbit camera + `scene::pick` selection
    (center), MCP chat (right dock; external server command via settings dialog or
    `builtin` = in-repo catalog in-process; `/tool {json}` direct calls; `assetAction`
    results → QUndoCommands). `.fasset` JSON projects (`scene::serialize` + `io::writeJson`),
    UI multilingual (en default, de). CI: stdio MCP smoke + `xvfb-run ... --version`.
  - `scene::Node::removeChild`/`takeChild` (removal with undo), public effect-JSON helpers
    `scene::effectsToJson`/`effectsFromJson`/`setEffectParam`/`effectParamToJson`/
    `effectParamNames` in `scene/serialize.hpp` (also the G11 JSON render config).
  - G11 part: `io::AssetCache` (`include/fuhglgraphics/io/asset_cache.hpp`) — on-disk asset
    cache keyed by FNV-1a 64 content hash; used for `<project>/.cache`.
  - Tests: `tests/test_mcp.cpp` (label `unit`, no GL/Qt) — jsonrpc round-trips, the whole
    catalog incl. attach path, the stdio server end-to-end, AssetCache. Tutorial
    `docs/en|de/tutorials/g12_asset_creator.md`.
- **G31 — world generator helper** (`include/fuhglgraphics/procedural/worldgen.hpp`,
  `src/procedural/worldgen.cpp`): `procedural::generateWorld(WorldGenParams)` builds either a
  landscape or a city. Landscape pipeline: macro relief from layered noise (domain warp +
  continentalness mask + ridged multifractal + plains fBm), hydraulic droplet erosion (fills a
  `flowmap`) + thermal talus erosion, RGBA biome splatmap (R grass / G rock-by-slope / B sand +
  riverbeds / A snow-by-altitude), poisson-disk scattering of L-system trees, bushes and rocks
  weighted by the splatmap; `heightAt()` world-space sampling. City (G27 WFC layout from
  `makeCityTiles()`, merged road slabs, per-block procedural houses from the `HouseGenerator`
  class in `procedural/house.hpp` — gable/shed/hipped/flat roofs, bay windows, dormers, annex,
  porch, Fachwerk, highrise window grid — plus G28 voronoi district plates and parks), and the
  `procedural::generateCityWorld(CityGenParams)` pipeline in `procedural/citygen.hpp`
  (terrain+zones → warped road graph → OBB lot subdivision with road-access check → houses).
  Pure CPU, deterministic per seed; result `GeneratedWorld`/`CityWorld` attaches to a
  `scene::Scene` via `Mesh::setMeshData` + node transforms (splatmap as terrain albedo texture,
  grass via GPU instancing). Unit tests `tests/test_procedural_{worldgen,house,citygen}.cpp`,
  demo `examples/worldgen_screenshot` (landscape/city/city-street/pipeline headless PNGs), CI
  docs-screenshots step + lossless optipng compression, references
  `docs/images/g31_{worldgen_{landscape,city,city_street},pipeline{,_street}}.png`,
  tutorials en/de. Requirement entry G31 in [docs/project/requirements.md](docs/project/requirements.md).
  Extensions on top: **PlantGenerator** (`procedural/plant.hpp`, L-system based:
  Deciduous/Fir/Birch trees + bushes with per-kind rules, palettes incl. white birch bark and
  conical fir crown squash; used by the landscape scatter and city parks);
  **HouseGenerator** facade material selectable (`FacadeMaterial::Brick/Plaster/Stone` with
  plinth band / relief courses, `Params::facade` or random), roof gutter + downpipe, window
  shutters, separate reflective `HouseMesh::glass` pane mesh, garage with roller door, balcony
  with balcony door, slightly irregular walls (`wallIrregular` per-vertex jitter);
  **roads**: `RoadSurface` (Asphalt/Cobble/Paving/Dirt) + `roadIrregularity` + `roadDamage`
  (potholes) + `wetRoads` echo in the result, `wfcRoadsConnected()` and a largest-component
  repair so streets are never interrupted by paths unless `allowPathCuts = true`; street slabs
  are split from pavements/sidewalks (`GeneratedWorld::roads`/`pavements`,
  `CityWorld::roadMesh`/`sidewalkMesh`) so the app can texture only the streets (cobble with POM);
  `PlacedMesh` carries `glassMesh` + `facade`; the demo wires per-facade POM walls, a reflective
  glass entry, the selectable road surface (`--surface`, asphalt default; CI also renders a gated
  cobble+wet showcase) and wet reflective streets (`--wet`, SSR + roughness 0.12/metallic 0.4). Unit tests
  `tests/test_procedural_{worldgen,house,citygen,plant}.cpp`. Landscape upgrade: Minecraft-style
  three-layer relief — continentalness mapped through a new `Spline1D` curve
  (`contOcean`/`contCoast`/`contPlains` knots), an erosion map blending smooth fBm with ridged
  multifractal, and a peaks&valleys ridged layer (`pvScale`/`pvWeight`) — plus optional
  terracing (`terraceSteps`/`terraceStrength`), rivers (`riverCount`: gradient descent from
  mountain sources, V-carved channels into heightmap+flowmap, sinks above the water level filled
  to their spill point as mountain lakes in `pondMask`), and climate/biome maps
  (`temperature`/`humidity`/`biome` via a Whittaker lookup with `lapseRate`; scatter species and
  density follow the biome). The demo colors the vegetation splat channel with a soft Whittaker
  blend and adds strata bands to rock; new tests: Spline1D, climate/rivers, terracing
  (1,648,832 checks, 0 failures). New `--mode village` demo scene: big landscape + a small
  procedural village (HouseGenerator houses on a flattened lake-shore plateau) rendered with
  water, CSM shadows, IBL, HBAO, SSR, bloom, volumetric fog and wetness — CI-gated ref
  `docs/images/g31_worldgen_village.png`; the landscape shot keeps the low lake-shore vantage
  (sky + mountains + lake band + shore) with scatter cleared around the camera so no tree can
  cross the near plane (that rendered as a green star blob in earlier refs).
- **G30 — procedural creatures** (`include/fuhglgraphics/procedural/creature.hpp`,
  `src/procedural/creature.cpp`): `Skeleton` graph (nodes with position/radius/`BodyPart`,
  `finalize()` bakes world-space ellipsoid + tapered-capsule prims with broadphase AABBs, linear
  cache-friendly evaluation); `creatureSdf()` joins prims via G29 `sdf::smoothMin` and adds G24
  simplex fBm detail (scales/ribs/folds in the geometry); `meshCreature()` meshes via G25
  marching cubes with analytic SDF-gradient normals, per-vertex curvature (SDF Laplacian)
  written into the vertex color channel (the G-buffer pass multiplies vColor into albedo, so
  creases darken and ridges brighten automatically) and a seamless cylindrical UV unwrap;
  `bakeCreatureMaps()` bakes albedo + tangent normal maps from 3D object-space noise
  (worley scale cells, stripes, lighter belly — seamless in u). Presets `makeQuadruped()` and
  `makeReptile()`. Unit tests `tests/test_procedural_creature.cpp` (incl. curvature-sign test on
  a two-sphere dumbbell), creature case in `tests/gl_smoke_procedural.cpp`, demo
  `examples/creature_screenshot` (dusk sun + CSM + god rays, sky + IBL, SSAO, bloom,
  volumetric fog, TAA + ACES) with references `docs/images/g30_creature_{wide,closeup}.png`,
  CI step, tutorials en/de. Requirement entry G30 in [docs/project/requirements.md](docs/project/requirements.md).

- **G28 — Voronoi diagrams** (`include/fuhglgraphics/procedural/voronoi.hpp`,
  `src/procedural/voronoi.cpp`): `procedural::voronoi2d(n, min, max, seed)` builds a seeded 2D
  Voronoi diagram — one convex polygon per seed (half-plane clipping against every bisector,
  robust for moderate n) plus adjacency edges; `voronoiDistances()` gives F1/F2 (border =
  F2-F1); `extrudeCells(v, y0, y1, gap, heightJitter, jitterSeed, color, colorJitter)` extrudes
  cells into prism `MeshData` (gap shrinks polygons towards their centroid → cracks, height
  jitter → crystal shards). Unit tests `tests/test_procedural_voronoi.cpp`: cells contain their
  seeds, convex, in bounds, tile the rect (area sum), adjacency, F1/F2 correctness,
  extrusion validity + determinism + full-rect bbox at gap=0. Demo
  `examples/voronoi_screenshot`: shattered plaza (70 cells with gaps over an emissive underlay
  → glowing cracks + bloom) + crystal-shard cluster (height jitter), sunset sky cubemap + IBL,
  sun with CSM shadows + god rays, SSAO + volumetric fog, TAA + upscale + ACES; references
  `docs/images/g28_voronoi_{shattered,crystals}.png`. Tutorial
  `docs/en/tutorials/g28_voronoi.md` + German translation. Requirement entry G28 in
- **G29 — SDF / 3D fractals (Mandelbulb)** (`include/fuhglgraphics/procedural/sdf.hpp`,
  `src/procedural/sdf.cpp`): `procedural::sdf` distance primitives (sphere, box, roundedBox,
  plane, cylinder), `smoothMin` (polynomial smin) and `mandelbulb` (distance estimator, power 8,
  bailout 2); `procedural::meshFromSdf(field, min, max, resolution, color)` samples the field
  into a `VolumeGrid` and polygonises it with the G25 marching cubes at isolevel 0 -> indexed
  `MeshData`. Unit tests `tests/test_procedural_sdf.cpp`: primitive signs/values, smooth-min
  properties, DE sanity (origin ~0, far point large, finite), sphere SDF -> closed manifold mesh
  with correct shell radius, mandelbulb mesh bounded + finite + indexed. Demo
  `examples/mandelbulb_screenshot`: Mandelbulb (56^3 samples, ~22.5k tris) scaled x5 as a
  floating emissive sculpture + 3 satellite bulbs, violet core point light (bloom), warm low
  sun with CSM shadows + god rays, dusk sky cubemap + IBL, SSAO + volumetric fog, TAA + upscale
  + ACES; references `docs/images/g29_mandelbulb_{wide,closeup}.png`. Tutorial
  `docs/en/tutorials/g29_mandelbulb.md` + German translation. Requirement entry G29 in
  [docs/project/requirements.md](docs/project/requirements.md).

- **G27 — wave function collapse (tiled)** (`include/fuhglgraphics/procedural/wfc.hpp`,
  `src/procedural/wfc.cpp`): `procedural::Wfc` over a width x height grid. Tiles
  (`WfcTile`) carry 4 edge tags in cyclic dir order (E, S, W, N); rotations map
  `rotatedTags(rot)[d] = tags[(d + rot) mod 4]`; adjacency = equal touching tags; the grid
  border is a fixed tag (default "w", so dungeons ring themselves in walls). `solve(seed,
  maxBacktracks)` = min-entropy cell selection (weighted random collapse) + AC-3-style
  constraint propagation + seeded backtracking on contradiction; deterministic per seed.
  Preset `Wfc::makeDungeonTiles()` (floor, wallH/wallV bands, wallCap, corner, doorH/doorV,
  pillar). Unit tests `tests/test_procedural_wfc.cpp`: rotation mapping, compatibility,
  full-solve adjacency validity incl. border, determinism, dungeon structure (walled ring,
  open floor), contradiction termination. Demo `examples/wfc_screenshot`: 14x14 dungeon
  solved by WFC, instantiated as merged per-(tile,rot) scene nodes, torches (emissive +
  point lights + bloom), wear decals (G8), dim directional light with CSM shadows, SSAO,
  volumetric fog, TAA + upscale + ACES; references `docs/images/g27_wfc_{dungeon,overview}.png`.
  Tutorial `docs/en/tutorials/g27_wfc.md` + German translation. Requirement entry G27 in
  [docs/project/requirements.md](docs/project/requirements.md).

- **G26 — L-systems (Lindenmayer) → mesh** (`include/fuhglgraphics/procedural/lsystem.hpp`,
  `src/procedural/lsystem.cpp`): `procedural::LSystem` with axiom + production rules +
  iterations; `derive()` rewrites the string deterministically; `generate()` interprets it
  with a 3D turtle (orthonormal frame; F/f draw/move, +− roll, &^ pitch, \| yaw, [ ] push/pop
  with radius taper per depth, L = two crossed leaf quads) and emits `fuhgl::render::MeshData`
  (tapered `sides`-gon cylinders per segment + leaf quads, 11 floats/vertex) — ready for
  `Mesh::setMeshData` + `MeshComponent`. Presets: `LSystem::makeTree(variant 0..2)`,
  `makeFern()` (Barnsley-style), `makeBush()`. Unit tests `tests/test_procedural_lsystem.cpp`:
  rule rewriting (exact strings, determinism), balanced brackets of all presets, mesh validity
  (finite, indexed, unit normals, upward growth bounds), presets differ, leaf/trunk vertex
  colors. Demo `examples/lsystem_screenshot`: 9 L-system trees (3 variants) + ferns on a
  G24-noise terrain, 3000 instanced grass blades snapped via `Instancing::heightFn`, noon sun
  with CSM shadows + god rays, day-sky cubemap + IBL, SSAO + volumetric fog, TAA + upscale +
  ACES; references `docs/images/g26_lsystem_{forest,tree}.png`. Tutorial
  `docs/en/tutorials/g26_lsystem.md` + German translation. Requirement entry G26 in
  [docs/project/requirements.md](docs/project/requirements.md).

- **G25 — marching cubes (voxel → mesh)** (`include/fuhglgraphics/procedural/marching_cubes.hpp`,
  `src/procedural/marching_cubes.cpp`): `procedural::VolumeGrid` + `sampleField(field, min, max,
  nx, ny, nz)` sample a scalar volume; `marchingCubes(grid, isolevel, color)` runs the classic
  33-case Lorensen & Cline polygonisation with linear edge interpolation, central-difference
  gradient normals (interpolated per edge) and a lattice-edge vertex cache, so the result is a
  watertight indexed `fuhgl::render::MeshData` (11 floats/vertex) ready for
  `Mesh::setMeshData`. `marchingCubesChunked(...)` splits large volumes into chunks that share
  their boundary point planes (exact seams, every cell processed once). The canonical triTable
  (public-domain reference, Paul Bourke) is validated by the unit tests (per-config crossing-edge
  coverage, ≤5 triangles) plus geometric checks (sphere → closed manifold, Euler char 2, outward
  normals; plane → exact triangle count; chunked triangle count == single). Tests:
  `tests/test_procedural_mc.cpp` (unit) + `tests/gl_smoke_procedural.cpp` (label `gl_context`;
  noise-metaball blob rendered through the G3 renderer, pixels verified). Demo:
  `examples/marching_cubes_screenshot` — cave terrain from a G24-noise volume (112^3, chunked
  4x1x4, ~115k triangles) + emissive crystal blobs with bloom, dusk sky cubemap + IBL, sun with
  CSM shadows + god rays, SSAO + volumetric fog, TAA + upscale + ACES; references
  `docs/images/g25_marching_cubes_{cave,blob}.png`. Tutorial:
  `docs/en/tutorials/g25_marching_cubes.md` + German translation. Requirement entry G25 in
  [docs/project/requirements.md](docs/project/requirements.md).

- **G24 — procedural noise module (CPU)** (`include/fuhglgraphics/procedural/noise.hpp`,
  header-only `procedural::Noise` value type, deterministic per seed): value noise 2D/3D,
  Perlin 2D/3D (delegates to `fuhgl::math::Noise`), Simplex 2D/3D (Gustavson scaling),
  fBm / ridged / turbulence over a selectable `Base`, domain warp (`warp2`/`warp3`) and a
  `height2` terrain field in [0, 1]. Shared noise source for the G25-G29 generators (marching
  cubes volumes, L-system jitter, WFC seeds, voronoi jitter, SDF fields) and usable for
  heightmap carving (`TerrainComponent::heights` + `rebuildLod()`), sky cubemaps and
  textures. Unit tests: `tests/test_procedural_noise.cpp` (determinism, ranges, Perlin
  zero at integer lattice, fractal ranges, continuity, warp bounds). Demo:
  `examples/noise_screenshot` — terrain carved with domain-warped ridged fBm + carved lake
  basin, G13 lake water, cloud-sky cubemap from the same `Noise` + IBL, warm low sun with
  CSM shadows + god rays, SSAO + volumetric fog + wetness + bloom, TAA + upscale + ACES;
  references `docs/images/g24_noise_{wide,ridge}.png`. Tutorial:
  `docs/en/tutorials/g24_procedural_noise.md` + German translation. Requirement entry G24
  in [docs/project/requirements.md](docs/project/requirements.md).

- **G23 — tonemapping operators + adjustable bloom threshold**
  (`include/fuhglgraphics/render/tonemap.hpp`, `uOperator` in `kTonemapFrag`,
  `DeferredRenderer::tonemapOperator`, `EffectParams::tonemapOperator`): the final pass now
  supports `render::TonemapOperator` — ACES (default, previous behavior), Reinhard, Uncharted2
  (Hable, white point 11.2) and linear — selected per frame; gamma 1/2.2 is applied after the
  curve as before. Pure CPU twins (`tonemapAces/Reinhard/Uncharted2/Linear`, `tonemapApply`,
  name round-trip) are unit-tested. The G17 bloom threshold stays adjustable per frame via
  `bloomThreshold`. Tests: `tests/test_tonemap.cpp` (unit) + `tests/gl_smoke_tonemap.cpp`
  (label `gl_context`; HDR scene with all four operators — every pair of frames differs
  measurably, no GL error). Demo: `examples/tonemap_screenshot` (dusk plaza with HDR lamps,
  one PNG per operator + ACES with bloom threshold 4) headless to PNG; references
  `docs/images/g23_tonemap_{aces,reinhard,uncharted2,linear,bloomthr4}.png`. Tutorial:
  `docs/en/tutorials/g23_tonemap.md` + German translation.
  Requirement entry G23 in [docs/project/requirements.md](docs/project/requirements.md).

- **G22 — wetness / rain on PBR materials** (`include/fuhglgraphics/render/wetness.hpp` pure
  helpers, `kLightFragWetness` block in the G3 lighting fragment shader, `Effect::Wetness`
  (kEffectCount = 21, off by default), `EffectParams::wetness*`): with the effect on, the
  lighting pass modulates the PBR inputs per pixel — up-facing surfaces (`N.y`) get a glossy
  water film (roughness mixed toward 0.06) and a ~35 % darker albedo at full wetness, and a
  deterministic 2D-noise puddle mask over world xz deepens depressions (`wetnessPuddle`: 0 =
  flat film, 1 = puddle spots only). Additionally `wetnessAmount` is added to the SSR strength
  in the G16 pass (wet surfaces reflect more; stacks with `ssrWetnessBoost`). Pure CPU twins
  (`wetnessPuddleMask`, `wetnessFactor`, `wetnessRoughness`, `wetnessAlbedoScale`) are
  unit-tested. Tests: `tests/test_wetness.cpp` (unit) + `tests/gl_smoke_wetness.cpp` (label
  `gl_context`; plaza with SSR, dry vs wet measurably different, no GL error). Demo:
  `examples/wetness_screenshot` (dry/wet/puddles) headless to PNG; references
  `docs/images/g22_wetness_{dry,wet,puddles}.png`. Tutorial:
  `docs/en/tutorials/g22_wetness.md` + German translation.
  Requirement entry G22 in [docs/project/requirements.md](docs/project/requirements.md).

- **G21 — volumetric fog / clouds** (`include/fuhglgraphics/render/volumetric.hpp` pure
  helpers, `kVolumetricFrag` + "volumetric" post pass in the G3 renderer, `Effect::VolumetricFog`
  (kEffectCount = 20, off by default), `EffectParams::volumetric*`): after the particles pass
  and before bloom (hdrP -> hdrV -> hdrB), each pixel's view ray is reconstructed from the
  G-buffer depth (sky marches to `volumetricMaxDist`) and raymarched in `volumetricSteps`
  samples through a 3D-noise volume — exponential height falloff (`volumetricHeightFalloff`)
  times fBm clouds (`volumetricCloudiness`, `volumetricNoiseScale`, `volumetricTime` drift) —
  accumulating transmittance and Henyey–Greenstein sun scattering (`volumetricAnisotropy`) plus
  sky ambient; output `hdr * T + inscatter`. Geometry and sky are fogged. Pure CPU twins
  (`volumetricHash/Noise/Fbm/Density`, `henyeyGreenstein`, `volumetricMarch`) are
  unit-tested. Tests: `tests/test_volumetric.cpp` (unit) + `tests/gl_smoke_volumetric.cpp`
  (label `gl_context`; fog on vs off measurably different, no GL error). Demo:
  `examples/volumetric_screenshot` (terrain scene, off/on/dense) headless to PNG; references
  `docs/images/g21_volumetric_{off,on,dense}.png`. Tutorial:
  `docs/en/tutorials/g21_volumetric_fog.md` + German translation.
  Requirement entry G21 in [docs/project/requirements.md](docs/project/requirements.md).

- **G20 — terrain + LOD integration** (`scene::TerrainComponent`,
  `include/fuhglgraphics/scene/component.hpp`, `src/scene/component.cpp`): owns a FuhGLCore
  F38/F41 `terrainLods()` LodMesh (procedural heightmap + `levels` grid resolutions, switch
  distances from `LodMesh::defaultDistances` or `customDistances`). `create()` needs a GL
  context; `heightAt(x, z)` is a bilinear CPU heightmap sample for placing objects; `fill()`
  appends one draw item with `lod` set, so the G3 renderer resolves the level per frame from
  the camera distance (`resolveLodMesh`; `SceneView::lodEnabled = false` forces level 0) and
  `DeferredRenderer::render()` now propagates the chosen level back to the caller's
  `SceneView::lastLodLevel`. The terrain node also contributes its bounding-sphere AABB to
  frustum culling (`Node::computeAabb`). Any `MeshEntry::lod` works the same way. Tests:
  `tests/test_terrain_lod.cpp` (unit: selectLevel/defaultDistances/resolveLodMesh/heightAt/
  fillFrame path) + `tests/gl_smoke_terrain.cpp` (label `gl_context`; near camera -> level 0,
  far -> level > 0, lod off -> -1). Demo: `examples/terrain_screenshot` (near/far PNGs with
  printed levels) headless to PNG; references `docs/images/g20_terrain_{near,far}.png`.
  Tutorial: `docs/en/tutorials/g20_terrain_lod.md` + German translation.
  Requirement entry G20 in [docs/project/requirements.md](docs/project/requirements.md).

- **G19 — scene serialization** (`fuhglgraphics::scene::serialize`,
  `include/fuhglgraphics/scene/serialize.hpp`, `src/scene/serialize.cpp`): Scene <-> `io::Json`
  round-trip — node hierarchy (name + TRS), per-node effects (list + params), instancing and the
  pure-data components (MeshComponent entries with material params/materialId/castShadow/
  localOffset, LightComponent, DecalComponent, AnimationComponent clips) — plus
  `saveScene`/`loadScene` for .json files. GL meshes are stored as JSON mesh specs
  (e.g. `{"shape":"box","halfExtents":[..]}`) and re-created on load through a caller-provided
  `MeshResolver` into a mesh arena; `defaultShapeResolver` covers the procedural box/quad
  shapes. `io::writeJson()`/`io::writeJsonFile()` added to `io/json.*` (pretty printer, escapes,
  shortest round-trip numbers). Basis for G12 `.fasset` project files. Tests:
  `tests/test_serialize.cpp` (unit: writeJson/parseJson round-trip incl. escapes/unicode/numbers,
  full scene JSON round-trip equality, save/load file round-trip, malformed input rejected) +
  `tests/gl_smoke_serialize.cpp` (label `gl_context`; save -> patch box spec -> load with
  defaultShapeResolver -> render, checks items/lights + non-dark frame). Demo:
  `examples/serialization_screenshot` (original vs. loaded-from-file PNGs match, round-trip
  JSON equal) headless to PNG; references `docs/images/g19_serialization_{original,loaded}.png`.
  Tutorial: `docs/en/tutorials/g19_serialization.md` + German translation.
  Requirement entry G19 in [docs/project/requirements.md](docs/project/requirements.md).

- **G18 — picking / ray-casting on the scene graph** (`fuhglgraphics::scene::picking`,
  `include/fuhglgraphics/scene/picking.hpp`, `src/scene/picking.cpp`): pure CPU module (no GL) —
  `rayFromScreen()` (world ray through a pixel), `rayIntersectAabb()` (slab test, culls node
  subtrees by their world AABBs), `rayIntersectTriangle()` (Möller–Trumbore), and
  `scene::pick()` returning the nearest `PickHit` (node, mesh entry, distance, world point,
  triangle). Triangle tests run against `MeshEntry::meshData` — the CPU `MeshData` copy that
  the glTF loader now sets for every primitive (and that apps set for procedural meshes).
  Basis for editor selection/gizmos (G2/G11/G12). Tests: `tests/test_picking.cpp` (unit: ray
  construction, AABB/triangle intersection, full pick near/far/miss/null-camera) +
  `tests/gl_smoke_picking.cpp` (label `gl_context`; center-pixel pick on a rendered scene +
  marker visibility). Demo: `examples/picking_screenshot` (plaza crates, marker at the hit
  point) headless to PNG; references `docs/images/g18_picking_{marker,nomarker}.png`.
  Tutorial: `docs/en/tutorials/g18_picking.md` + German translation.
  Requirement entry G18 in [docs/project/requirements.md](docs/project/requirements.md).

- **G17 — bloom** (`include/fuhglgraphics/render/bloom.hpp`, `kBloomFrag` in
  `src/render/deferred_glsl.hpp`, "bloom" post-graph pass in the G3 renderer): after the
  particles pass and before TAA, the HDR image gets a per-channel bright-pass above the
  adjustable `bloomThreshold`, a 9-tap golden-angle blur (`bloomRadius` texels) and is added
  with `bloomStrength` (input `hdrP`, output `hdrB` consumed by the TAA pass, so the halo is
  temporally stabilized). Pure helpers `bloomBrightPass()` / `bloomTaps()` (unit-tested). New
  `render::Effect::Bloom` (kEffectCount = 19, off by default), `EffectParams::bloom*`. Tests:
  `tests/test_bloom.cpp` (unit) + `tests/gl_smoke_bloom.cpp` (label `gl_context`; HDR lamp in
  a dark scene: halo ring appears with bloom on, suppressed with threshold 100). Demo:
  `examples/bloom_screenshot` (dusk plaza, HDR lamps + sun disk) headless to PNG; references
  `docs/images/g17_bloom_{on,off,thr4}.png` (re-rendered g15/g16 references with frame-level
  effect params). Tutorial: `docs/en/tutorials/g17_bloom.md` + German translation.
  Requirement entry G17 in [docs/project/requirements.md](docs/project/requirements.md).

- **G16 — screen-space reflections (SSR)** (`include/fuhglgraphics/render/ssr.hpp`,
  `kSsrFrag` in `src/render/deferred_glsl.hpp`, "ssr" post-graph pass in the G3 renderer):
  after the lighting pass the reflection vector is marched in world space against the
  G-buffer depth (linearized compare, thickness band, binary refine on hit) and the hit HDR
  color is added masked by fresnel × (1−roughness)² × screen-edge fade × distance fade
  (pure helpers `ssrEdgeFade` / `ssrMask`, unit-tested). The pass reads `hdr/gNormal/gDepth/
  gPbr` and writes `hdrS`, which then feeds the water and particles passes. New
  `render::Effect::Ssr` (kEffectCount = 18, off by default), `EffectParams::ssr*`,
  `DeferredRenderer::ssrWetnessBoost` (G22 adds wetness on top). Tests: `tests/test_ssr.cpp`
  (unit) + `tests/gl_smoke_ssr.cpp` (label `gl_context`; mirror floor + emissive box: the
  floor region is brighter with SSR on). Demo: `examples/ssr_screenshot` headless to PNG;
  references `docs/images/g16_ssr_{on,off}.png`. Tutorial: `docs/en/tutorials/g16_ssr.md` +
  German translation. Requirement entry G16 in [docs/project/requirements.md](docs/project/requirements.md).

- **G15 — SSAO** (`fuhglgraphics::render`, `include/fuhglgraphics/render/ssao.hpp`,
  `src/render/ssao.cpp`): a new post-graph pass `ssao` runs before the lighting pass —
  world-position reconstruction from the G-buffer depth, a deterministic hemisphere kernel
  (`ssaoKernel(samples, seed)`, per-pixel rotation via `ssaoRotation`, `linearizeDepth` for the
  depth compare, range check + bias) written into the `ssao` resource (RG16F, `.r`), sampled
  by the lighting pass on unit 6 (`uSsao`/`uSsaoEnabled`) multiplying the material AO. New
  `render::Effect::Ssao` (kEffectCount = 17, off by default), `EffectParams::ssa*`,
  `DeferredRenderer::texSsao()`. Tests: `tests/test_ssao.cpp` (unit: kernel/rotation/
  linearization) + `tests/gl_smoke_ssao.cpp` (label `gl_context`; SSAO on vs off differ and
  darken). Demo: `examples/ssao_screenshot` headless to PNG; references
  `docs/images/g15_ssao_{on,off}.png`. Tutorial: `docs/en/tutorials/g15_ssao.md` + German
  translation. Requirement entry G15 in [docs/project/requirements.md](docs/project/requirements.md).

- **G14 — GPU skinning** (`fuhglgraphics::anim::GpuSkinner`, `include/fuhglgraphics/anim/gpu_skinner.hpp`,
  `src/anim/gpu_skinner.cpp`): the G6 "future work" — a PIMPL class owning one skinned mesh's GPU side:
  a VAO with the bind-pose vertices (standard layout, attribs 0..3) plus JOINTS_0/WEIGHTS_0 as float4
  attributes (locations 5/6) and an SSBO with the joint matrix palette (binding 0).
  `DeferredRenderer` compiles a GLSL-430 skinning variant of the G-buffer vertex shader
  (`kGBufferVertSkin`, `skin = Σ wᵢ·uPalette[jᵢ]`) on GL >= 4.3 and draws the skinner instead of the
  plain mesh when the new `render::Effect::GpuSkinning` is enabled (capability-gated, pure
  `effectSupported()`; CPU fallback `skinMeshCpu` below 4.3 / when off). Scene wiring:
  `MeshEntry::gpuSkin` -> `FrameData::skins` (parallel to `view.items`) ->
  `DeferredRenderer::render(..., skins)`; `MeshEntry::meshData` stores the CPU `MeshData`
  (set by the glTF loader for every primitive — also used by G18 picking). glTF:
  `instantiateGltf()` creates one `GpuSkinner` per skinned primitive on GL >= 4.3
  (`GltfGpuResources::gpuSkins`). `render::Effect` gained `GpuSkinning` (kEffectCount = 16) +
  `effectFromName()`. Tests: `tests/test_render.cpp` (unit: registry/capability/effectFromName) +
  `tests/gl_smoke_gpu_skin.cpp` (label `gl_context`, skips with 77 below GL 4.3; two palettes
  differ with the effect on, identical with it off). Demo: `examples/gpu_skinning_screenshot`
  (robot arm bent via the palette on the GPU) headless to PNG; reference images
  `docs/images/g14_gpu_skinning_{on,off}.png`. Tutorial: `docs/en/tutorials/g14_gpu_skinning.md` +
  German translation. Requirement entry G14 in [docs/project/requirements.md](docs/project/requirements.md).

- **G13 — realistic water** (`fuhglgraphics::water`, `include/fuhglgraphics/water/water_surface.hpp`,
  `src/water/water_surface.cpp`): `water::WaterSurface` — a Gerstner-wave grid mesh
  (`create(resolution, size)`) with shading parameters (deep/shallow/foam colors, fresnel F0,
  reflection strength, distortion, crest + shore foam, sun glint), animated via `update(dt)`.
  The pure CPU twin `evalGerstner()` (displacement + analytic wave normal) and
  `reflectionMatrix()` / `waterPlaneFromModel()` are unit-tested (`tests/test_water.cpp`).
  G3 renderer extension (`render::Effect::Water`, `DeferredRenderer::render(..., water)`):
  a planar-reflection pass renders the scene (without the water) from the mirrored camera,
  clipped at the water plane, into an RGBA16F target (`reflectionTexture()`, resolution =
  internal size * `waterReflectionScale`); the water mesh stays out of the G-buffer and is
  shaded in a new "water" post pass of the HDR chain (lighting → water → particles → TAA →
  upscale → tonemap): Gerstner displacement + analytic normal in the vertex shader,
  fresnel mix of the planar reflection and the refraction (scene HDR, normal-distorted,
  depth-absorbed), wave-crest foam ("Gicht") + G-buffer-depth shore foam, sun glint, fog,
  manual depth test against the G-buffer depth. G9 integration: `scene::WaterComponent` →
  `FrameData::water` → `render(..., frame.water)`; the node transform places the water
  plane and the node AABB is padded by the max wave height. With the effect off, the water
  mesh falls back to plain G-buffer PBR. Tests: `tests/test_water.cpp` (unit) +
  `tests/gl_smoke_water.cpp` (headless GL, label `gl_context`, skips with 77 without GL).
  Demo: `examples/water_screenshot` (lake scene: terrain basin, rocks, shore trees, cloud
  sky + IBL, sun, fog) headless to PNG; reference images `docs/images/g13_water_*.png`.
  Tutorial: `docs/en/tutorials/g13_water.md` + German translation. Requirement entry G13
  in [docs/project/requirements.md](docs/project/requirements.md).

### Changed

- **G13 water tuning**: sharper surface reflection — the water shader now adds a crisp
  sky-cubemap mirror term (sampled by the reflected ray, plus the sun disk, weighted by the
  full fresnel) on top of the planar reflection, the reflection target resolution raised
  (`waterReflectionScale` 0.5 → 0.75), slightly higher base reflectance (`fresnelF0`
  0.02 → 0.035) and lower distortion (`distortion` 0.12 → 0.02, `refractionDistortion`
  0.06 → 0.035). Much less foam: `foamCrestStart` 0.72 → 0.95, `foamCrestSoftness`
  0.18 → 0.04, `shoreFoamWidth` 1.2 → 0.3, `foamStrength` 1.0 → 0.3. Reference images
  re-rendered with the new defaults (`g13_water_*`, plus the other water scenes the CI
  screenshot diff compares: `cave_*`, `g24_noise_*`, `sunrise_*`) and all
  `docs/images/*.png` losslessly re-compressed with `docs/compress_png.py`
  (44 MB → 22 MB).

### Planned

- **G12 — asset creator Qt tool** — design agreed, implementation in phases after review:
  `tools/asset_creator/` (executable `fuhglgraphics_asset_creator`, built with
  `FUHGLGRAPHICS_WITH_QT=ON` + new option `FUHGLGRAPHICS_BUILD_TOOLS`) to create/load/edit
  assets: data-structures panel (scene tree + inspector + asset browser), viewport with
  editing tools on the G3 `DeferredRenderer`, LLM chat over MCP (stdio JSON-RPC 2.0,
  configurable server command). Project files are own `.fasset` JSON. Design doc:
  [docs/editor/overview.md](docs/editor/overview.md); requirement entry G12 in
  [docs/project/requirements.md](docs/project/requirements.md).

### Added

- **G2 editor building block — GL viewport widget** (`fuhglgraphics::editor::GlViewportWidget`,
  `include/fuhglgraphics/editor/gl_viewport_widget.hpp` + `editor/gl_viewport_widget.cpp`,
  built only with `FUHGLGRAPHICS_WITH_QT=ON`): minimal `QOpenGLWidget` that owns the GL context
  lifecycle (initializeGL/resizeGL/paintGL delegated to injected handlers — MVC view) plus
  on-demand rendering (`requestRender()` dirty flag), a `setMaxFps()` frame-rate limiter
  (paced `QTimer`), VSync via swap interval, MSAA + requested GL version on the surface format,
  device-pixel resize reporting, smoothed fps/frame-time stats via `frameRendered()` (G10 HUD
  input), `grabFrame()` screenshots, and `glInitialized()` / `glAboutToBeDestroyed()` lifecycle
  signals. PIMPL, no exceptions (bool + log). Unit test `tests/test_editor_widget.cpp`
  (offscreen, label `unit`, WITH_QT only).
- **G3 — deferred renderer** (`fuhglgraphics::render::DeferredRenderer`,
  `include/fuhglgraphics/render/deferred_renderer.hpp`, `src/render/`): extended G-buffer
  (albedo+normal, metallic/roughness/AO, HDR emissive, motion vectors, material ID — layout
  in `render/gbuffer.hpp`; optional MSAA with per-attachment resolve), PBR lighting reusing
  FuhGLCore lights (`LightBlock` UBO), `ShadowMap`/`CascadeShadowMap` shadows and IBL
  (`render::Environment`), plus its own post chain on `fuhgl::render::RenderGraph`:
  TAA (Halton jitter + motion-vector history) → FSR1-style EASU+RCAS upscaling
  (`setRenderScale`) → ACES tonemap, with per-effect toggles and F39/F40-style capability
  gating (`render/effects.hpp`). Per-item material IDs via `render(scene, &materialIds)`
  land in the G-buffer MaterialId attachment (preparation for G8 decals).
  Tests: unit tests for the pure parts (`tests/test_render.cpp`, label `unit`) + headless
  GL smoke test (`tests/gl_smoke_render.cpp`, label `gl_context`, skips with exit code 77
  without GL). Screenshot tool `examples/screenshot` renders the demo scene headless
  (surfaceless EGL) to PNG; reference images in `docs/images/`
  (`g3_deferred_1280x720.png`, `g3_deferred_upscale_0.6.png`, `g3_deferred_nofx.png`).
  G3 tutorial in `docs/en/tutorials/g3_deferred_renderer.md` + German translation.
  New CMake option `FUHGLGRAPHICS_BUILD_EXAMPLES` (default ON).
- **G9 — scene graph** (`fuhglgraphics::scene`, `include/fuhglgraphics/scene/`,
  `src/scene/`): `Scene` owns the root `Node`; nodes have a local TRS transform, children
  and a polymorphic component list (`attach<T>` / `find<T>` / `findAll<T>` / `detach`).
  `MeshComponent` holds **several `MeshEntry` meshes per node** — each with its own local
  offset, LOD, `castShadow` flag, material ID and material parameters incl. **albedo +
  normal-map textures per mesh** (explicit preset material or inline fields synced into an
  owned preset). `LightComponent` places a `fuhgl::render::Light` at the node's world
  transform; `CameraComponent` provides the camera for `fillFrame(frame, nullptr, w, h)`.
  Every node carries an **`Effects` object** (`std::vector<render::Effect>` +
  `EffectParams`): `Scene::fillFrame()` merges them per frame (union of the lists, the
  last-visited node's parameters win) and `Effects::applyTo(renderer)` pushes them onto the
  G3 `DeferredRenderer`. **Instancing is a node property** (`Node::instancing`:
  grid/random layouts via `makeLocalInstances()`, one instanced draw call per mesh entry).
  World matrices + world AABBs are maintained for **frustum culling**. `Scene::fillFrame()`
  produces a `FrameData` (SceneView + parallel `materialIds` / `castShadow` + merged
  `Effects`) that is rendered via `renderer.render(frame.view, &frame.materialIds,
  &frame.castShadow)` — the G3 renderer gained the per-item `castShadow` filter for the
  shadow depth pass and normal-map support in the G-buffer pass (derivative-based tangent
  frame, unit `kTextureUnitNormalMap`).
  Tests: `tests/test_scene.cpp` (unit: TRS/world matrices, effects merge, instancing
  layouts, components, fillFrame incl. culling) + `tests/gl_smoke_scene.cpp` (label
  `gl_context`, skips with 77). New tool `examples/scene_screenshot` renders the G9 demo
  scene headless to PNG with CLI effect switches; reference images `docs/images/g9_*.png`
  (`g9_scene_graph.png` all effects, `g9_no_shadows.png`, `g9_no_ibl.png`,
  `g9_upscale_scale0.6.png`, `g9_no_effects.png`). G9 tutorial in
  `docs/en/tutorials/g9_scene_graph.md` + German translation.
- **G3 extensions — sky cubemap + god rays**: `DeferredRenderer::setSkyCubemap(&cube)`
  renders a sky cubemap for background pixels in the lighting pass (unit
  `kTextureUnitSkyCube` = 11) instead of the gradient; `renderer.godRays` adds god rays
  in the tonemap pass (radial blur toward the sun's screen position, weighted toward the
  sun end, occlusion-tested against the G-buffer depth passed as a second pass input —
  geometry casts real light shafts; the sun disk comes from the first directional light).
  Covered by `tests/gl_smoke_scene.cpp` (sky cubemap sampled in the background; god rays
  strictly brighten the frame). New tool `examples/landscape_screenshot`: G9 landscape
  (heightmap terrain + ~170 two-mesh tree nodes, procedural fBm cloud sky cubemap also
  baked as IBL env, low warm sun, distance fog, CSM shadows, god rays) with CLI switches
  (`--no-rays/--no-fog/--no-clouds/--no-shadows/--no-ibl`); reference images
  `docs/images/g9_landscape_sky_sun_fog_rays.png` and `g9_landscape_no_rays.png`,
  rendered by the CI `docs-screenshots` job too.
- Initial skeleton with agreed requirements G1–G11 in
  [docs/project/requirements.md](docs/project/requirements.md) plus the dependency wiring:
  CMake ≥ 3.20 static library `fuhglgraphics` (alias/export
  `FuhGlGraphics::fuhglgraphics`, install + `find_package(FuhGlGraphics)`),
  direct FuhGLCore dependency resolved via
  `-DFUHGLGRAPHICS_FUHGLCORE_DIR=<path>` (add_subdirectory) →
  `find_package(FuhGLCore)` → FetchContent fallback from
  `github.com/FuhMhanShu/FuhGLCore` (`FUHGLGRAPHICS_FUHGLCORE_GIT_TAG`, default
  `main`); optional Qt6 (`FUHGLGRAPHICS_WITH_QT=ON` default, OFF = Qt-free
  headless core); options `FUHGLGRAPHICS_BUILD_TESTS` /
  `FUHGLGRAPHICS_ENABLE_HARDENING`; version API
  (`include/fuhglgraphics/version.hpp`, `src/version.cpp`) + umbrella header
  `graphics.hpp`; mini test runner with unit tests (`ctest -L unit`);
  docs (README.md/README.de.md, docs/ with language picker, USER_GUIDE.md,
  DEVELOPMENT.md, Doxyfile, en/de tutorial placeholders), CI matrix
  (Linux with Qt6, win/mac Qt-free), SECURITY.md, .gitignore.
- qmake support: `FuhGlGraphics.pro` builds the standalone static library
  (`qmake6 "FUHGLCORE_DIR=/path/to/FuhGLCore" FuhGlGraphics.pro && make` →
  `libfuhglgraphics.a`), pulling in FuhGLCore via `fuhglcore.pri`
  (`FUHGLCORE_DIR` as qmake var or environment, `error()` when unset);
  `FUHGLGRAPHICS_WITH_QT=1` (default) adds `QT += widgets openglwidgets` +
  `automoc` + `FUHGLGRAPHICS_WITH_QT=1`, `0` builds the Qt-free headless core.
  Source lists use per-directory globs (no `**`, which expands to nothing on
  some Qt6 qmake versions).
- **G4 — glTF 2.0 asset loading** (`fuhglgraphics::io`, `include/fuhglgraphics/io/`,
  `src/io/`): own minimal JSON parser + base64 (`io/json.hpp`, no nlohmann) and
  `io::loadGltf(path)` for .gltf (JSON) and .glb (binary container) — buffers (external
  .bin, embedded base64 data-URIs, GLB BIN chunk), bufferViews/accessors (all component
  types, normalized, strided, sparse), primitives (TRIANGLES/STRIP/FAN with
  POSITION/NORMAL/TEXCOORD_0/COLOR_0 + indices → FuhGLCore `render::MeshData`),
  `KHR_materials_pbrMetallicRoughness` (factors + baseColor/normal textures, alphaMode,
  doubleSided), images (external/embedded; PNG/JPEG → RGBA8 via Qt QImage when
  `WITH_QT=ON`, else factors only), samplers, nodes (TRS + matrix→TRS), scenes.
  `io::instantiateGltf(asset, scene, gpu, parent)` maps the default scene onto the G9
  scene graph with GL resources (one `render::Mesh` per primitive, preset materials with
  textures, one `MeshEntry` per primitive, `castShadow = true`, running material IDs).
  bool+log errors, no exceptions; no vendored third-party assets (tests use generated
  fixtures in `tests/gltf_fixture.hpp`). Tests: `tests/test_io.cpp` (unit) +
  `tests/gl_smoke_gltf.cpp` (label `gl_context`, skip 77; with `WITH_QT=ON` also a PNG
  decode roundtrip). New tool `examples/gltf_demo` (`--model x.glb --out shot.png ...`)
  renders any glTF model headless to PNG; reference images `docs/images/g4_*.png`
  (Kenney CC0 ship/chest, pinned commit — see the G4 tutorial). G4 tutorial in
  `docs/en/tutorials/g4_gltf_loader.md` + German translation.
- **G3 shadows on the FuhGLCore F45 shadow kit** (requires FuhGLCore >= `9fc991c`, PR #42
  "shadow kit"): `ShadowMap`/`CascadeShadowMap` are now thin wrappers over
  `ShadowTarget`; the G3 `DeferredRenderer` gained `setShadowFilter(ShadowFilter)`
  (Pcf3x3 legacy / PoissonPcf / Pcss / Vsm — VSM renders RGBA32F moments into an extra
  attachment), `shadowSnapToTexels` (texel-snapped cascade VPs, no swimming),
  `shadowCascadeBlend` (cross-fade near the splits), normal-offset bias, and the GLSL
  snippets are composed from `fuhgl/render/shadow_glsl.hpp` (`kSkFuncs`). New:
  `enablePointShadow()` (F46 `CubeShadowMap` for one point light, Effect::PointShadows)
  and `contactShadowsEnabled` (screen-space raymarched contact shadows against the
  G-buffer depth in the lighting pass, Effect::ContactShadows). `render::Effect` gained
  `PointShadows` + `ContactShadows` (kEffectCount = 9); `scene::EffectParams` gained
  shadowFilter/snap/cascadeBlend/lightSize/minVariance/normalOffset/pcfRadius, applied
  by `Effects::applyTo()`. Sky cubemap moved from texture unit 11 to 16 (kit uses 11–15).
  `examples/landscape_screenshot` gained `--shadow-filter/--cascade-blend/--light-size/
  --point-shadows/--contact-shadows/--no-snap`; new reference images
  `docs/images/g9_landscape_shadowkit_{pcss,vsm,pcf3x3,lamp}.png`; gl_smoke_render now
  exercises all filters + point/contact shadows. Docs: USER_GUIDE, REQUIREMENTS §6,
  G9 tutorials (en/de) embed the new screenshots; CI docs-screenshots renders them.
- **G5 — GPU particle system** (`fuhglgraphics::particles`, `include/fuhglgraphics/particles/`,
  `src/particles/`): `ParticleSystem` (PIMPL) with emitter + integrate compute shaders over
  an SSBO on GL >= 4.3 (same pattern as FuhGLCore's GpuCuller — the SSBO doubles as the
  divisor-1 instance-attribute buffer), rendered as instanced camera-facing billboards;
  on GL 3.3–4.2 the identical math runs on the CPU (`CpuSim`, pure/unit-tested) and streams
  into a dynamic VBO. The G3 DeferredRenderer gained a "particles" post pass (hdr -> hdrP,
  before TAA): additive/alpha blend, radial falloff, life fade, soft-particle depth fade
  against the G-buffer depth. New `render::Effect::Particles` (kEffectCount = 10); G9
  integration via `scene::ParticleEmitterComponent` -> `FrameData::particleSystems` ->
  `DeferredRenderer::render(..., &particleSystems)`.
  Tests: `tests/test_particles.cpp` (unit: CpuSim) + `tests/gl_smoke_particles.cpp`
  (gl_context: gpu() vs GL version, aliveCount, brighter emitter region, no GL error).
  New tool `examples/particles_screenshot` (`--kind fire|smoke|pollen|all`) with reference
  images `docs/images/g5_particles_{fire,smoke,pollen,all_nofx}.png`. G5 tutorial en/de;
  USER_GUIDE/REQUIREMENTS/READMEs/DEVELOPMENT updated; CI docs-screenshots renders them.
- **G6 — animation/skinning** (`fuhglgraphics::anim`, `include/fuhglgraphics/anim/animation.hpp`,
  `src/anim/animation.cpp`): `AnimationClip`/`TrsChannel` (keyframe channels per node
  name; translation/scale lerp, rotation `fuhgl::math::slerp`), `AnimationPlayer`
  (`addClip`, `play(name, LoopMode::Once|Loop|PingPong, speed)`, `update(dt)`, `applyTo(scene)`
  / node-map overload — writes the sampled TRS into the named nodes; PingPong mirrors via
  the speed sign), `Skeleton` (joint node indices + inverse bind matrices,
  `updatePalette(jointNodePtrs)` → palette = jointWorld * IBM) and CPU skinning
  `skinMeshCpu(base, SkinWeights, palette, out)` (the requirement allows "CPU or GPU";
  a GPU matrix-palette SSBO in the G3 G-buffer pass on GL >= 4.3 is future work).
  G4 extension: glTF `animations[]` (channels/samplers → clips) and `skins[]` (joints +
  inverseBindMatrices) plus JOINTS_0/WEIGHTS_0 on primitives are parsed into
  `GltfAsset::{animations, skins, ...}`; `instantiateGltf()` maps them onto
  `GltfGpuResources::{player, skeletons, nodePtrs, skinnedMeshes}`. G9:
  `scene::AnimationComponent` holds an `anim::AnimationPlayer`.
  Tests: `tests/test_anim.cpp` (unit: sampling, loop modes, applyTo, skinMeshCpu) +
  `tests/test_io.cpp` extended (fixture now carries a clip + skin; index winding fixed to
  CCW) + `tests/gl_smoke_anim.cpp` (gl_context: fixture .glb → player/skeletons/
  skinnedMeshes, CPU-skinned vertex check, rendered frames at t=0 vs t=1 differ).
  New tool `examples/animation_screenshot` (`--out shot.png [--time 0.7] [--frames 16]
  [--no-shadows] [--no-rays] ...`): 2-joint skinned robot arm (CPU palette) + waving flag,
  reference images `docs/images/g6_animation_{bend,straight,nofx}.png`. G6 tutorial
  en/de; USER_GUIDE/REQUIREMENTS/READMEs/DEVELOPMENT updated; CI docs-screenshots renders
  them.
- **G7 — light probes / SH irradiance GI** (`fuhglgraphics::probes`,
  `include/fuhglgraphics/probes/light_probes.hpp`, `src/probes/light_probes.cpp`):
  `LightProbeGrid` — regular grid of SH L2 irradiance probes over an AABB, baked on the
  CPU (`bake(BakeInput)`: fibonacci-sphere rays vs a world-space `ProbeTriangle` soup,
  one bounce = sky via `skyRadiance(dir)` callback + direct lights with shadow-ray
  occlusion; projected with `shProject`; `shIrradiance` evaluates E(n) = sum A_l c_lm
  Y_lm(n), constant radiance L -> E = pi*L, unit-tested). GL side (GL 3.3 baseline): the
  27 floats per probe are packed into seven RGBA16F 3D textures (units 17..23) and
  sampled with hardware trilinear interpolation in the G3 lighting pass; upload is lazy
  in `render()`. With `render::Effect::LightProbes` (kEffectCount = 11) the diffuse
  ambient becomes `kD * albedo * (E(N)/pi) * ao * lightProbeStrength` (IBL keeps its
  specular part) — diffuse indirect light / color bleeding. G9:
  `scene::LightProbeComponent` -> `FrameData::lightProbes` ->
  `DeferredRenderer::render(..., lightProbes)`; `EffectParams::lightProbeStrength`.
  Tests: `tests/test_probes.cpp` (unit) + `tests/gl_smoke_probes.cpp` (gl_context: upload,
  render on vs off differ, frame brighter with probes, no GL error).
  New tool `examples/probes_screenshot` (colored-wall courtyard, `--no-probes/
  --no-shadows/--no-rays`) with reference images `docs/images/g7_probes_{on,off,nofx}.png`
  (pixel-verified: sky unchanged, shadowed floor brighter, per-channel color bleeding).
  G7 tutorial en/de; USER_GUIDE/REQUIREMENTS/READMEs/DEVELOPMENT updated; CI
  docs-screenshots renders them.
- **G8 — decals / projected textures** (`render::Decal` in
  `include/fuhglgraphics/render/decals.hpp`; decal pass in `src/render/deferred_renderer.cpp`,
  `kDecalVert/kDecalFrag` in `src/render/deferred_glsl.hpp`): oriented box decals projected
  into the G-buffer albedo + normal attachments between the geometry pass and the lighting
  pass. The fragment shader reconstructs the world position from the G-buffer depth, keeps
  pixels inside the box, gates on the G-buffer MaterialId (`materialIdMask`), projects onto
  the dominant face axis of the surface normal and mixes albedo/normal in. Sorted
  back-to-front, capped at `render::kMaxDecals` = 16 (one-time warning), after the MSAA
  resolve when MSAA is on. New `render::Effect::Decals` (kEffectCount = 12);
  `DeferredRenderer::render(..., decals)` trailing parameter. Pure `render::decalProject()`
  helper (unit-tested). G9: `scene::DecalComponent` -> `FrameData::decals`.
  Tests: `tests/test_render.cpp` (decalProject: containment, dominant-axis UV, rotated
  boxes) + `tests/gl_smoke_decals.cpp` (gl_context: mark appears only with the effect on,
  material-ID mask gates it, no GL error).
  New tool `examples/decals_screenshot` (plaza with bullet-hole decals on ground + wall and
  a red ring marking; `--no-decals/--no-shadows/--no-rays`) with reference images
  `docs/images/g8_decals_{on,off,nofx}.png` (pixel-verified: red marking present only with
  decals on). G8 tutorial en/de; USER_GUIDE/REQUIREMENTS/READMEs/DEVELOPMENT updated; CI
  docs-screenshots renders them.
- **G10 — quick upgrades (roadmap 7)**, the remaining open items (MSAA wiring+test,
  CSM penumbra hardening and FSR1-style temporal upscaling already landed with G3/#4):
  - **DoF bokeh** (`render::Effect::Dof`, kEffectCount = 14): new post-graph pass "dof"
    between upscale and tonemap (`kDofFrag` in `src/render/deferred_glsl.hpp`,
    `DeferredRenderer::drawDof`) — CoC from the linearized G-buffer depth, hexagonal bokeh
    gather (6 full-ring + 6 half-ring taps); plain copy when off. Params
    `EffectParams::dofFocusDist/dofStrength/dofMaxCoC` via `Effects::applyTo()`.
  - **Mini debug HUD** (`render::DebugHud`, `include/fuhglgraphics/render/debug_hud.hpp`,
    `src/render/debug_hud.cpp`, PIMPL over FuhGLCore's TextRenderer with the embedded 8x8
    font): fps (FpsCounter), frame ms, per-effect on/off lines; `render::Effect::DebugHud`;
    drawn by `render()` after the post graph into `output()` (NOT as a graph pass —
    resolvePassOrder is LIFO for independent passes and would run it before tonemap);
    `renderer.hud().fps()` / `renderer.lastFrameMs()`.
  - **CI screenshot perceptual diff**: `docs/screenshot_diff.py` (pure python3, zlib +
    struct, no PIL) compares `docs/images/ci/*.png` against the checked-in references in
    `docs/images/` with a PSNR threshold and fails the `docs-screenshots` job below it.
  Tests: `tests/test_render.cpp` (kEffectCount = 14, effect names) +
  `tests/gl_smoke_g10.cpp` (gl_context: DoF on/off blurs the near crate, HUD changes the
  top-left pixels, hud created, no GL error).
  New tool `examples/dof_screenshot` (`--focus 9 --no-dof --hud ...`) with reference
  images `docs/images/g10_{dof_on,dof_off,hud}.png` (verified: foreground pillar blurred,
  background sharp; HUD panel readable top-left). G10 tutorial en/de;
  USER_GUIDE/REQUIREMENTS/READMEs/DEVELOPMENT updated; CI renders the G10 images and runs
  the screenshot diff.
