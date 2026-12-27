# Generator catalog (roadmap increment PA-3a)

`fuhglgraphics/procedural/asset_catalog.hpp` is the one place that says **which content generators exist,
which kinds and parameters they accept, which version they are at**, and that can write down one asset as a
small JSON *definition*. Editors, MCP tools and game projects store the definition, not the mesh: the same
definition gives the same asset on every machine (CPU only, no GL).

> Naming: the roadmap calls this increment PA-3a. The changelog also uses "PA-3a ... PA-3f" for the shipped
> weathering / overgrowth / ruins / cave features (see the note in the [content-track plan](procedural-game-assets.md)).

Generators in the catalog:

| Id | Output | Kinds | Docs |
| --- | --- | --- | --- |
| `prop.medieval`, `prop.antique`, `prop.modern` | `PropAsset` | 30 each | [medieval props](medieval-props.md), [period props](period-props.md) |
| `level.dungeon` | `DungeonLevel` | one: `level` | [dungeon levels](dungeon-levels.md) |
| `level.cave` | `CaveLevel` | one: `level` | [cave levels](cave-levels.md) |

`AssetGeneratorInfo::output` says which `generateAsset` overload runs a generator (`PropAsset&`, `DungeonLevel&`,
`CaveLevel&`); the wrong overload is an error and changes nothing. A level has no "kind", so its single kind is
`level`, which keeps the definition layout the same for every generator.

## What a definition holds

```cpp
#include <fuhglgraphics/procedural/asset_catalog.hpp>
namespace pg = fuhglgraphics::procedural;

std::string err;
pg::AssetDefinition d;            // generator + kind + seed + params; "kind" is a stable key,
                                  // see findAssetGenerator(id)->kinds
pg::assetDefinitionFromString(R"({"generator": "prop.medieval", "kind": "chest", "seed": 7,
                                  "params": {"wear": 0.6, "wood": "walnut"}})", d, &err);
                                  // params: only what differs from the defaults

if (!pg::validateAssetDefinition(d, &err)) { /* err: "params.scale: 9 is above the maximum 4" */ }

pg::PropAsset asset;                                  // LOD chain, sockets, colliders, light hints, contentHash
pg::generateAsset(d, asset, &err);

std::string text = pg::assetDefinitionToString(d);    // the file below
```

```json
{
  "format": "fuhglgraphics.asset", "formatVersion": 1,
  "generator": "prop.medieval", "generatorVersion": 1, "kind": "chest", "seed": 7,
  "params": { "scale": 1, "variation": 0.5, "wear": 0.6, "wood": "walnut",
              "radialSegments": 16, "lodCount": 3, "lit": true }
}
```

The written file is **complete**: every parameter appears, so it does not change when a default changes.

## Identity

| Name | Example | Meaning |
| --- | --- | --- |
| `assetTypeId` | `prop.medieval:chest` | the kind of asset; stable forever |
| `assetInstanceKey` | `prop.medieval:chest@v1#9c1e5b0a7d3f2e41` | type + generator version + hash of seed and the **resolved** parameters; the cache key |

Two definitions that differ only in leaving a default out versus writing it share one instance key. A change of
the generator version, the seed or any parameter changes it. `PropAsset::contentHash` (the hash of the generated
geometry) stays the check that two builds really produced the same asset.

## Parameters and validation

`assetGenerators()` lists every generator with its `kinds` and its `params` (`AssetParamSpec`: key, type, minimum,
maximum, default, enum values, one line of documentation), so a UI can build its controls from the catalog instead of
hard-coding them. The ranges are the ones the generators enforce.

Props (all three generators take the same seven parameters):

| Parameter | Type | Range / values | Default |
| --- | --- | --- | --- |
| `scale` | float | 0.25 .. 4 | 1 |
| `variation` | float | 0 .. 1 | 0.5 |
| `wear` | float | 0 .. 1 | 0.25 |
| `wood` | enum | `oak`, `pine`, `walnut` | `oak` |
| `radialSegments` | int | 6 .. 48 | 16 |
| `lodCount` | int | 1 .. 3 | 3 |
| `lit` | bool | | true |

Levels (parameter names are the field names of `DungeonLevelParams` / `CaveLevelParams`; the generator headers
document each one, and `assetGenerators()` carries the range and one line per parameter):

- `level.dungeon`: `era` (`modern|medieval|antique`), `gridWidth`, `gridDepth`, `roomCount`, `loops`,
  `largeRoomChance`, `cellSize`, `corridorLength`, `corridorWidth`, `wallHeight`, `wallThickness`, `portalHeight`,
  `doorChance`, `ornate`, `furnish`, `ceilings`, `mixChapel`, `mixPrison`, `mixKitchen` (shares 0..1 of rooms that
  become chapels, prisons and kitchens), `maxPerType`, `roomTypes` (a list, see below).
- `level.cave`: `era`, `chamberCount`, `loops`, `spacing`, `minRadius`, `maxRadius`, `heightVariation`,
  `terraceChance`, `wetness`, `stoneDensity`, `formations`, `furnish`, `cutawayHeight`, `voxelSize`,
  `shellThickness`, `river`, `crystals`, `mushrooms`, `drips`, `fog`, `atmosphere`, `lightShafts`, `dust`, `caustics`,
  `detail`, `mineShare`, `timberSpacing`, `rails`, `carts`, `mineStorage`, `collapse` (mine galleries), `streamCount`, `lakes`, `lakeSize`, `flooded`,
  `bridges`, `greatHalls`, `greatRadius`, `rugged` (water and vast halls, see [cave levels](cave-levels.md)).

Some rules tie parameters together; the catalog checks them with the same arithmetic as the generators and names
the offender: `roomCount` at most `gridWidth * gridDepth`; `portalHeight` at most `wallHeight - 0.3`; a single-cell
room needs 4 m of interior (`cellSize - corridorLength - 2 * wallThickness`) and `corridorWidth` at most that interior
minus 1.6; `maxRadius` at least `minRadius`; `cutawayHeight` is 0 or 2..10; `spacing` at least `1.6 * maxRadius`. 

### Room roles (`roomTypes`)

The dungeon definition can set the role of single rooms after the generator chose one:

```json
"params": { "roomCount": 9, "roomTypes": [ {"room": 3, "type": "vault"}, {"room": 5, "type": "workshop"} ] }
```

`type` is `hall`, `chamber`, `storage`, `vault`, `workshop`, `chapel`, `prison` or `kitchen`; the entrance (room 0) and the exit cannot be changed and
cannot become another room's role. Every entry has exactly the keys `room` and `type`, a room is listed at most once,
and `room` must be below `roomCount`; the error names the entry (`params.roomTypes[1].room: room 2 is listed twice`).
The room graph stays the same (`topologyHash`), furnishing, lights and doors follow the role
([room type overrides](dungeon-levels.md#room-type-overrides)). The list is stored **sorted by room**, so the order you
write never changes the asset or its instance key, and an empty list (the default) is not part of the key: definitions
made before the parameter existed keep their keys. In the editor's Catalog tab the row takes `3:vault, 5:workshop`.

A level that fails only while generating (for example a cave volume too large for the voxel size) reports the
generator's own message from `generateAsset`.

Validation is **strict**: an unknown generator, kind or parameter, a wrong type, a fraction in an integer, an
out-of-range value, an unknown enum name, an unknown file key, or a file or generator version newer than the build is
an error that names the key (`params.wood: expected one of oak|pine|walnut`). Values are never clamped, and a failed
load or `generateAsset` leaves its output untouched.

## Versions

`generatorVersion` in a file is the version the asset was made with (`0` in code means "the current one").
`assetDefinitionStale()` is true for a definition made with an **older** generator: it still generates, but not
necessarily the same asset, so a cached result has to be rebuilt and the user told. A newer version than the build is
rejected. `formatVersion` versions the file layout itself.

## Generated assets in a project

A `.fgasset` file in a project is an asset definition (the file layout above; a minimal one is
`{"generator": "prop.antique", "kind": "amphora"}`). `fuhglgraphics/content/generated_asset.hpp` makes it a
normal asset of the [asset pipeline](../developer/asset-pipeline.md):

```cpp
#include <fuhglgraphics/content/generated_asset.hpp>
namespace content = fuhglgraphics::content;

fuhglgraphics::assets::AssetDatabase db;
content::registerGeneratedAssetImporter(db);       // before scan()
db.open(projectRoot, cacheDir);
db.scan();
db.importChanged();                                // generates what is new or changed, once

std::vector<unsigned char> glb;
db.load(record.id, glb);                           // the generated asset as a binary glTF
content::GeneratedAssetInfo info;
content::readGeneratedAssetInfo(glb.data(), glb.size(), info);   // typeId, instanceKey, contentHash, definition
```

- **Cache.** An unchanged `.fgasset` is not generated again, in this session or the next. The importer version
  contains the version of every generator in the catalog, so a generator change re-imports exactly the generated
  assets (a definition made with an older generator is imported with the current one and flagged `stale`).
- **Export.** The derived bytes are an ordinary `.glb` (props: one LOD 0 mesh; dungeon and cave levels: one mesh node
  per part; vertex colors and the cave materials' metallic / roughness / emissive values included).
  `buildGeneratedAssetGlb(definition, glb)` makes the same bytes without a project.
- **Identity.** The glb carries `asset.extras.fuhglgraphics` with the type id, instance key, content hash,
  generator version, `stale` and the complete definition, so a file that was copied out of the cache still
  says what it is and how to make it again.
- **Not in the glTF:** sockets, colliders, light hints, articulated parts and the room / chamber graphs (glTF has
  no place for them). A consumer that needs them calls `generateAsset()` with the definition from the extras.
- **Errors.** A broken definition fails the import of that file only; the record's `error` holds the catalog's
  message (`props/broken.fgasset: params.scale: 9 is above the maximum 4`), and the file is retried when it changes.

## Editor

The editor's **Catalog** tab writes `.fgasset` files (*Save .fgasset*); a double-click or a drop of such a file in the
Assets tab adds the asset as one undoable group node ([user guide](../editor/user-guide.md#assets-tab)).

## MCP tools

`asset_catalog` (the list above as JSON, optionally one generator) and `asset_generate` (a definition in, the
instance key, content hash, complete definition, `stale` flag and statistics out; `attach: true` adds the geometry to
the scene as one group node and **one undoable step**) go through the same validation and `generateAsset` as the C++ API:
there is no second generation path. The editor's **Catalog** tab is a third front end on the same tool.
Examples: [console cookbook](../editor/console-cookbook.md#props-and-levels-from-the-generator-catalog).

## Not yet (next slices)

- Migration of definitions between generator versions (there is only version 1 so far).

Tests: `tests/test_generated_asset.cpp` (importer, cache hits, re-import, errors, glb round trip) and
`tests/test_asset_catalog.cpp` (all 90 prop kinds and both level generators: definition round trip, same
`contentHash` as the generator called directly; strictness and cross-parameter rules; identity). Roadmap: [content track](procedural-game-assets.md#pa-3--content-catalog-editing-and-export).
