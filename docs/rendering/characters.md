# Characters: strand hair and cloth (P6)

Two toggleable effects shade the hair and the clothes of characters, and a small cloth
simulation drapes real garments over the skin. Both effects are off by default and need GL 3.3.

![Hair and cloth shading off (left) and on (right)](../images/p6_character_compare.png)

![Close-up: Marschner hair and woven cloth, off (left) and on (right)](../images/p6_closeup_compare.png)

Images: `fuhglgraphics_character_cloth_screenshot` (`--closeup` for the second one).

## Effects

| Effect | Name | What it does |
| --- | --- | --- |
| `Effect::HairShading` | `"hair shading"` | Strand hair: fibre split in the G-buffer, Marschner R/TT/TRT lighting along the strand tangent, multiple-scatter diffuse. |
| `Effect::ClothShading` | `"cloth shading"` | Fabric: wrapped diffuse, a weak damped GGX and a Charlie sheen; procedural plain weave in the G-buffer. |

Settings: `DeferredRenderer::hairShading` (`render::HairShadingSettings`) and
`DeferredRenderer::clothShading` (`render::ClothShadingSettings`), both in
`render/hair_cloth.hpp`. That header also holds the CPU twins of the shader functions
(`hairBsdf`, `clothSheen`, `clothWrap`, `weaveHeight`, `weaveFade`) used by the tests.

## Which pixels are hair or cloth

Hair and garments are often merged into one mesh with the skin, so they are marked per vertex
in the texture coordinates. The tags only apply to untextured materials:

- **Hair:** `uv.x = side (0..1) + kHairUvTag` (-8), `uv.y` = root → tip. `procedural::generateHair`
  writes it. The character baker strips the tag again for its own skin shader.
- **Cloth:** `uv.x = arc length [m] + kClothUvTag` (-64), `uv.y` = metres down. Written by
  `procedural::generateGarment`. Any other material becomes cloth through
  `ClothShadingSettings::materialMask` (bit *i* = material ID *i*).

The G-buffer pass passes the shading model to the lighting pass in the emissive alpha
(-1 hair with the strand tangent in rgb, -2 cloth). Hair and cloth are never emissive, so
the G-buffer layout stays the same. With an effect off, those pixels use standard PBR, and
the frame is identical to a frame without P6.

### Hair

- **Tangent:** from the screen-space gradient of `uv.x` (across the ribbon), so it stays
  stable on thin, far ribbons. `dP/dv` from the tiny `uv.y` derivatives was not stable.
- **Fibres:** each ribbon is split into `fibers` tapered fibres of random length (alpha-tested,
  TAA smooths the edges). `fibers = 0` keeps solid ribbons.
- **Lighting** (Karis 2016 approximation of Marschner):
  - R: white primary highlight, shifted toward the root by `shift`;
  - TT: light through the hair from behind, tinted (`backlit`);
  - TRT: tinted secondary highlight;
  - multiple scattering (`scatter`).
- Ambient is diffuse only. Hair gets no screen-space SSS.

### Cloth

- **Direct light:**
  - wrapped diffuse (`wrap`) for soft terminators;
  - a damped GGX (`specular`);
  - Charlie sheen (`sheen`, `sheenRoughness`, `sheenTint`) with the Neubelt visibility term.
- **Ambient:** gets a grazing sheen rim.
- **Weave:** a plain weave of `threadsPerMeter` threads in garment metres changes the normal and
  the albedo. It fades out once a thread is smaller than a pixel (no moiré).

## Garments and cloth simulation

`procedural::generateGarment(skel, blueprint, anatomyField, params)` (`procedural/garment.hpp`)
builds clothing as the layer after the skin and before the hair:

- `GarmentKind::Skirt`: a closed tube pinned at the waist. Each row follows the skin (the first
  skin exit along rays from the body axis) plus `ease`. Below the hips the tube never gets
  narrower and flares by `flare`.
- `GarmentKind::Cloak`: an open sheet pinned around the back and the shoulders
  (±`cloakAngle`).

The garment is draped for `settleSeconds` at generation, so the returned mesh already hangs.
`Garment::sim` keeps the state, and `Garment::update(dt)` animates it (for example in wind).
For collision the skin SDF is baked into a 1.5 cm grid around the garment
(`anim::ClothSdfGrid`), so the anatomy field does not need to stay alive. This also makes the
drape about 10× faster than evaluating the SDF directly. A garment of about 400 particles drapes
in 1–2 s.

`anim::ClothSim` (`anim/cloth.hpp`) is a position-based (PBD) solver:

- **Constraints:** structural, shear and bend. Stiffness is corrected per iteration, so it does
  not depend on `iterations`.
- **Stepping:** substeps per frame, damping, and wind drag on the cloth normal with travelling
  gusts.
- **Collision:** against an SDF and/or tapered capsules (`procedural::bodyCapsules` for animated
  characters), with friction.
- **Output:** `writeMesh` writes a double-sided mesh (outer colour and lining). Closed tubes get a
  seam column, so the weave does not run backwards across the seam.

## Tests

- `test_hair_cloth.cpp` (unit):
  - BSDF lobes (R placement, TT backlight, scatter);
  - sheen at grazing angles, wrap, weave parity and fade;
  - cloth sim: pins hold, the sheet hangs, the run is deterministic, no penetration;
  - SDF grid accuracy;
  - garment tags and limits.
- `fuhglgraphics_gl_smoke_hair_cloth` (GL):
  - each effect changes only its own panel (hair ribbons, garment, cloth-masked box);
  - the ground stays the same;
  - switching off reproduces the baseline frame exactly.
