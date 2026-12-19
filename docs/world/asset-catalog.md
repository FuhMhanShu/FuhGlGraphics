# Generator catalog (roadmap increment PA-3a)

`fuhglgraphics/procedural/asset_catalog.hpp` is the one place that says **which content generators exist,
which kinds and parameters they accept, which version they are at**, and that can write down one asset as a
small JSON *definition*. Editors, MCP tools and game projects store the definition, not the mesh: the same
definition gives the same asset on every machine (CPU only, no GL).

> Naming: the roadmap calls this increment PA-3a. The changelog also uses "PA-3a ... PA-3f" for the shipped
> weathering / overgrowth / ruins / cave features (see the note in the [content-track plan](procedural-game-assets.md)).

First slice: the three standalone prop generators, 30 kinds each (`prop.medieval`, `prop.antique`,
`prop.modern`; see [medieval props](medieval-props.md) and [period props](period-props.md)). Dungeon and cave levels
follow the same contract in later slices.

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

| Parameter | Type | Range / values | Default |
| --- | --- | --- | --- |
| `scale` | float | 0.25 .. 4 | 1 |
| `variation` | float | 0 .. 1 | 0.5 |
| `wear` | float | 0 .. 1 | 0.25 |
| `wood` | enum | `oak`, `pine`, `walnut` | `oak` |
| `radialSegments` | int | 6 .. 48 | 16 |
| `lodCount` | int | 1 .. 3 | 3 |
| `lit` | bool | | true |

Validation is **strict**: an unknown generator, kind or parameter, a wrong type, a fraction in an integer, an
out-of-range value, an unknown enum name, an unknown file key, or a file or generator version newer than the build is
an error that names the key (`params.wood: expected one of oak|pine|walnut`). Values are never clamped, and a failed
load or `generateAsset` leaves its output untouched.

## Versions

`generatorVersion` in a file is the version the asset was made with (`0` in code means "the current one").
`assetDefinitionStale()` is true for a definition made with an **older** generator: it still generates, but not
necessarily the same asset, so a cached result has to be rebuilt and the user told. A newer version than the build is
rejected. `formatVersion` versions the file layout itself.

## Not yet (next slices)

- Dungeon and cave levels in the catalog (same contract: definition, version, validation).
- The `AssetDatabase` cache keyed by `assetInstanceKey`, and `.fasset` / glTF export of generated assets.
- Shared preview and undoable editor / MCP commands on top of the catalog (the MCP tools must reuse this
  validation, not add another generation path).
- Migration of definitions between generator versions (there is only version 1 so far).

Tests: `tests/test_asset_catalog.cpp` (all 90 kinds: definition round trip, same `contentHash` as the generator
called directly; strictness; identity). Roadmap: [content track](procedural-game-assets.md#pa-3--content-catalog-editing-and-export).
