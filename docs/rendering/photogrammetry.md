# Photogrammetry assets (P8)

Scanned assets look real because they come from photos of real objects. Raw scans are not
game-ready, though: the mesh is dense and noisy, and the colours still contain the light of
the day they were photographed. FuhGlGraphics has the CPU pipeline that turns a scan into a
game asset, and a toggleable material path that renders such assets at full quality.

![Effect::ScanMaterials off (left) vs on (right), overview and close-up](../images/p8_scan_compare.png)

*Top: three scanned rocks at 3.6 m. Bottom: close-up of the boulder. Left: baked albedo and
normal map with a single roughness value. Right: `Effect::ScanMaterials` adds the ORM map
(baked AO at the base and in hollows, roughness per texel) and the tiling detail normal and
albedo near the camera.*

## Pipeline (`procedural/scan_asset.hpp`)

No real scan data is needed: `procedural::makeScanRock(params)` builds a procedural "scan"
and runs the same steps a scan goes through:

1. **High poly**: a subdivided icosahedron (subdivision 6 = 81,920 triangles), displaced by
   a radial field R(d). The field combines an ellipsoid, fbm, planar fracture cuts (angular
   facets), thin cracks, strata and a flattened base. `scanRockRadius()` evaluates it.
2. **Retopology / LODs**: QEM simplification (`fuhgl::render::simplifyMesh`) down to
   `lowTriangles` (default 1500), then `lodLevels` levels at `lodRatio`. Every level is built
   from the high poly, so errors do not add up.
3. **UV unwrap** (`scanUnwrap`): two octahedral charts, one per hemisphere, side by side in
   a 2:1 atlas. A triangle that crosses the equator folds into the corners of its chart and
   stays continuous. A triangle that would be flipped or stretched moves to the other chart.
   The mapping depends only on the vertex direction, so **all LODs share one texture set**.
4. **Bake**: for every atlas texel, the low-poly point is projected radially onto the high
   poly (a radial cage). The bake writes:
   - a tangent-space normal map, in the same non-orthogonal T/B/N frame that
     `gbuffer.frag` rebuilds from UV derivatives;
   - ambient occlusion, ray-marched against the field and the ground plane;
   - the ground-truth albedo (stone, warm tint, strata, dirt in hollows, lichen on upward
     faces) and roughness.

   Texels around the charts are dilated (gutter) so that mips do not bleed.
5. **Capture and de-lighting**: the "photographed" colour is the albedo times overcast
   capture light (sky × AO plus a soft key light). `delightAlbedo()` removes it again, the way
   de-lighting tools do: it divides by AO^k, then by the low-frequency luminance ratio, and
   keeps the mean brightness. `ScanAsset::captureError` and `delitError` report the mean error
   against the ground truth (about 0.08 → 0.02).

![Baked maps: captured, de-lit, normal, ORM](../images/p8_scan_maps.png)

*Top left: captured colours (the base is dark from the capture light). Top right: de-lit
albedo. Bottom left: tangent-space normal map. Bottom right: ORM (R = AO, G = roughness,
B = metallic).*

The defaults take about 2.4 s per rock (single thread, 1024×512 atlas). The output is
deterministic for a seed. `makeDetailNormal()` and `makeDetailAlbedo()` make the tileable
detail maps.

## Material path (`render/scan_material.hpp`, `Effect::ScanMaterials`)

`fuhgl::render::Material` has only albedo, normal and height slots. Register the other maps
of a scanned material on the renderer:

```cpp
auto up = [](const procedural::ScanImage& i, bool repeat) {     // RGBA8 + mips
    return render::uploadScanImage(i.width, i.height, i.pixels.data(), repeat);
};
auto albedo = up(asset.albedo, false);
auto normal = up(asset.normal, false);
auto orm    = up(asset.orm, false);
fuhgl::render::Material mat;
mat.builtinShader = true;
mat.albedoTexture = albedo.get();
mat.normalMap = normal.get();
mat.roughness = asset.meanRoughness;           // fallback with the effect off

render::ScanMaterial scan;
scan.orm = orm.get();
scan.detailNormal = detailN.get();             // tiling, GL_REPEAT
scan.detailAlbedo = detailA.get();
scan.detailTiling = 4.f;                       // repeats per metre
renderer.setScanMaterial(&mat, scan);          // clearScanMaterial(&mat) removes it
renderer.setEffectEnabled(render::Effect::ScanMaterials, true);
```

In the G-buffer pass (units 6/7/8, for plain items and instance batches):

- **ORM**: G × `roughnessScale` replaces the roughness, B × `metallicScale` replaces the
  metallic, and R multiplies the material AO, weighted by `aoStrength`.
- **Detail**: world-space triplanar (no UV seams; weights |n|⁴). The normal uses a UDN blend
  of the three projections; the albedo is an overlay where 0.5 is neutral. Both fade out
  smoothly between `detailFadeStart` and `detailFadeEnd`.

With the effect off (the default), or for unregistered materials, the frame is byte-identical
to a render without P8 (`fuhglgraphics_gl_smoke_scan_asset` checks this). The CPU twins are
`scanDetailFade`, `scanTriplanarWeights`, `scanDetailOverlay` and `scanAo`.

Limits: the radial cage requires the object to be star-shaped from its origin (rocks,
stones, stumps). Other scans need a ray-cast bake against the high poly, which is not
included. The detail is in world space, so on moving objects it slides across the surface.

## Screenshot

```
fuhglgraphics_scan_asset_screenshot [--prefix p8_scan] [--width 1280] [--height 540]
    [--frames 8] [--tex 512] [--closeup] [--captured]
```

`--captured` renders the colours before de-lighting.
