#version 330 core
in vec3 vWorldPos;
in vec3 vWindDelta; // P4: vegetation wind motion (0 for rigid geometry)
in vec3 vNormal;
in vec3 vColor;
in vec2 vUV;
#include "../material/block.glsl" // B2: uAlbedo, uEmissive, uUse*, uParallax*, uMetallic, uRoughness, uAo
uniform sampler2D uMatTex;      // unit kTextureUnitAlbedo (3)
uniform sampler2D uNormalTex;   // unit kTextureUnitNormalMap (4)
uniform vec3 uCamPos;           // POM: camera position for the view ray
uniform sampler2D uHeightTex;  // unit kTextureUnitHeightMap (5)
uniform float uSss;            // G33: subsurface scattering factor 0..1 -> oPbr.a
uniform uint uMaterialId;      // -> GBufferAttachment::MaterialId
uniform mat4 uPrevViewProj;     // previous frame's (jittered) view-projection, for motion vectors
uniform int uMoved;             // 1 = the item moved or changed its mesh: TAA trusts the old picture less
uniform vec2 uResolution;       // internal G-buffer resolution in pixels
uniform int uSpecularAA;        // rendering 2.0: geometric specular AA on/off
uniform int uSrgbAlbedo;        // rendering 2.0: decode sRGB albedo to linear
uniform float uSpecularAAVariance;
uniform float uSpecularAAMax;
uniform sampler2D uSimTex;      // unit kTextureUnitSimFields (2): 12d RGBA16F sim fields (moisture, surfaceWet, vegetation, char)
uniform int uSimTint;           // 12d: per-item opt-in (terrain) -- apply the sim tint in-shader
uniform vec2 uSimGrid;          // sim grid extent in cells (w, h)
uniform vec3 uSimOriginCell;    // sim world origin x/z + cell size
// P6 (render/hair_cloth.hpp): tagged hair ribbons / garments of untextured materials
uniform int uHairStrands;       // Effect::HairShading on
uniform int uHairFibers;        // fibres per ribbon (0 = solid)
uniform int uClothOn;           // Effect::ClothShading on
uniform int uClothItem;         // per item: material ID in ClothShadingSettings::materialMask
uniform vec2 uClothWeave;       // weave strength, threads per metre
// P8 photogrammetry materials (Effect::ScanMaterials, render/scan_material.hpp)
uniform int uScanItem;          // per item: 1 ORM, 2 detail normal, 4 detail albedo (0 = off)
uniform vec4 uScanDetail;       // tiling per metre, detail normal strength, fade start, fade end
uniform vec4 uScanOrm;          // AO strength, roughness scale, metallic scale, detail albedo strength
uniform sampler2D uScanOrmTex;       // unit 6 (also Material::surfaceMap)
uniform sampler2D uEmissiveTex;      // unit 9: Material::emissiveMap
uniform sampler2D uScanDetailNormal; // unit 7
uniform sampler2D uScanDetailAlbedo; // unit 8
uniform float uDetailGlow;           // emission of the atlas material "glow" (13)
uniform int uDetailAtlas;            // cells per side of a material atlas (procedural/detail_materials.hpp), 0 = plain textures
// Atlas: u carries the material in steps of 64. The coordinates wrap inside the cell; the gradients of the
// unwrapped ones keep the mip level steady across the seams.
vec2 atlasCell = vec2(0.0);
vec2 atlasDx = vec2(0.0), atlasDy = vec2(0.0);
vec4 materialTexel(sampler2D t, vec2 uv) {
    if (uDetailAtlas == 0) return texture(t, uv);
    float g = float(uDetailAtlas);
    return textureGrad(t, (atlasCell + 0.0625 + fract(uv) * 0.875) / g, atlasDx * 0.875 / g, atlasDy * 0.875 / g);
}
float p6Hash(vec3 p) { return fract(sin(dot(p, vec3(12.9898, 78.233, 37.719))) * 43758.5453); }
float p6Weave(float s, float t) { // CPU twin: weaveHeight()
    float pw = sin(3.14159265 * fract(s)), pf = sin(3.14159265 * fract(t));
    bool warpOver = mod(floor(s) + floor(t), 2.0) < 0.5;
    return warpOver ? pw * (0.65 + 0.35 * pf) : pf * (0.65 + 0.35 * pw);
}
// Material permutations: the four per-material features are runtime branches by default (one
// program for every material). With MAT_STATIC the renderer compiles a variant per feature set
// (MAT_TEX / MAT_NORMAL / MAT_HEIGHT / MAT_SIMTINT as 0 or 1) - the dead branches (and the whole
// parallax march) disappear; the output is identical.
#ifdef MAT_STATIC
#define USE_TEX (MAT_TEX == 1)
#define USE_NORMAL (MAT_NORMAL == 1)
#define USE_HEIGHT (MAT_HEIGHT == 1)
#define USE_SIMTINT (MAT_SIMTINT == 1)
#else
#define USE_TEX (uUseTex == 1)
#define USE_NORMAL (uUseNormalMap == 1)
#define USE_HEIGHT (uUseHeightMap == 1)
#define USE_SIMTINT (uSimTint == 1)
#endif
#include "leaf_card.glsl"
#include "gbuffer_out.glsl" // six targets, or two passes with GBUFFER_SPLIT (WG1)
void main() {
    vec2 uv = vUV;
    vec3 N = normalize(vNormal);
    // tangent frame from screen-space derivatives (no tangent attribute needed)
    vec3 dp1 = dFdx(vWorldPos);
    vec3 dp2 = dFdy(vWorldPos);
    vec2 duv1 = dFdx(vUV);
    vec2 duv2 = dFdy(vUV);
    vec3 T = normalize(dp1 * duv2.y - dp2 * duv1.y);
    vec3 B = normalize(-dp1 * duv2.x + dp2 * duv1.x);
    if (uDetailAtlas > 0) {
        float layer = floor(uv.x / 64.0 + 0.5);
        atlasCell = vec2(mod(layer, float(uDetailAtlas)), floor(layer / float(uDetailAtlas)));
        atlasDx = duv1;
        atlasDy = duv2;
        uv.x -= layer * 64.0;
    }
    // P6: shading model from the vertex tag (hair ribbons / garments) or the item (cloth mask)
    int model = 0;
    if (!USE_TEX && !USE_NORMAL && !USE_HEIGHT) {
        if (uHairStrands == 1 && vUV.x >= -8.25 && vUV.x <= -6.75) model = 1;
        else if (uClothOn == 1 && vUV.x >= -64.25 && vUV.x < -32.0) model = 2;
    }
    if (uClothOn == 1 && uClothItem == 1) model = 2;
    float uvDet = duv1.x * duv2.y - duv1.y * duv2.x;
    float uvSign = uvDet < 0.0 ? -1.0 : 1.0;
    if (model == 1 && uHairFibers > 0) {
        // split the ribbon into tapered fibres of random length (per-ribbon seed from its tint)
        float side = clamp(vUV.x + 8.0, 0.0, 1.0);
        float seed = fract(vColor.r * 91.7 + vColor.g * 37.13 + vColor.b * 11.9);
        float t = side * float(uHairFibers) + seed * 3.0;
        float fid = floor(t);
        float r1 = p6Hash(vec3(fid, seed * 113.0, 1.7)), r2 = p6Hash(vec3(fid, seed * 71.0, 9.3));
        float halfW = mix(0.46, 0.12, vUV.y) * (0.7 + 0.3 * r1);
        if (abs(fract(t) - 0.5) > halfW || vUV.y > 0.72 + 0.28 * r2 || r1 < 0.08) discard;
    }
    if (USE_HEIGHT) {
        // parallax occlusion mapping (POM): march the view ray through the height layers
        // in tangent space, then sample albedo/normal at the offset UV (mirrors
        // render/parallax.hpp on the CPU)
        vec3 V = normalize(uCamPos - vWorldPos);
        vec3 viewTS = vec3(dot(T, V), dot(B, V), dot(N, V));
        vec2 p = viewTS.xy / max(viewTS.z, 0.05) * uParallaxScale;
        float layers = float(max(uParallaxLayers, 1));
        vec2 duv = p / layers;
        // height map convention: 1 = surface, 0 = deepest (render/parallax.hpp) -> the ray
        // marches until its depth reaches the surface depth (1 - h). (The loop used to compare
        // against h itself, which inverted every relief: mortar grooves stood out, bricks sank.)
        float layerDepth = 0.0;
        vec2 curUV = uv;
        float d = 1.0 - materialTexel(uHeightTex, curUV).r;
        float prevD = d, prevLayer = 0.0;
        vec2 prevUV = curUV;
        for (int i = 0; i < 64 && float(i) < layers; ++i) {
            if (layerDepth >= d) break;
            prevUV = curUV;
            prevD = d;
            prevLayer = layerDepth;
            curUV -= duv;
            layerDepth += 1.0 / layers;
            d = 1.0 - materialTexel(uHeightTex, curUV).r;
        }
        // occlusion refinement: intersect the ray with the linearized surface between the last
        // two layers (removes the stair-step banding of the plain linear search)
        if (layerDepth > 0.0) {
            float after = d - layerDepth;
            float before = prevD - prevLayer;
            float wgt = after / (after - before + 1e-6);
            curUV = mix(curUV, prevUV, clamp(wgt, 0.0, 1.0));
        }
        uv = curUV;
    }
    vec3 albedo = uAlbedo * vColor;
    if (vColor.b < -0.5) { // worn surface (docs/world/roads.md): r = brightness, g = how much is left; the lowest parts go first
        float h = USE_HEIGHT ? materialTexel(uHeightTex, uv).r : 1.0;
        float need = (1.0 - vColor.g) * 1.05;
        if (h < need || vColor.g < 0.02) discard;
        float dirt = (1.0 - smoothstep(0.0, 0.22, h - need)) * smoothstep(0.0, 0.25, need); // earth clings to what is half sunk
        albedo = uAlbedo * vColor.r * mix(vec3(1.0), vec3(0.50, 0.40, 0.28), dirt);
        albedo *= mix(0.55, 1.0, smoothstep(0.05, 0.6, h)); // little light reaches the joints
    }
    if (!USE_TEX && isLeafCard(vUV)) {
        float leaf;
        if (!leafCardCovers(vUV, max(length(duv1), length(duv2)), leaf)) discard;
        albedo *= leaf;
    } else if (!USE_TEX && isBark(vUV)) albedo *= barkShade(vUV, max(length(duv1), length(duv2)));
    if (USE_TEX) {
        vec4 texel = materialTexel(uMatTex, uv);
        if (texel.a < uAlphaCutoff) discard; // cut-out materials (glTF MASK)
        albedo *= texel.rgb;
    }
    // P8: close-range detail weight (CPU twin scanDetailFade) + triplanar weights of the
    // geometric normal (scanTriplanarWeights); the textures are sampled whenever the item
    // has the map (uniform control flow keeps the implicit derivatives valid)
    float scanW = 0.0;
    vec3 scanTW = vec3(0.0, 1.0, 0.0);
    vec3 scanQ = vWorldPos * uScanDetail.x;
    if (uScanItem != 0) {
        float span = uScanDetail.w - uScanDetail.z;
        float dist = length(uCamPos - vWorldPos);
        float ft = span > 1e-5 ? clamp((dist - uScanDetail.z) / span, 0.0, 1.0) : (dist <= uScanDetail.z ? 0.0 : 1.0);
        scanW = 1.0 - ft * ft * (3.0 - 2.0 * ft);
        vec3 gn = normalize(vNormal);
        vec3 tw = gn * gn;
        tw *= tw;
        scanTW = tw / max(tw.x + tw.y + tw.z, 1e-6);
    }
    if ((uScanItem & 4) != 0) {
        float d = scanTW.x * texture(uScanDetailAlbedo, scanQ.zy).r + scanTW.y * texture(uScanDetailAlbedo, scanQ.xz).r +
                  scanTW.z * texture(uScanDetailAlbedo, scanQ.xy).r;
        albedo *= 1.0 + (2.0 * d - 1.0) * scanW * uScanOrm.w;
    }
    // 12d: live simulation tint -- the same drought/ash math as WorldSimulation::surfaceTint(),
    // applied in the same stage (authored sRGB space) as the CPU bake it replaces, so both
    // paths render identically for an identical field state
    if (USE_SIMTINT) {
        vec2 suv = clamp((vWorldPos.xz - uSimOriginCell.xy) / (uSimOriginCell.z * uSimGrid), 0.0, 1.0);
        vec4 f = texture(uSimTex, suv); // r = moisture, g = surfaceWet, b = vegetation, a = char
        float greenness = clamp((albedo.y - max(albedo.x, albedo.z)) * 6.0, 0.0, 1.0);
        float dryness = clamp((0.25 - f.r) / 0.2, 0.0, 1.0) * greenness;
        float lum = 0.3 * albedo.x + 0.59 * albedo.y + 0.11 * albedo.z;
        albedo = mix(albedo, vec3(1.25, 1.0, 0.5) * lum, 0.75 * dryness);
        albedo = mix(albedo, vec3(0.045, 0.040, 0.036), 0.9 * clamp(f.a, 0.0, 1.0));
    }
    if (USE_NORMAL) {
        vec3 nTS = materialTexel(uNormalTex, uv).rgb * 2.0 - 1.0;
        N = normalize(T * nTS.x + B * nTS.y + N * nTS.z);
    }
    if ((uScanItem & 2) != 0) {
        // P8: triplanar detail normal (UDN blend: the tangent xy of each projection added
        // along that plane's world axes)
        vec2 tx = texture(uScanDetailNormal, scanQ.zy).xy * 2.0 - 1.0;
        vec2 ty = texture(uScanDetailNormal, scanQ.xz).xy * 2.0 - 1.0;
        vec2 tz = texture(uScanDetailNormal, scanQ.xy).xy * 2.0 - 1.0;
        vec3 dn = scanTW.x * vec3(0.0, tx.y, tx.x) + scanTW.y * vec3(ty.x, 0.0, ty.y) + scanTW.z * vec3(tz.x, tz.y, 0.0);
        N = normalize(N + dn * (uScanDetail.y * scanW));
    }
    if (model == 1) {
        if (dot(N, uCamPos - vWorldPos) < 0.0) N = -N; // double-sided ribbons face the eye
        float seed = fract(vColor.r * 91.7 + vColor.g * 37.13 + vColor.b * 11.9);
        albedo *= 0.88 + 0.24 * p6Hash(vec3(floor((vUV.x + 8.0) * float(max(uHairFibers, 1))), seed * 53.0, 4.1));
    } else if (model == 2 && uClothWeave.x > 0.0) {
        // plain weave: warp/weft threads in garment metres, faded out below a pixel per thread
        vec2 cuv = vec2(vUV.x >= -64.25 && vUV.x < -32.0 ? vUV.x + 64.0 : vUV.x, vUV.y) * uClothWeave.y;
        float tpp = max(length(dFdx(cuv)), length(dFdy(cuv)));
        float x = clamp((tpp - 0.33) / 0.67, 0.0, 1.0);
        float fade = (1.0 - x * x * (3.0 - 2.0 * x)) * uClothWeave.x;
        if (fade > 0.0) {
            const float e = 0.06;
            float h = p6Weave(cuv.x, cuv.y);
            float dhs = (p6Weave(cuv.x + e, cuv.y) - p6Weave(cuv.x - e, cuv.y)) / (2.0 * e);
            float dht = (p6Weave(cuv.x, cuv.y + e) - p6Weave(cuv.x, cuv.y - e)) / (2.0 * e);
            N = normalize(N - (T * dhs + B * dht) * (0.18 * fade * uvSign));
            bool warp = mod(floor(cuv.x) + floor(cuv.y), 2.0) < 0.5;
            albedo *= mix(1.0, (0.74 + 0.3 * h) * (warp ? 1.0 : 0.92), fade);
        }
    }
    // rendering 2.0: authored colors (constants, vertex colors, 8-bit textures) are sRGB --
    // decode to linear before lighting (the tonemap pass re-encodes); before, they were lit
    // as if linear and gamma-encoded once more, which washed every scene out
    if (uSrgbAlbedo == 1) albedo = pow(max(albedo, vec3(0.0)), vec3(2.2));
    oAlbedo = vec4(albedo, uMoved == 1 ? 0.0 : 1.0); // .a: 0 = moved since the last frame
    oNormal = vec4(N * 0.5 + 0.5, 1.0);
    // geometric specular AA (Tokuyoshi & Kaplanyan 2019): widen alpha^2 by the screen-space
    // variance of the shading normal so sub-pixel normal detail cannot alias into sparkles
    float rough = uRoughness;
    float metal = uMetallic, aoOut = uAo;
    // The existing metallic/roughness lighting model also applies to the shared
    // relief atlas. Cell numbers are stable DetailMaterial values (see detail_materials.hpp).
    // Only the relevant materials override the item's values; plain and scenery are unchanged.
    if (uDetailAtlas > 0) {
        int detailLayer = int(floor(vUV.x / 64.0 + 0.5));
        if (detailLayer == 7) { metal = 0.88; rough = 0.48; }       // iron
        else if (detailLayer == 16) { metal = 0.0; rough = 0.74; } // leather
        else if (detailLayer == 17) { metal = 0.0; rough = 0.86; } // fur
        else if (detailLayer == 18) { metal = 0.0; rough = 0.94; } // wool
        else if (detailLayer == 19) { metal = 0.0; rough = 0.76; } // feathers
        else if (detailLayer == 20) { metal = 0.0; rough = 0.64; } // scales
        else if (detailLayer == 21) { metal = 0.0; rough = 0.60; } // horn
        else if (detailLayer == 22) { metal = 0.92; rough = 0.36; } // brass
    }
    if ((uScanItem & 1) != 0) {
        // P8: ORM map (R AO, G roughness, B metallic) replaces the scalar roughness/metallic
        vec3 orm = texture(uScanOrmTex, uv).rgb;
        rough = clamp(orm.g * uScanOrm.y, 0.02, 1.0);
        metal = clamp(orm.b * uScanOrm.z, 0.0, 1.0);
        aoOut = uAo * (1.0 + (orm.r - 1.0) * uScanOrm.x);
    } else if ((uMaterialMaps & 2) != 0) {
        // the map of an imported model multiplies the factors (glTF)
        vec3 orm = texture(uScanOrmTex, uv).rgb;
        rough = clamp(orm.g * uRoughness, 0.02, 1.0);
        metal = clamp(orm.b * uMetallic, 0.0, 1.0);
        aoOut = uAo * orm.r;
    }
    if (uSpecularAA == 1) {
        vec3 dndx = dFdx(N), dndy = dFdy(N);
        float variance = uSpecularAAVariance * (dot(dndx, dndx) + dot(dndy, dndy));
        float kernel = min(2.0 * variance, uSpecularAAMax);
        float a2 = rough * rough * rough * rough;
        rough = sqrt(sqrt(clamp(a2 + kernel, 0.0, 1.0)));
    }
    oPbr = vec4(metal, rough, aoOut, uSss); // .a = subsurface factor (G33)
    oEmissive = vec4(uEmissive, 1.0);
    if ((uMaterialMaps & 1) != 0) {
        vec3 glow = texture(uEmissiveTex, uv).rgb;
        oEmissive.rgb *= uSrgbAlbedo == 1 ? pow(glow, vec3(2.2)) : glow;
    }
    if (uDetailAtlas > 0 && floor(vUV.x / 64.0 + 0.5) == 13.0) oEmissive.rgb += albedo * uDetailGlow;
    if (model == 1) {
        // strand direction = the iso-u line in the triangle plane (u runs across the ribbon and
        // changes fast, so its gradient is well conditioned; dP/dv from the tiny v derivatives
        // is not), oriented root -> tip by the v gradient
        vec3 ng = cross(dp1, dp2);
        vec3 gradU = duv1.x * cross(dp2, ng) + duv2.x * cross(ng, dp1);
        vec3 gradV = duv1.y * cross(dp2, ng) + duv2.y * cross(ng, dp1);
        vec3 hairT = cross(ng, gradU);
        if (dot(hairT, gradV) < 0.0) hairT = -hairT;
        oEmissive = vec4(dot(hairT, hairT) > 1e-8 ? normalize(hairT) : vec3(0.0, -1.0, 0.0), -1.0);
    } else if (model == 2) {
        oEmissive = vec4(0.0, 0.0, 0.0, -2.0);
    }
    vec2 curUV = gl_FragCoord.xy / uResolution;
    vec4 prevClip = uPrevViewProj * vec4(vWorldPos - vWindDelta, 1.0);
    vec2 prevUV = prevClip.xy / max(abs(prevClip.w), 1e-5) * 0.5 + 0.5;
    if (prevClip.w < 0.0) prevUV = curUV; // behind the previous camera: no motion
    oMotion = prevUV - curUV;
    oMatId = vec4(float(uMaterialId & 255u), float((uMaterialId >> 8) & 255u),
                  float((uMaterialId >> 16) & 255u), float((uMaterialId >> 24) & 255u)) / 255.0;
}
