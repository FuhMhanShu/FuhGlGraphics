// HouseGenerator implementation: winding-safe mesh helpers (shading normal derived from the
// triangle winding, CCW seen from outside -> nothing is culled), four roof solids (gable /
// lean-to / hipped / flat) and the feature set (bay, dormers, annex, porch, chimney, timber
// frame, highrise window grid + setback). Organic-architecture layer: additive building
// history (overhanging upper floor on struts, stair tower with CSG cone roof), bevelled wall
// edges, low-freq vertex warp with sagging ridge, micro-jitter (shutters/chimney), plinth +
// pilasters + lintels/reveals, human clutter props (CSG flower boxes/dish/firewood, AC,
// clothesline) and humidity-driven ivy; CSG solids via FuhGLCore render/solid.hpp.
// Interior pipeline (Params::interior, Village/Town): 2D BSP floorplan with room types +
// adjacency graph, spanning-tree doors, rule-based windows on exterior walls, then the walls
// as a segmented 3D extrusion with real openings (thickness, outer facade / inner interior
// material) — slabs with the stairwell hole, door/window frames, door leaves and furniture are
// FuhGLCore CSG solids (marching tetrahedra), placed by instancing.
// BuildingContext rules (climate -> form, local resources -> material, wealth/density ->
// storeys/shop/fence/patches, flood zone -> stilts) derive form+materials automatically.
// Deterministic per seed via splitmix32.

#include <fuhglgraphics/procedural/house.hpp>

#include <fuhglgraphics/procedural/noise.hpp>

#include <fuhgl/render.hpp>
#include <fuhgl/render/solid.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <utility>
#include <vector>

#include <fuhglgraphics/math/deterministic.hpp>

namespace dmath = fuhglgraphics::math::dmath; // P3: libm-free transcendentals

namespace fuhglgraphics::procedural {

namespace {

struct Rng {
    std::uint32_t state;
    explicit Rng(std::uint32_t seed) : state(seed) {}
    std::uint32_t next() {
        state += 0x9E3779B9u;
        std::uint32_t z = state;
        z = (z ^ (z >> 16)) * 0x21F0AAADu;
        z = (z ^ (z >> 15)) * 0x735A2D97u;
        return z ^ (z >> 15);
    }
    float nextf() { return static_cast<float>(next() * (1.0 / 4294967296.0)); }
    float range(float a, float b) { return a + (b - a) * nextf(); }
};

void pushVertex(fuhgl::render::MeshData& md, const fuhgl::math::Vec3& p, const fuhgl::math::Vec3& n,
                const fuhgl::math::Vec3& c, float u, float v) {
    md.vertices.push_back(p.x); md.vertices.push_back(p.y); md.vertices.push_back(p.z);
    md.vertices.push_back(n.x); md.vertices.push_back(n.y); md.vertices.push_back(n.z);
    md.vertices.push_back(c.x); md.vertices.push_back(c.y); md.vertices.push_back(c.z);
    md.vertices.push_back(u); md.vertices.push_back(v);
}

/// @brief Triangle a,b,c (CCW seen from outside); the shading normal is derived from the winding.
void addTri(fuhgl::render::MeshData& md, const fuhgl::math::Vec3& a, const fuhgl::math::Vec3& b,
            const fuhgl::math::Vec3& c, const fuhgl::math::Vec3& col) {
    const fuhgl::math::Vec3 n = fuhgl::math::normalize(fuhgl::math::cross(b - a, c - a));
    const std::uint32_t base = static_cast<std::uint32_t>(md.vertexCount());
    pushVertex(md, a, n, col, 0.f, 0.f);
    pushVertex(md, b, n, col, 1.f, 0.f);
    pushVertex(md, c, n, col, 0.5f, 1.f);
    md.indices.push_back(base); md.indices.push_back(base + 1); md.indices.push_back(base + 2);
}

/// @brief Quad a,b,c,d (CCW seen from outside); normal from the winding.
void addQuad(fuhgl::render::MeshData& md, const fuhgl::math::Vec3& a, const fuhgl::math::Vec3& b,
             const fuhgl::math::Vec3& c, const fuhgl::math::Vec3& d, const fuhgl::math::Vec3& col) {
    const fuhgl::math::Vec3 n = fuhgl::math::normalize(fuhgl::math::cross(b - a, d - a));
    const std::uint32_t base = static_cast<std::uint32_t>(md.vertexCount());
    pushVertex(md, a, n, col, 0.f, 0.f);
    pushVertex(md, b, n, col, 1.f, 0.f);
    pushVertex(md, c, n, col, 1.f, 1.f);
    pushVertex(md, d, n, col, 0.f, 1.f);
    md.indices.push_back(base); md.indices.push_back(base + 1); md.indices.push_back(base + 2);
    md.indices.push_back(base); md.indices.push_back(base + 2); md.indices.push_back(base + 3);
}

void shiftY(fuhgl::render::MeshData& md, float dy) {
    for (std::size_t i = 0; i < md.vertexCount(); ++i) md.vertices[i * 11 + 1] += dy;
}

void appendTransformed(fuhgl::render::MeshData& dst, const fuhgl::render::MeshData& src,
                       const fuhgl::math::Mat4& m) {
    const fuhgl::math::Mat3 m3(m);
    const std::uint32_t base = static_cast<std::uint32_t>(dst.vertexCount());
    for (std::size_t i = 0; i < src.vertexCount(); ++i) {
        const float* v = &src.vertices[i * 11];
        const fuhgl::math::Vec4 p = m * fuhgl::math::Vec4{v[0], v[1], v[2], 1.f};
        const fuhgl::math::Vec3 n = fuhgl::math::normalize(m3 * fuhgl::math::Vec3{v[3], v[4], v[5]});
        dst.vertices.push_back(p.x); dst.vertices.push_back(p.y); dst.vertices.push_back(p.z);
        dst.vertices.push_back(n.x); dst.vertices.push_back(n.y); dst.vertices.push_back(n.z);
        for (int k = 6; k < 11; ++k) dst.vertices.push_back(v[k]);
    }
    for (const std::uint32_t idx : src.indices) dst.indices.push_back(base + idx);
}

/// @brief Appends a flat-colored box (half extents `half`, centered at `pos`) to `dst`.
void appendBox(fuhgl::render::MeshData& dst, const fuhgl::math::Vec3& half,
               const fuhgl::math::Vec3& pos, const fuhgl::math::Vec3& color) {
    fuhgl::render::MeshData b = fuhgl::render::shapes::boxData(half, color);
    shiftY(b, pos.y);
    appendTransformed(dst, b, fuhgl::math::translate({pos.x, 0.f, pos.z}));
}

/// @brief Quad a,b,c,d wound so its normal points along `outward` (flips when needed).
void addQuadOut(fuhgl::render::MeshData& md, const fuhgl::math::Vec3& a, const fuhgl::math::Vec3& b,
                const fuhgl::math::Vec3& c, const fuhgl::math::Vec3& d,
                const fuhgl::math::Vec3& outward, const fuhgl::math::Vec3& col) {
    if (fuhgl::math::dot(fuhgl::math::cross(b - a, d - a), outward) < 0.f)
        addQuad(md, d, c, b, a, col);
    else
        addQuad(md, a, b, c, d, col);
}

/// @brief Triangle a,b,c wound so its normal points along `outward`.
void addTriOut(fuhgl::render::MeshData& md, const fuhgl::math::Vec3& a, const fuhgl::math::Vec3& b,
               const fuhgl::math::Vec3& c, const fuhgl::math::Vec3& outward,
               const fuhgl::math::Vec3& col) {
    if (fuhgl::math::dot(fuhgl::math::cross(b - a, c - a), outward) < 0.f)
        addTri(md, a, c, b, col);
    else
        addTri(md, a, b, c, col);
}

// --- roof solids (base at y = 0, caller shifts onto the walls) ---------------------------
// The main roofs come with a real build-up: `trim` (when given) receives the eave fascia
// boards, the verge (rake) boards and the soffit (underside of the overhang), so the roof
// reads as a slab with thickness instead of a paper-thin prism; `walls` (when given) receives
// the gable / lean-to end walls at the WALL plane (they are masonry/boards, textured like the
// facade — not roof tiles), and the lean-to front strip that closes the gap between the wall
// top and the raised low eave.

void roofSlabUnder(fuhgl::render::MeshData* trim, const fuhgl::math::Vec3& a, const fuhgl::math::Vec3& b,
                   const fuhgl::math::Vec3& c, const fuhgl::math::Vec3& d, float th,
                   const fuhgl::math::Vec3& col) {
    if (!trim) return;
    const fuhgl::math::Vec3 dn{0.f, -th, 0.f};
    const fuhgl::math::Vec3 n = fuhgl::math::normalize(fuhgl::math::cross(b - a, d - a));
    addQuadOut(*trim, a + dn, b + dn, c + dn, d + dn, -n, col); // soffit, facing down/out
}

void roofEdgeBoard(fuhgl::render::MeshData* trim, const fuhgl::math::Vec3& p0, const fuhgl::math::Vec3& p1,
                   const fuhgl::math::Vec3& outward, float th, const fuhgl::math::Vec3& col) {
    if (!trim) return;
    const fuhgl::math::Vec3 dn{0.f, -th, 0.f};
    addQuadOut(*trim, p0 + dn, p1 + dn, p1, p0, outward, col);
}

fuhgl::render::MeshData gableRoof(float w, float d, float h, const fuhgl::math::Vec3& col,
                                   float overhang = 0.14f, fuhgl::render::MeshData* trim = nullptr,
                                   fuhgl::render::MeshData* walls = nullptr,
                                   const fuhgl::math::Vec3& trimCol = {0.3f, 0.2f, 0.12f},
                                   const fuhgl::math::Vec3& wallCol = {0.8f, 0.8f, 0.8f}) {
    const float hw = w * 0.5f + overhang, hd = d * 0.5f + overhang;
    const float th = 0.16f; // roof build-up (rafters + battens + covering)
    fuhgl::render::MeshData md;
    addQuad(md, {-hw, 0.f, hd}, {hw, 0.f, hd}, {hw, h, 0.f}, {-hw, h, 0.f}, col);   // south slope
    addQuad(md, {hw, 0.f, -hd}, {-hw, 0.f, -hd}, {-hw, h, 0.f}, {hw, h, 0.f}, col);  // north slope
    if (!walls) {
        addTri(md, {hw, 0.f, hd}, {hw, 0.f, -hd}, {hw, h, 0.f}, col);                    // east gable
        addTri(md, {-hw, 0.f, -hd}, {-hw, 0.f, hd}, {-hw, h, 0.f}, col);                 // west gable
    } else {
        // gable walls at the wall plane: rectangle up to the soffit at the eave + triangle
        const float x = w * 0.5f, z = d * 0.5f;
        const float ye = h * overhang / hd - th, top = h - th;
        for (int s = -1; s <= 1; s += 2) {
            const fuhgl::math::Vec3 out{static_cast<float>(s), 0.f, 0.f};
            if (ye > 0.01f)
                addQuadOut(*walls, {s * x, 0.f, -z}, {s * x, 0.f, z}, {s * x, ye, z}, {s * x, ye, -z}, out, wallCol);
            const float yb = std::max(0.f, ye);
            addTriOut(*walls, {s * x, yb, -z}, {s * x, yb, z}, {s * x, top, 0.f}, out, wallCol);
        }
    }
    roofSlabUnder(trim, {-hw, 0.f, hd}, {hw, 0.f, hd}, {hw, h, 0.f}, {-hw, h, 0.f}, th, trimCol);
    roofSlabUnder(trim, {hw, 0.f, -hd}, {-hw, 0.f, -hd}, {-hw, h, 0.f}, {hw, h, 0.f}, th, trimCol);
    roofEdgeBoard(trim, {-hw, 0.f, hd}, {hw, 0.f, hd}, {0.f, 0.f, 1.f}, th, trimCol);    // eave fascia
    roofEdgeBoard(trim, {hw, 0.f, -hd}, {-hw, 0.f, -hd}, {0.f, 0.f, -1.f}, th, trimCol);
    for (int s = -1; s <= 1; s += 2) { // verge boards along both rakes of each gable
        const fuhgl::math::Vec3 out{static_cast<float>(s), 0.f, 0.f};
        roofEdgeBoard(trim, {s * hw, 0.f, hd}, {s * hw, h, 0.f}, out, th, trimCol);
        roofEdgeBoard(trim, {s * hw, h, 0.f}, {s * hw, 0.f, -hd}, out, th, trimCol);
    }
    return md;
}

/// @brief Gambrel (barn) roof: ridge along x like the gable roof, but every side has a steep lower and a shallow
/// upper slope (knee at 55 % of the half depth, 62 % of the height). The gable ends are convex polygons.
fuhgl::render::MeshData gambrelRoof(float w, float d, float h, const fuhgl::math::Vec3& col,
                                    float overhang = 0.14f, fuhgl::render::MeshData* trim = nullptr,
                                    fuhgl::render::MeshData* walls = nullptr,
                                    const fuhgl::math::Vec3& trimCol = {0.3f, 0.2f, 0.12f},
                                    const fuhgl::math::Vec3& wallCol = {0.8f, 0.8f, 0.8f}) {
    using V = fuhgl::math::Vec3;
    const float hw = w * 0.5f + overhang, hd = d * 0.5f + overhang;
    const float th = 0.16f;
    const float k = hd * 0.55f, h1 = h * 0.62f;
    fuhgl::render::MeshData md;
    addQuad(md, {-hw, 0.f, hd}, {hw, 0.f, hd}, {hw, h1, k}, {-hw, h1, k}, col);      // south, steep lower
    addQuad(md, {-hw, h1, k}, {hw, h1, k}, {hw, h, 0.f}, {-hw, h, 0.f}, col);        // south, shallow upper
    addQuad(md, {hw, 0.f, -hd}, {-hw, 0.f, -hd}, {-hw, h1, -k}, {hw, h1, -k}, col);  // north, steep lower
    addQuad(md, {hw, h1, -k}, {-hw, h1, -k}, {-hw, h, 0.f}, {hw, h, 0.f}, col);      // north, shallow upper
    // gable end polygon (convex) at x = s * xe: eave corners, knee points, ridge
    const auto endPoly = [&](float xe, float zEave, float yEave, float yb, float kneeScale, fuhgl::render::MeshData& dst,
                             const V& c, const V& out) {
        const V v[7] = {{xe, yb, -zEave}, {xe, yb, zEave}, {xe, yEave, zEave}, {xe, h1 * kneeScale, k},
                        {xe, h * kneeScale, 0.f}, {xe, h1 * kneeScale, -k}, {xe, yEave, -zEave}};
        for (int i = 1; i < 6; ++i) addTriOut(dst, v[0], v[i], v[i + 1], out, c);
    };
    const float x = w * 0.5f, z = d * 0.5f;
    // roof underside at the wall plane z = d/2 on the steep lower slope
    const float ye = std::max(0.f, h1 * overhang / (hd - k) - th);
    for (int s = -1; s <= 1; s += 2) {
        const V out{static_cast<float>(s), 0.f, 0.f};
        if (!walls) endPoly(s * hw, hd, 0.f, 0.f, 1.f, md, col, out);
        else endPoly(s * x, z, ye, 0.f, (h - th) / h, *walls, wallCol, out);
    }
    roofSlabUnder(trim, {-hw, 0.f, hd}, {hw, 0.f, hd}, {hw, h1, k}, {-hw, h1, k}, th, trimCol);
    roofSlabUnder(trim, {hw, 0.f, -hd}, {-hw, 0.f, -hd}, {-hw, h1, -k}, {hw, h1, -k}, th, trimCol);
    roofEdgeBoard(trim, {-hw, 0.f, hd}, {hw, 0.f, hd}, {0.f, 0.f, 1.f}, th, trimCol);   // eave fascia
    roofEdgeBoard(trim, {hw, 0.f, -hd}, {-hw, 0.f, -hd}, {0.f, 0.f, -1.f}, th, trimCol);
    for (int s = -1; s <= 1; s += 2) { // verge boards along the broken rake
        const V out{static_cast<float>(s), 0.f, 0.f};
        roofEdgeBoard(trim, {s * hw, 0.f, hd}, {s * hw, h1, k}, out, th, trimCol);
        roofEdgeBoard(trim, {s * hw, h1, k}, {s * hw, h, 0.f}, out, th, trimCol);
        roofEdgeBoard(trim, {s * hw, h, 0.f}, {s * hw, h1, -k}, out, th, trimCol);
        roofEdgeBoard(trim, {s * hw, h1, -k}, {s * hw, 0.f, -hd}, out, th, trimCol);
    }
    return md;
}

fuhgl::render::MeshData shedRoof(float w, float d, float h, const fuhgl::math::Vec3& col,
                                  float overhang = 0.14f, fuhgl::render::MeshData* trim = nullptr,
                                  fuhgl::render::MeshData* walls = nullptr,
                                  const fuhgl::math::Vec3& trimCol = {0.3f, 0.2f, 0.12f},
                                  const fuhgl::math::Vec3& wallCol = {0.8f, 0.8f, 0.8f}) {
    const float hw = w * 0.5f + overhang, hd = d * 0.5f + overhang;
    const float yLow = h * 0.45f;
    const float th = 0.16f;
    const fuhgl::math::Vec3 A{-hw, yLow, hd}, B{hw, yLow, hd}, C{hw, h, -hd}, D{-hw, h, -hd};
    const fuhgl::math::Vec3 E{hw, yLow, -hd}, F{-hw, yLow, -hd};
    fuhgl::render::MeshData md;
    addQuad(md, A, B, C, D, col); // slope
    if (!walls) {
        addQuad(md, F, D, C, E, col); // vertical back
        addTri(md, B, E, C, col);     // east end
        addTri(md, A, D, F, col);     // west end
    } else {
        // the masonry under the slope at the wall planes: front strip, back wall, two trapezoid ends
        const float x = w * 0.5f, z = d * 0.5f;
        const auto yAt = [&](float zz) { return yLow + (h - yLow) * (hd - zz) / (2.f * hd) - th; };
        const float yf = yAt(z), yb = yAt(-z);
        addQuadOut(*walls, {-x, 0.f, z}, {x, 0.f, z}, {x, yf, z}, {-x, yf, z}, {0.f, 0.f, 1.f}, wallCol);
        addQuadOut(*walls, {x, 0.f, -z}, {-x, 0.f, -z}, {-x, yb, -z}, {x, yb, -z}, {0.f, 0.f, -1.f}, wallCol);
        for (int s = -1; s <= 1; s += 2)
            addQuadOut(*walls, {s * x, 0.f, -z}, {s * x, 0.f, z}, {s * x, yf, z}, {s * x, yb, -z},
                       {static_cast<float>(s), 0.f, 0.f}, wallCol);
        roofEdgeBoard(trim, {-hw, h, -hd}, {hw, h, -hd}, {0.f, 0.f, -1.f}, th, trimCol);
        roofEdgeBoard(trim, A, B, {0.f, 0.f, 1.f}, th, trimCol);
        roofEdgeBoard(trim, {hw, yLow, hd}, {hw, h, -hd}, {1.f, 0.f, 0.f}, th, trimCol);
        roofEdgeBoard(trim, {-hw, h, -hd}, {-hw, yLow, hd}, {-1.f, 0.f, 0.f}, th, trimCol);
        roofSlabUnder(trim, A, B, C, D, th, trimCol);
    }
    return md;
}

fuhgl::render::MeshData hippedRoof(float w, float d, float h, const fuhgl::math::Vec3& col,
                                    float overhang = 0.14f, fuhgl::render::MeshData* trim = nullptr,
                                    const fuhgl::math::Vec3& trimCol = {0.3f, 0.2f, 0.12f}) {
    const float hw = w * 0.5f + overhang, hd = d * 0.5f + overhang;
    const float rh = std::max(0.f, hw - h); // ridge half-length (hip run ~ h horizontally)
    const float th = 0.16f;
    fuhgl::render::MeshData md;
    addQuad(md, {-hw, 0.f, hd}, {hw, 0.f, hd}, {rh, h, 0.f}, {-rh, h, 0.f}, col);  // south slope
    addQuad(md, {hw, 0.f, -hd}, {-hw, 0.f, -hd}, {-rh, h, 0.f}, {rh, h, 0.f}, col); // north slope
    addTri(md, {hw, 0.f, hd}, {hw, 0.f, -hd}, {rh, h, 0.f}, col);                  // east hip
    addTri(md, {-hw, 0.f, -hd}, {-hw, 0.f, hd}, {-rh, h, 0.f}, col);               // west hip
    if (trim) {
        // soffit (flat underside of the overhang ring) + fascia on all four eaves
        const float x = w * 0.5f, z = d * 0.5f;
        const fuhgl::math::Vec3 dn{0.f, -1.f, 0.f};
        addQuadOut(*trim, {-hw, -th, z}, {hw, -th, z}, {hw, -th, hd}, {-hw, -th, hd}, dn, trimCol);
        addQuadOut(*trim, {-hw, -th, -hd}, {hw, -th, -hd}, {hw, -th, -z}, {-hw, -th, -z}, dn, trimCol);
        addQuadOut(*trim, {x, -th, -z}, {hw, -th, -z}, {hw, -th, z}, {x, -th, z}, dn, trimCol);
        addQuadOut(*trim, {-hw, -th, -z}, {-x, -th, -z}, {-x, -th, z}, {-hw, -th, z}, dn, trimCol);
        roofEdgeBoard(trim, {-hw, 0.f, hd}, {hw, 0.f, hd}, {0.f, 0.f, 1.f}, th, trimCol);
        roofEdgeBoard(trim, {hw, 0.f, -hd}, {-hw, 0.f, -hd}, {0.f, 0.f, -1.f}, th, trimCol);
        roofEdgeBoard(trim, {hw, 0.f, hd}, {hw, 0.f, -hd}, {1.f, 0.f, 0.f}, th, trimCol);
        roofEdgeBoard(trim, {-hw, 0.f, -hd}, {-hw, 0.f, hd}, {-1.f, 0.f, 0.f}, th, trimCol);
    }
    return md;
}

fuhgl::render::MeshData flatRoof(float w, float d, float t, const fuhgl::math::Vec3& col,
                                  float overhang = 0.1f) {
    fuhgl::render::MeshData md =
        fuhgl::render::shapes::boxData({w * 0.5f + overhang, t * 0.5f, d * 0.5f + overhang}, col);
    shiftY(md, t * 0.5f);
    return md;
}

// --- BuildingContext -> derived architecture rules ----------------------------------------
// Climate->form: much rain/snow -> steep gable/hipped roof, wide eaves, gutter; arid ->
// flat roof with parapet; hot -> small windows + shutters + light high-albedo walls;
// cold -> big windows + chimney; flood zone -> stilts. Resources -> facade/roof material.
// Wealth/density -> storeys, ornaments, patches, shop front, garden fence.
struct Derived {
    FacadeMaterial facade = FacadeMaterial::Brick;
    float roofPitchMul = 1.f;
    float overhang = 0.14f;
    bool forceGutter = false;
    bool forceFlat = false;
    bool parapet = false;
    float windowScale = 1.f;
    bool forceShutters = false;
    bool forceChimney = false;
    float wallLighten = 0.f;  ///< hot climate: light facade colors reflect the sun
    float stiltLift = 0.f;    ///< flood zone: lift the whole house onto posts
    bool shopFront = false;   ///< high density: ground floor = shop with display windows
    bool fence = false;       ///< low density: detached house with garden fence
    bool patches = false;     ///< low wealth: patched walls (mixed materials)
    bool cornice = false;     ///< high wealth: ornamental cornice bands per floor
    float irregularMul = 1.f; ///< wealth scales the wall jitter (rich = clean, poor = rough)
};

Derived derive(const BuildingContext& c, unsigned seed) {
    Derived d;
    d.facade = HouseGenerator::resolveFacadeMaterial(c, seed);
    const float snowLoad = c.precipitation * (1.f - c.temperature);
    if (c.precipitation > 0.6f || snowLoad > 0.35f) {
        d.roofPitchMul = 1.35f;  // steep roof sheds rain/snow
        d.overhang = 0.30f;      // wide eaves keep the facade dry
        d.forceGutter = true;
    }
    if (c.precipitation < 0.3f && c.temperature > 0.6f) {
        d.forceFlat = true;      // arid: flat (walkable) roof with parapet
        d.parapet = true;
        d.overhang = 0.06f;
    }
    d.windowScale = std::min(1.3f, std::max(0.55f, 1.3f - c.temperature * 0.75f));
    if (c.temperature > 0.65f) {
        d.forceShutters = true;  // shutters against the sun
        d.wallLighten = 0.28f;   // high albedo reflects sunlight
    }
    if (c.temperature < 0.35f) d.forceChimney = true; // heating
    if (c.waterProximity > 0.55f) d.stiltLift = 1.0f + 0.9f * c.waterProximity;
    if (c.density > 0.7f) d.shopFront = true;
    if (c.density < 0.35f) d.fence = true;
    if (c.wealth > 0.7f) d.cornice = true;
    if (c.wealth < 0.3f) d.patches = true;
    d.irregularMul = c.wealth > 0.7f ? 0.4f : (c.wealth < 0.3f ? 1.8f : 1.f);
    return d;
}

// --- palettes -----------------------------------------------------------------------------

struct Palette {
    fuhgl::math::Vec3 wall, roof, window, door, beam;
};

Palette pickPalette(HouseStyle style, Rng& rng) {
    static const fuhgl::math::Vec3 villageWalls[3] = {{0.85f, 0.80f, 0.72f}, {0.55f, 0.42f, 0.30f}, {0.78f, 0.74f, 0.62f}};
    static const fuhgl::math::Vec3 villageRoofs[3] = {{0.45f, 0.16f, 0.12f}, {0.30f, 0.22f, 0.18f}, {0.52f, 0.30f, 0.16f}};
    static const fuhgl::math::Vec3 townWalls[3] = {{0.78f, 0.60f, 0.48f}, {0.80f, 0.76f, 0.68f}, {0.62f, 0.66f, 0.70f}};
    static const fuhgl::math::Vec3 townRoofs[3] = {{0.50f, 0.24f, 0.14f}, {0.28f, 0.28f, 0.32f}, {0.40f, 0.20f, 0.12f}};
    const int i = static_cast<int>(rng.next() % 3u);
    Palette pal;
    pal.window = {0.72f, 0.84f, 0.95f};
    pal.door = {0.30f, 0.18f, 0.10f};
    pal.beam = {0.25f, 0.16f, 0.10f};
    if (style == HouseStyle::Village) {
        pal.wall = villageWalls[i];
        pal.roof = villageRoofs[i];
    } else if (style == HouseStyle::Highrise) {
        pal.wall = {0.55f, 0.60f, 0.66f};
        pal.roof = {0.35f, 0.36f, 0.38f};
        pal.window = {0.25f, 0.38f, 0.50f};
    } else {
        pal.wall = townWalls[i];
        pal.roof = townRoofs[i];
    }
    return pal;
}

/// @brief Overrides the style palette with the local-resource material colors and applies the
/// hot-climate lightening (high albedo). Wood = warm planks + dark shingle roof; adobe = sand
/// plaster + clay; concrete = grey + dark glass; stone/brick keep their POM texture sets.
void applyMaterialPalette(Palette& pal, FacadeMaterial mat, const BuildingContext& ctx) {
    switch (mat) {
        case FacadeMaterial::Wood:
            pal.wall = {0.62f, 0.48f, 0.33f};
            pal.roof = {0.32f, 0.22f, 0.15f}; // wood shingles
            break;
        case FacadeMaterial::Adobe:
            pal.wall = {0.86f, 0.72f, 0.52f};
            pal.roof = {0.62f, 0.45f, 0.30f};
            break;
        case FacadeMaterial::Concrete:
            pal.wall = {0.74f, 0.76f, 0.79f};
            pal.roof = {0.42f, 0.43f, 0.46f};
            pal.window = {0.22f, 0.33f, 0.44f};
            break;
        case FacadeMaterial::Stone:
            pal.roof = {0.24f, 0.26f, 0.30f}; // slate
            break;
        case FacadeMaterial::Brick:
            pal.roof = {0.55f, 0.20f, 0.13f}; // red clay tiles
            break;
        default:
            break;
    }
    if (ctx.temperature > 0.65f) // hot: light walls reflect the sun (high albedo)
        pal.wall = pal.wall * (1.f - 0.28f) + fuhgl::math::Vec3{0.28f, 0.28f, 0.28f};
}

// --- surfaces: metric planar UVs + texture tints ---------------------------------------------

/// @brief Planar UV projection per vertex in METERS / tile: u along the face (horizontal tangent
/// t = up x n, so the texture is never mirrored seen from outside), v up the face / up the
/// roof slope (b = n x t). Every wall piece (sill, lintel, segment between two windows) thereby
/// shows the same brick/plank size and the POM height field is continuous across the pieces.
void metricUV(fuhgl::render::MeshData& md, fuhgl::math::Vec2 tile) {
    const fuhgl::math::Vec3 up{0.f, 1.f, 0.f};
    for (std::size_t i = 0; i < md.vertexCount(); ++i) {
        float* v = &md.vertices[i * 11];
        const fuhgl::math::Vec3 pos{v[0], v[1], v[2]};
        const fuhgl::math::Vec3 n{v[3], v[4], v[5]};
        fuhgl::math::Vec3 t = fuhgl::math::cross(up, n);
        if (fuhgl::math::length(t) < 0.2f) t = {1.f, 0.f, 0.f}; // horizontal face: plan view
        t = fuhgl::math::normalize(t);
        const fuhgl::math::Vec3 b = fuhgl::math::normalize(fuhgl::math::cross(n, t));
        v[9] = fuhgl::math::dot(pos, t) / tile.x;
        v[10] = fuhgl::math::dot(pos, b) / tile.y;
    }
}

void setColor(fuhgl::render::MeshData& md, const fuhgl::math::Vec3& c) {
    for (std::size_t i = 0; i < md.vertexCount(); ++i) {
        float* v = &md.vertices[i * 11];
        v[6] = c.x; v[7] = c.y; v[8] = c.z;
    }
}

// --- controlled imperfection: outward-oriented primitives, chamfered box, vertex warp ----

/// @brief Box with all 12 edges chamfered by `b` (6 inset faces + 12 edge quads + 8 corner
/// tris) — no razor-sharp 90° edges, so specular highlights break up realistically.
fuhgl::render::MeshData bevelBox(const fuhgl::math::Vec3& half, float b,
                                 const fuhgl::math::Vec3& col) {
    const float h[3] = {half.x, half.y, half.z};
    b = std::min(b, std::min(half.x, std::min(half.y, half.z)) * 0.45f);
    fuhgl::render::MeshData md;
    const fuhgl::math::Vec3 e[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    // 6 inset faces
    for (int axis = 0; axis < 3; ++axis) {
        const int u = (axis + 1) % 3, v = (axis + 2) % 3;
        for (int s = -1; s <= 1; s += 2) {
            const fuhgl::math::Vec3 c = e[axis] * (s * h[axis]);
            const float hu = h[u] - b, hv = h[v] - b;
            addQuadOut(md, c - e[u] * hu - e[v] * hv, c + e[u] * hu - e[v] * hv,
                       c + e[u] * hu + e[v] * hv, c - e[u] * hu + e[v] * hv,
                       e[axis] * static_cast<float>(s), col);
        }
    }
    // 12 chamfer edge quads (edge along axis a, at sign su on u / sv on v)
    for (int a = 0; a < 3; ++a) {
        const int u = (a + 1) % 3, v = (a + 2) % 3;
        const float ha = h[a] - b;
        for (int su = -1; su <= 1; su += 2)
            for (int sv = -1; sv <= 1; sv += 2) {
                const fuhgl::math::Vec3 out =
                    fuhgl::math::normalize(e[u] * (float)su + e[v] * (float)sv);
                addQuadOut(md,
                           e[a] * (-ha) + e[u] * (su * h[u]) + e[v] * (sv * (h[v] - b)),
                           e[a] * ha + e[u] * (su * h[u]) + e[v] * (sv * (h[v] - b)),
                           e[a] * ha + e[u] * (su * (h[u] - b)) + e[v] * (sv * h[v]),
                           e[a] * (-ha) + e[u] * (su * (h[u] - b)) + e[v] * (sv * h[v]),
                           out, col);
            }
    }
    // 8 corner triangles
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2)
            for (int sz = -1; sz <= 1; sz += 2) {
                const fuhgl::math::Vec3 out =
                    fuhgl::math::normalize(fuhgl::math::Vec3{(float)sx, (float)sy, (float)sz});
                addTriOut(md, {sx * (h[0] - b), sy * h[1], sz * h[2]},
                          {sx * h[0], sy * (h[1] - b), sz * h[2]},
                          {sx * h[0], sy * h[1], sz * (h[2] - b)}, out, col);
            }
    return md;
}

/// @brief Low-frequency vertex warp: displaces vertices by fbm3 noise — walls bow slightly,
/// roofs get uneven. `horizontalOnly` keeps the floor plane intact (walls only).
void warpMesh(fuhgl::render::MeshData& md, const Noise& noise, float amp, unsigned seed,
              bool horizontalOnly) {
    if (amp <= 0.f) return;
    const float f = 1.7f;
    const float ox = seed * 0.731f, oy = seed * 0.373f;
    for (std::size_t i = 0; i < md.vertexCount(); ++i) {
        float* v = &md.vertices[i * 11];
        const float nx = noise.fbm3(v[0] * f + ox, v[1] * f, v[2] * f + oy, 2, Noise::Base::Simplex) - 0.5f;
        const float ny = noise.fbm3(v[0] * f, v[1] * f + ox, v[2] * f + oy, 2, Noise::Base::Simplex) - 0.5f;
        const float nz = noise.fbm3(v[0] * f + oy, v[1] * f + ox, v[2] * f, 2, Noise::Base::Simplex) - 0.5f;
        v[0] += nx * 2.f * amp;
        v[2] += nz * 2.f * amp;
        if (!horizontalOnly) v[1] += ny * 2.f * amp * 0.6f;
    }
}

/// @brief Lets the roof ridge sag slightly in the middle (gravity) — only top verts (|z| small
/// on a gable/hipped roof) move down by a sine over the width.
void sagRoof(fuhgl::render::MeshData& md, float halfW, float sag) {
    if (sag <= 0.f) return;
    float maxY = -1e9f;
    for (std::size_t i = 0; i < md.vertexCount(); ++i)
        maxY = std::max(maxY, md.vertices[i * 11 + 1]);
    for (std::size_t i = 0; i < md.vertexCount(); ++i) {
        float* v = &md.vertices[i * 11];
        if (v[1] > maxY - 0.05f) { // ridge line
            const float t = std::min(1.f, std::max(0.f, (v[0] + halfW) / (2.f * halfW)));
            v[1] -= sag * dmath::sin(fuhgl::math::kPi * t);
        }
    }
}

/// @brief Appends a CSG solid (FuhGLCore render::Solid, marching-tetrahedra mesh) transformed.
void appendSolid(fuhgl::render::MeshData& dst, const fuhgl::render::SolidPtr& s, int res,
                 const fuhgl::math::Vec3& col, const fuhgl::math::Mat4& m) {
    appendTransformed(dst, s->buildMeshData(res, col), m);
}

/// @brief Ivy/vines growing up the front wall from the ground (2D random walk with upward
/// bias + branching, hugging the facade). Density follows the humidity.
void addIvy(fuhgl::render::MeshData& md, float w, float d, float wallH, Rng& rng, const Noise& noise,
            float density, unsigned seed) {
    struct Vine { float x, y; };
    std::vector<Vine> vines;
    const int n = 1 + static_cast<int>(density * 6.f);
    for (int i = 0; i < n; ++i) vines.push_back({rng.range(-w * 0.45f, w * 0.45f), 0.12f});
    const float z = d * 0.5f + 0.014f;
    int quads = 0;
    for (int step = 0; step < 30 && !vines.empty() && quads < 90; ++step) {
        for (std::size_t vi = 0; vi < vines.size();) {
            Vine& vn = vines[vi];
            if (vn.y > wallH * 0.92f) { vines.erase(vines.begin() + vi); continue; }
            const float g = 0.55f + 0.45f * noise.fbm3(vn.x * 3.f + seed * 0.11f, vn.y * 3.f, 7.7f, 2,
                                                       Noise::Base::Simplex);
            const fuhgl::math::Vec3 col{0.16f * g + 0.06f, 0.30f * g + 0.10f, 0.10f * g + 0.04f};
            const float hw = rng.range(0.025f, 0.05f), hh = rng.range(0.05f, 0.09f);
            const float zz = z + (rng.nextf() - 0.5f) * 0.02f;
            addQuadOut(md, {vn.x - hw, vn.y, zz}, {vn.x + hw, vn.y, zz},
                       {vn.x + hw * 0.8f, vn.y + hh, zz + 0.01f}, {vn.x - hw * 0.8f, vn.y + hh, zz + 0.01f},
                       {0.f, 0.f, 1.f}, col);
            vn.y += rng.range(0.10f, 0.20f);
            vn.x += (rng.nextf() - 0.5f) * 0.24f;
            ++quads;
            if (rng.nextf() < 0.2f && vn.y < wallH * 0.8f && vines.size() < 10) // branch
                vines.push_back({vn.x + (rng.nextf() - 0.5f) * 0.3f, vn.y});
            ++vi;
        }
    }
}

// --- interior pipeline: 2D floorplan -> 3D shell with real openings -----------------------
// Step 1: BSP subdivision of the footprint into rooms, room types (graph rules) + adjacency.
// Step 2: doors via a spanning tree over the room adjacency graph + front door on the street
//         (+z) wall of the hall; stairwell room reserved on multi-storey houses.
// Step 3: windows on exterior walls only, per room rules, with min distances to corners/doors.
// Step 4: each wall is built as a segmented 3D extrusion around its openings (real thickness:
//         solid / sill / lintel segments; outer face = facade, inner face + reveals = interior
//         material) — no boolean cutting; slabs with the stairwell hole are FuhGLCore CSG.
// Step 5: prefab props in the openings: CSG door frame (Zarge) + hinged leaf (separate mesh),
//         CSG window frame + sill + glass pane, furniture as CSG sub-meshes at wall anchors.

struct FpOpening {
    float center = 0.f, halfW = 0.f; ///< position + half width along the wall
    float sill = 0.f, top = 0.f;     ///< opening extent relative to the floor level (door: 0..h)
    bool door = false;
    int f0 = 0, f1 = 0;              ///< floor range (0-based, inclusive)
};

struct FpWall {
    int axis = 0;                    ///< 0: runs along X at z = fixed; 1: runs along Z at x = fixed
    float fixed = 0.f;
    float a = 0.f, b = 0.f;          ///< span along the running axis (a < b)
    bool exterior = false;
    float dirOut = 1.f;              ///< exterior walls: side of the outer face (+1/-1); interior: +1
    std::vector<FpOpening> openings; ///< sorted by center
};

struct PlanBuild {
    Floorplan plan;
    std::vector<FpWall> walls;       ///< 4 exterior outline walls + one per shared room edge
};

float roomArea(const PlanRoom& r) { return (r.x1 - r.x0) * (r.z1 - r.z0); }

/// @brief Total length of the room edges lying on the building outline (exterior wall).
float exteriorEdgeLen(const PlanRoom& r, float ix0, float iz0, float ix1, float iz1) {
    const float e = 1e-3f;
    float len = 0.f;
    if (std::fabs(r.z1 - iz1) < e) len += r.x1 - r.x0;
    if (std::fabs(r.z0 - iz0) < e) len += r.x1 - r.x0;
    if (std::fabs(r.x1 - ix1) < e) len += r.z1 - r.z0;
    if (std::fabs(r.x0 - ix0) < e) len += r.z1 - r.z0;
    return len;
}

/// @brief Step 1a: recursive BSP split of the inner rect into rooms (min side / area limits).
void bspSplit(std::vector<PlanRoom>& out, float x0, float z0, float x1, float z1, int depth,
              Rng& rng) {
    const float w = x1 - x0, h = z1 - z0;
    const float minSide = 1.9f;
    if (depth >= 5 || (w < minSide * 1.7f && h < minSide * 1.7f) || w * h < 8.f ||
        (depth >= 2 && rng.nextf() < 0.22f)) {
        PlanRoom r;
        r.x0 = x0; r.z0 = z0; r.x1 = x1; r.z1 = z1;
        r.id = static_cast<int>(out.size());
        out.push_back(r);
        return;
    }
    bool splitX;
    if (w > h * 1.25f) splitX = true;
    else if (h > w * 1.25f) splitX = false;
    else splitX = rng.nextf() < 0.5f;
    if (splitX) {
        if (w < minSide * 2.f) {
            PlanRoom r; r.x0 = x0; r.z0 = z0; r.x1 = x1; r.z1 = z1;
            r.id = static_cast<int>(out.size()); out.push_back(r);
            return;
        }
        const float c = std::min(std::max(x0 + w * rng.range(0.35f, 0.65f), x0 + minSide), x1 - minSide);
        bspSplit(out, x0, z0, c, z1, depth + 1, rng);
        bspSplit(out, c, z0, x1, z1, depth + 1, rng);
    } else {
        if (h < minSide * 2.f) {
            PlanRoom r; r.x0 = x0; r.z0 = z0; r.x1 = x1; r.z1 = z1;
            r.id = static_cast<int>(out.size()); out.push_back(r);
            return;
        }
        const float c = std::min(std::max(z0 + h * rng.range(0.35f, 0.65f), z0 + minSide), z1 - minSide);
        bspSplit(out, x0, z0, x1, c, depth + 1, rng);
        bspSplit(out, x0, c, x1, z1, depth + 1, rng);
    }
}

struct SharedEdge {
    int ra = 0, rb = 0;   ///< the two rooms sharing the wall
    int axis = 0;         ///< 0: wall runs along X at z = fixed; 1: along Z at x = fixed
    float fixed = 0.f, a = 0.f, b = 0.f; ///< span of the shared wall segment
};

/// @brief Step 1b: adjacency graph — pairs of rooms with a shared wall edge (positive overlap).
std::vector<SharedEdge> findSharedEdges(const std::vector<PlanRoom>& rooms) {
    const float e = 1e-3f;
    std::vector<SharedEdge> out;
    for (std::size_t i = 0; i < rooms.size(); ++i)
        for (std::size_t j = i + 1; j < rooms.size(); ++j) {
            const PlanRoom& A = rooms[i];
            const PlanRoom& B = rooms[j];
            if (std::fabs(A.x1 - B.x0) < e || std::fabs(B.x1 - A.x0) < e) {
                const float fx = (std::fabs(A.x1 - B.x0) < e) ? A.x1 : B.x1;
                const float a = std::max(A.z0, B.z0), b = std::min(A.z1, B.z1);
                if (b - a > e) out.push_back({static_cast<int>(i), static_cast<int>(j), 1, fx, a, b});
            } else if (std::fabs(A.z1 - B.z0) < e || std::fabs(B.z1 - A.z0) < e) {
                const float fz = (std::fabs(A.z1 - B.z0) < e) ? A.z1 : B.z1;
                const float a = std::max(A.x0, B.x0), b = std::min(A.x1, B.x1);
                if (b - a > e) out.push_back({static_cast<int>(i), static_cast<int>(j), 0, fz, a, b});
            }
        }
    return out;
}

/// @brief Steps 1-3: builds the floorplan (rooms, doors, windows) and the wall list with the
/// openings already marked on it.
PlanBuild buildPlan(float w, float d, float t, float floorH, int floors, bool shopFront,
                    bool balcony, float balconyX, float ws, Rng& rng) {
    const float e = 1e-3f;
    PlanBuild pb;
    Floorplan& plan = pb.plan;
    plan.width = w;
    plan.depth = d;
    plan.wallThickness = t;
    const float ix0 = -w * 0.5f + t, ix1 = w * 0.5f - t; // inner rect = room area
    const float iz0 = -d * 0.5f + t, iz1 = d * 0.5f - t;

    // --- step 1: BSP rooms + types + adjacency ---
    bspSplit(plan.rooms, ix0, iz0, ix1, iz1, 0, rng);
    std::vector<PlanRoom>& rooms = plan.rooms;
    int hall = 0;
    float best = 1e9f;
    for (std::size_t i = 0; i < rooms.size(); ++i)
        if (std::fabs(rooms[i].z1 - iz1) < e) {
            const float cx = (rooms[i].x0 + rooms[i].x1) * 0.5f;
            if (std::fabs(cx) < best) { best = std::fabs(cx); hall = static_cast<int>(i); }
        }
    plan.hallRoom = hall;
    rooms[hall].type = RoomType::Hall;
    std::vector<SharedEdge> edges = findSharedEdges(rooms);
    if (floors >= 2 && rooms.size() > 2) { // stairwell: smallest non-hall neighbor of the hall
        int stair = -1;
        float bestA = 1e9f;
        for (const SharedEdge& se : edges) {
            const int o = (se.ra == hall) ? se.rb : (se.rb == hall) ? se.ra : -1;
            if (o >= 0 && o != hall && roomArea(rooms[o]) < bestA) { bestA = roomArea(rooms[o]); stair = o; }
        }
        if (stair >= 0) {
            plan.stairRoom = stair;
            rooms[stair].type = RoomType::Stairwell;
        }
    }
    { // remaining rooms: big + much exterior wall -> living/bedroom; small inner -> bath/storage
        std::vector<int> rest;
        for (std::size_t i = 0; i < rooms.size(); ++i)
            if (static_cast<int>(i) != hall && static_cast<int>(i) != plan.stairRoom) rest.push_back(static_cast<int>(i));
        // phase 17: a strict weak ordering with a final index tie-break — the former epsilon
        // comparison was not transitive and equal keys left the order to the std::sort
        // implementation (worlds differed between standard libraries)
        std::sort(rest.begin(), rest.end(), [&](int a, int b) {
            const long long ea = std::llround(exteriorEdgeLen(rooms[a], ix0, iz0, ix1, iz1) * 1000.f);
            const long long eb = std::llround(exteriorEdgeLen(rooms[b], ix0, iz0, ix1, iz1) * 1000.f);
            if (ea != eb) return ea > eb;
            const float aa = roomArea(rooms[a]), ab = roomArea(rooms[b]);
            if (aa != ab) return aa > ab;
            return a < b;
        });
        bool livingDone = false;
        for (const int i : rest) {
            const float ext = exteriorEdgeLen(rooms[i], ix0, iz0, ix1, iz1);
            if (!livingDone && ext > 1e-3f) { rooms[i].type = RoomType::Living; livingDone = true; }
            else if (ext > 1e-3f) rooms[i].type = RoomType::Bedroom;
            else rooms[i].type = roomArea(rooms[i]) < 6.5f ? RoomType::Bath : RoomType::Storage;
        }
        // every house with at least two bedrooms gets a bathroom: houses are mostly one room deep, so no room is
        // an "inner" one and the rule above never fires; the smallest bedroom becomes the bath
        int beds = 0, baths = 0, smallest = -1;
        for (const int i : rest) {
            beds += rooms[i].type == RoomType::Bedroom;
            baths += rooms[i].type == RoomType::Bath;
            if (rooms[i].type == RoomType::Bedroom && (smallest < 0 || roomArea(rooms[i]) < roomArea(rooms[smallest]))) smallest = i;
        }
        if (baths == 0 && beds >= 2 && smallest >= 0 && roomArea(rooms[smallest]) >= 3.2f) rooms[smallest].type = RoomType::Bath;
    }

    // --- walls: 4 exterior outline walls + one interior wall per shared edge ---
    pb.walls.push_back({0, d * 0.5f - t * 0.5f, -w * 0.5f, w * 0.5f, true, 1.f, {}});    // front +z
    pb.walls.push_back({0, -d * 0.5f + t * 0.5f, -w * 0.5f, w * 0.5f, true, -1.f, {}});   // back -z
    pb.walls.push_back({1, w * 0.5f - t * 0.5f, -d * 0.5f + t, d * 0.5f - t, true, 1.f, {}});  // right +x
    pb.walls.push_back({1, -w * 0.5f + t * 0.5f, -d * 0.5f + t, d * 0.5f - t, true, -1.f, {}}); // left -x
    for (const SharedEdge& se : edges)
        pb.walls.push_back({se.axis, se.fixed, se.a, se.b, false, 1.f, {}});
    FpWall& front = pb.walls[0];
    const PlanRoom& hr = rooms[hall];

    // --- step 2: doors — front door on the hall's front edge, then a randomized spanning tree
    //     (Prim) over the adjacency graph so every room stays reachable ---
    PlanDoor fd;
    fd.exterior = true;
    fd.roomA = hall;
    fd.axis = 0;
    fd.fixed = front.fixed;
    fd.center = std::min(std::max((hr.x0 + hr.x1) * 0.5f + rng.range(-0.25f, 0.25f), hr.x0 + 0.6f), hr.x1 - 0.6f);
    fd.width = rng.range(0.9f, 1.0f);
    fd.height = 2.05f;
    fd.floor0 = 0;
    fd.floor1 = 0;
    plan.doors.push_back(fd);
    front.openings.push_back({fd.center, fd.width * 0.5f, 0.f, fd.height, true, 0, 0});
    if (balcony) { // balcony door on the front wall of the first upper floor
        PlanDoor bd;
        bd.exterior = true;
        bd.roomA = hall;
        bd.axis = 0;
        bd.fixed = front.fixed;
        bd.center = std::min(std::max(balconyX, hr.x0 + 0.55f), hr.x1 - 0.55f);
        bd.width = 0.85f;
        bd.height = 1.95f;
        bd.floor0 = 1;
        bd.floor1 = 1;
        plan.doors.push_back(bd);
        front.openings.push_back({bd.center, bd.width * 0.5f, 0.f, bd.height, true, 1, 1});
    }
    std::vector<char> visited(rooms.size(), 0);
    visited[hall] = 1;
    int placed = 1;
    std::vector<char> edgeUsed(edges.size(), 0);
    while (placed < static_cast<int>(rooms.size())) {
        std::vector<int> cand;
        for (std::size_t ei = 0; ei < edges.size(); ++ei)
            if (!edgeUsed[ei] && ((visited[edges[ei].ra] && !visited[edges[ei].rb]) ||
                                  (visited[edges[ei].rb] && !visited[edges[ei].ra])))
                cand.push_back(static_cast<int>(ei));
        if (cand.empty()) break;
        const int ei = cand[rng.next() % cand.size()];
        const SharedEdge& se = edges[ei];
        edgeUsed[ei] = 1;
        const int other = visited[se.ra] ? se.rb : se.ra;
        PlanDoor dr;
        dr.exterior = false;
        dr.roomA = se.ra;
        dr.roomB = se.rb;
        dr.axis = se.axis;
        dr.fixed = se.fixed;
        const float m = 0.5f;
        dr.center = std::min(std::max((se.a + se.b) * 0.5f + rng.range(-0.2f, 0.2f) * (se.b - se.a),
                                       se.a + m), se.b - m);
        dr.width = 0.8f;
        dr.height = 2.0f;
        dr.floor0 = 0;
        dr.floor1 = floors - 1;
        plan.doors.push_back(dr);
        pb.walls[4 + ei].openings.push_back({dr.center, dr.width * 0.5f, 0.f, dr.height, true, 0, floors - 1});
        visited[other] = 1;
        ++placed;
    }
    // a few extra loop doors (non-tree edges) when the shared wall has room left
    for (std::size_t ei = 0; ei < edges.size(); ++ei) {
        if (edgeUsed[ei] || rng.nextf() >= 0.25f) continue;
        const SharedEdge& se = edges[ei];
        FpWall& wl = pb.walls[4 + ei];
        const float c = (se.a + se.b) * 0.5f;
        bool clash = false;
        for (const FpOpening& o : wl.openings)
            if (std::fabs(c - o.center) < 0.4f + o.halfW + 0.3f) clash = true;
        if (clash || se.b - se.a < 1.7f) continue;
        PlanDoor dr;
        dr.exterior = false;
        dr.roomA = se.ra;
        dr.roomB = se.rb;
        dr.axis = se.axis;
        dr.fixed = se.fixed;
        dr.center = c;
        dr.width = 0.8f;
        dr.height = 2.0f;
        dr.floor0 = 0;
        dr.floor1 = floors - 1;
        plan.doors.push_back(dr);
        wl.openings.push_back({c, 0.4f, 0.f, 2.0f, true, 0, floors - 1});
    }

    // --- step 3: windows — exterior edges only, per room type, min distance to corners/doors ---
    auto conflicts = [&](int wi, float c, float hw) {
        for (const FpOpening& o : pb.walls[wi].openings)
            if (std::fabs(c - o.center) < hw + o.halfW + 0.28f) return true;
        return false;
    };
    for (int ri = 0; ri < static_cast<int>(rooms.size()); ++ri) {
        const PlanRoom& r = rooms[ri];
        struct Edge { int wall; float a, b; };
        std::vector<Edge> ext;
        if (std::fabs(r.z1 - iz1) < e) ext.push_back({0, r.x0, r.x1}); // front
        if (std::fabs(r.z0 - iz0) < e) ext.push_back({1, r.x0, r.x1}); // back
        if (std::fabs(r.x1 - ix1) < e) ext.push_back({2, r.z0, r.z1}); // right
        if (std::fabs(r.x0 - ix0) < e) ext.push_back({3, r.z0, r.z1}); // left
        float ww = 0.f, wh = 0.f, sill = 0.f;
        switch (r.type) {
            case RoomType::Living:    ww = std::min(1.6f, std::max(0.8f, 1.25f * ws)); wh = 1.4f; sill = 0.75f; break;
            case RoomType::Bedroom:   ww = std::min(1.4f, std::max(0.7f, 1.05f * ws)); wh = 1.3f; sill = 0.8f; break;
            case RoomType::Bath:      ww = 0.55f; wh = 0.6f; sill = 1.7f; break;  // small, high
            case RoomType::Hall:      ww = 0.65f; wh = 0.7f; sill = 1.55f; break; // small, high
            case RoomType::Stairwell: ww = 0.6f;  wh = 1.1f; sill = 1.1f; break;
            default: break; // Storage: no windows
        }
        if (ww <= 0.f) continue;
        for (const Edge& ed : ext) {
            const float len = ed.b - ed.a;
            int count;
            if (r.type == RoomType::Living) count = std::max(1, static_cast<int>(len / 2.3f));
            else if (r.type == RoomType::Bedroom) count = std::max(1, static_cast<int>(len / 2.8f));
            else count = len > 1.2f ? 1 : 0;
            const float margin = 0.45f + ww * 0.5f; // min distance to the building corners
            if (len < margin * 2.f + 0.3f) continue;
            for (int k = 0; k < count; ++k) {
                float c = ed.a + margin + (k + 0.5f) * (len - 2.f * margin) / count;
                if (conflicts(ed.wall, c, ww * 0.5f)) {
                    c += 0.35f;
                    if (conflicts(ed.wall, c, ww * 0.5f)) c -= 0.7f;
                    if (conflicts(ed.wall, c, ww * 0.5f)) continue; // keep min distance to doors
                }
                PlanWindow win;
                win.room = ri;
                win.axis = pb.walls[ed.wall].axis;
                win.fixed = pb.walls[ed.wall].fixed;
                win.center = c;
                win.width = ww;
                win.sill = sill;
                win.height = wh;
                win.floor0 = 0;
                win.floor1 = floors - 1;
                if (shopFront && ed.wall == 0 && ri == hall) win.floor0 = 1; // floor 0 = display windows
                plan.windows.push_back(win);
                pb.walls[ed.wall].openings.push_back({c, ww * 0.5f, sill, sill + wh, false, win.floor0, win.floor1});
            }
        }
    }
    // shop front: the hall's front edge on the ground floor gets big display windows beside the door
    if (shopFront) {
        const PlanDoor& d0 = plan.doors[0];
        const float seg[2][2] = {{hr.x0 + 0.4f, d0.center - d0.width * 0.5f - 0.3f},
                                 {d0.center + d0.width * 0.5f + 0.3f, hr.x1 - 0.4f}};
        for (const auto& s : seg) {
            const float len = s[1] - s[0];
            if (len < 0.9f) continue;
            const float c = (s[0] + s[1]) * 0.5f;
            PlanWindow win;
            win.room = hall;
            win.axis = 0;
            win.fixed = front.fixed;
            win.center = c;
            win.width = len;
            win.sill = 0.25f;
            win.height = std::max(1.2f, floorH - 0.95f);
            win.floor0 = 0;
            win.floor1 = 0;
            plan.windows.push_back(win);
            front.openings.push_back({c, len * 0.5f, win.sill, win.sill + win.height, false, 0, 0});
        }
    }
    for (FpWall& wl : pb.walls)
        std::stable_sort(wl.openings.begin(), wl.openings.end(), // phase 17: ties keep insertion order
                         [](const FpOpening& a, const FpOpening& b) { return a.center < b.center; });
    return pb;
}

/// @brief Step 4: emits one wall for floor `f` (y in [y0,y1]) as a segmented extrusion around its
/// openings: solid / sill / lintel segments; outer face -> `out` (facade), inner face + jamb and
/// sill/lintel reveals -> `in` (interior material). Wall thickness `t` centered on the wall line.
void emitWallShell(fuhgl::render::MeshData& out, fuhgl::render::MeshData& in, const FpWall& wl,
                   float t, float y0, float y1, int f, float ix0, float ix1, float iz0, float iz1,
                   const fuhgl::math::Vec3& colOut, const fuhgl::math::Vec3& colIn,
                   const fuhgl::math::Vec3& colReveal) {
    std::vector<FpOpening> ops;
    for (const FpOpening& o : wl.openings)
        if (o.f0 <= f && f <= o.f1) ops.push_back(o);
    struct Seg { float a, b, sy0, sy1; };
    std::vector<Seg> segs;
    float cursor = wl.a;
    for (const FpOpening& o : ops) {
        const float oa = o.center - o.halfW, ob = o.center + o.halfW;
        if (oa > cursor + 1e-4f) segs.push_back({cursor, oa, y0, y1});          // massive piece
        const float sy0 = y0 + o.sill, sy1 = y0 + o.top;
        if (sy0 > y0 + 1e-4f) segs.push_back({oa, ob, y0, sy0});                  // sill (Brüstung)
        if (sy1 < y1 - 1e-4f) segs.push_back({oa, ob, sy1, y1});                  // lintel (Sturz)
        cursor = std::max(cursor, ob);
    }
    if (cursor < wl.b - 1e-4f) segs.push_back({cursor, wl.b, y0, y1});
    if (segs.empty()) return;
    const float zo = wl.fixed + wl.dirOut * t * 0.5f; // outer face plane
    const float zi = wl.fixed - wl.dirOut * t * 0.5f; // inner face plane
    auto P = [&](float along, float y, float plane) {
        return wl.axis == 0 ? fuhgl::math::Vec3{along, y, plane}
                            : fuhgl::math::Vec3{plane, y, along};
    };
    const fuhgl::math::Vec3 nOut =
        wl.axis == 0 ? fuhgl::math::Vec3{0.f, 0.f, wl.dirOut} : fuhgl::math::Vec3{wl.dirOut, 0.f, 0.f};
    const fuhgl::math::Vec3 u =
        wl.axis == 0 ? fuhgl::math::Vec3{1.f, 0.f, 0.f} : fuhgl::math::Vec3{0.f, 0.f, 1.f};
    const fuhgl::math::Vec3 up{0.f, 1.f, 0.f};
    for (const Seg& s : segs) {
        if (wl.exterior) // outer face: facade mesh (POM target app-side)
            addQuadOut(out, P(s.a, s.sy0, zo), P(s.b, s.sy0, zo), P(s.b, s.sy1, zo), P(s.a, s.sy1, zo), nOut, colOut);
        else // interior wall: both sides face rooms -> both into the interior mesh
            addQuadOut(in, P(s.a, s.sy0, zo), P(s.b, s.sy0, zo), P(s.b, s.sy1, zo), P(s.a, s.sy1, zo), nOut, colIn);
        // inner face: interior mesh
        addQuadOut(in, P(s.b, s.sy0, zi), P(s.a, s.sy0, zi), P(s.a, s.sy1, zi), P(s.b, s.sy1, zi), -nOut, colIn);
        // end caps only at the wall boundary — skipped where the end lies on the inner plane of
        // an exterior wall (corner / T into the shell), else the cap would be coplanar with it
        const float e = 1e-4f;
        const bool capA = std::fabs(s.a - wl.a) < e &&
                          !(wl.axis == 0 ? (std::fabs(wl.a - ix0) < e || std::fabs(wl.a - ix1) < e)
                                         : (std::fabs(wl.a - iz0) < e || std::fabs(wl.a - iz1) < e));
        const bool capB = std::fabs(s.b - wl.b) < e &&
                          !(wl.axis == 0 ? (std::fabs(wl.b - ix0) < e || std::fabs(wl.b - ix1) < e)
                                         : (std::fabs(wl.b - iz0) < e || std::fabs(wl.b - iz1) < e));
        if (capA)
            addQuadOut(wl.exterior ? out : in, P(s.a, s.sy0, zi), P(s.a, s.sy0, zo), P(s.a, s.sy1, zo),
                       P(s.a, s.sy1, zi), -u, wl.exterior ? colOut : colIn);
        if (capB)
            addQuadOut(wl.exterior ? out : in, P(s.b, s.sy0, zo), P(s.b, s.sy0, zi), P(s.b, s.sy1, zi),
                       P(s.b, s.sy1, zo), u, wl.exterior ? colOut : colIn);
    }
    // opening reveals: jambs + sill top + lintel bottom, through the full wall thickness
    for (const FpOpening& o : ops) {
        const float oa = o.center - o.halfW, ob = o.center + o.halfW;
        const float sy0 = y0 + o.sill, sy1 = y0 + o.top;
        addQuadOut(in, P(oa, sy0, zi), P(oa, sy0, zo), P(oa, sy1, zo), P(oa, sy1, zi), -u, colReveal);
        addQuadOut(in, P(ob, sy0, zo), P(ob, sy0, zi), P(ob, sy1, zi), P(ob, sy1, zo), u, colReveal);
        if (sy0 > y0 + 1e-4f)
            addQuadOut(in, P(oa, sy0, zi), P(ob, sy0, zi), P(ob, sy0, zo), P(oa, sy0, zo), up, colReveal);
        if (sy1 < y1 - 1e-4f)
            addQuadOut(in, P(oa, sy1, zo), P(ob, sy1, zo), P(ob, sy1, zi), P(oa, sy1, zi), -up, colReveal);
    }
}

/// @brief Step 4 (slabs): ground floor plate, per-storey slabs (FuhGLCore CSG difference keeps
/// the stairwell opening of the upper floors) and the ceiling under the roof.
void emitSlabs(fuhgl::render::MeshData& in, const PlanBuild& pb, float w, float d, float t,
               float floorH, int floors, float wallH, const fuhgl::math::Vec3& slabCol,
               const fuhgl::math::Vec3& floorCol) {
    const float iw = w - 2.f * t, id = d - 2.f * t;
    const fuhgl::math::Mat4 idm = fuhgl::math::translate({0.f, 0.f, 0.f});
    appendSolid(in, fuhgl::render::translated(fuhgl::render::makeCube({iw * 0.5f, 0.04f, id * 0.5f}),
                                              {0.f, 0.02f, 0.f}), 12, floorCol, idm); // ground plate
    const float slabT = 0.18f;
    for (int f = 1; f < floors; ++f) {
        const float yTop = f * floorH;
        fuhgl::render::SolidPtr slab = fuhgl::render::translated(
            fuhgl::render::makeCube({iw * 0.5f, slabT * 0.5f, id * 0.5f}), {0.f, yTop - slabT * 0.5f, 0.f});
        if (pb.plan.stairRoom >= 0) { // stairwell opening: the upper floor keeps the stair hole
            const PlanRoom& sr = pb.plan.rooms[pb.plan.stairRoom];
            slab = slab - fuhgl::render::translated(
                fuhgl::render::makeCube({(sr.x1 - sr.x0) * 0.5f - 0.02f, slabT,
                                         (sr.z1 - sr.z0) * 0.5f - 0.02f}),
                {(sr.x0 + sr.x1) * 0.5f, yTop - slabT * 0.5f, (sr.z0 + sr.z1) * 0.5f});
        }
        appendSolid(in, slab, 26, slabCol, idm);
    }
    appendSolid(in, fuhgl::render::translated(fuhgl::render::makeCube({iw * 0.5f, 0.03f, id * 0.5f}),
                                              {0.f, wallH - 0.03f, 0.f}), 12, slabCol, idm); // ceiling
}

/// @brief Straight stair run inside the stairwell room, from `yBase` up by `rise`.
void emitStairs(fuhgl::render::MeshData& in, const PlanRoom& sr, float yBase, float rise,
                const fuhgl::math::Vec3& col) {
    const bool alongX = (sr.x1 - sr.x0) >= (sr.z1 - sr.z0);
    const float len = alongX ? sr.x1 - sr.x0 : sr.z1 - sr.z0;
    const float wid = alongX ? sr.z1 - sr.z0 : sr.x1 - sr.x0;
    const int steps = std::max(5, static_cast<int>(rise / 0.18f));
    const float run = len * 0.9f, step = run / steps, h = rise / steps;
    const float ac = alongX ? (sr.x0 + sr.x1) * 0.5f : (sr.z0 + sr.z1) * 0.5f;
    const float wc = alongX ? (sr.z0 + sr.z1) * 0.5f : (sr.x0 + sr.x1) * 0.5f;
    for (int k = 0; k < steps; ++k) {
        const float along = (alongX ? sr.x0 : sr.z0) + 0.05f + step * (k + 0.5f);
        const float y = yBase + h * (k + 0.5f);
        if (alongX) appendBox(in, {step * 0.5f, h * 0.5f, wid * 0.5f}, {along, y, wc}, col);
        else appendBox(in, {wid * 0.5f, h * 0.5f, step * 0.5f}, {wc, y, along}, col);
    }
    (void)ac;
}

/// @brief Step 5: door prop in one opening — CSG frame ring (Zarge) into `details`, hinged leaf
/// (ajar) + handle into `doors` (separate mesh so the app can animate the leaf at the hinge).
void emitDoorProps(fuhgl::render::MeshData& details, fuhgl::render::MeshData& doors,
                   const PlanDoor& d, float t, float floorH, const fuhgl::math::Vec3& frameCol,
                   const fuhgl::math::Vec3& leafCol, Rng& rng, const float* fixedAngle = nullptr) {
    for (int f = d.floor0; f <= d.floor1; ++f) {
        const float y0 = f * floorH;
        const float cy = y0 + (d.height + 0.06f) * 0.5f;
        fuhgl::render::SolidPtr frame =
            fuhgl::render::translated(
                fuhgl::render::makeCube({d.width * 0.5f + 0.05f, (d.height + 0.06f) * 0.5f, t * 0.5f + 0.04f}),
                {0.f, 0.f, 0.f}) -
            fuhgl::render::translated(
                fuhgl::render::makeCube({d.width * 0.5f - 0.02f, d.height * 0.5f, t * 0.5f + 0.08f}),
                {0.f, -0.03f, 0.f});
        const fuhgl::math::Mat4 fm = d.axis == 0
            ? fuhgl::math::translate({d.center, cy, d.fixed})
            : fuhgl::math::translate({d.fixed, cy, d.center});
        // rotate the frame ring into the wall plane (axis 1 walls: width runs along z)
        appendSolid(details, frame, 6, frameCol,
                    d.axis == 0 ? fm : fm * fuhgl::math::rotateY(fuhgl::math::kPi * 0.5f));
        // leaf: hung at one jamb (hinge), slightly ajar
        const float lw = d.width - 0.08f, lh = d.height - 0.05f;
        const float ang = fixedAngle ? *fixedAngle : (rng.nextf() < 0.5f ? -1.f : 1.f) * rng.range(0.06f, 0.55f);
        const float hx = d.axis == 0 ? d.center - d.width * 0.5f + 0.04f : d.fixed;
        const float hz = d.axis == 0 ? d.fixed : d.center - d.width * 0.5f + 0.04f;
        const fuhgl::math::Mat4 hinge =
            fuhgl::math::translate({hx, y0 + d.height * 0.5f, hz}) * fuhgl::math::rotateY(ang);
        fuhgl::render::MeshData leaf = d.axis == 0
            ? fuhgl::render::shapes::boxData({lw * 0.5f, lh * 0.5f, 0.02f}, leafCol)
            : fuhgl::render::shapes::boxData({0.02f, lh * 0.5f, lw * 0.5f}, leafCol);
        const fuhgl::math::Mat4 lm = hinge * (d.axis == 0
            ? fuhgl::math::translate({lw * 0.5f, 0.f, 0.f})
            : fuhgl::math::translate({0.f, 0.f, lw * 0.5f}));
        appendTransformed(doors, leaf, lm);
        fuhgl::render::MeshData knob = fuhgl::render::shapes::boxData({0.015f, 0.03f, 0.05f}, leafCol * 0.7f);
        appendTransformed(doors, knob, hinge * (d.axis == 0
            ? fuhgl::math::translate({lw - 0.12f, 0.f, 0.05f})
            : fuhgl::math::translate({0.05f, 0.f, lw - 0.12f})));
    }
}

/// @brief Step 5: window prop in one opening — CSG frame ring + mullions + sill into `details`,
/// glass pane into `glass`; optional shutters on the outer face.
void emitWindowProps(fuhgl::render::MeshData& details, fuhgl::render::MeshData& glass,
                     const PlanWindow& win, float t, float floorH, bool shutters, float ws,
                     const fuhgl::math::Vec3& frameCol, const fuhgl::math::Vec3& sillCol,
                     const fuhgl::math::Vec3& shutterCol, const fuhgl::math::Vec3& glassCol) {
    const float dirOut = win.fixed > 0.f ? 1.f : -1.f;
    for (int f = win.floor0; f <= win.floor1; ++f) {
        const float y0 = f * floorH;
        const float cy = y0 + win.sill + win.height * 0.5f;
        // frame ring (CSG: outer box minus inner box), through the wall thickness
        fuhgl::render::SolidPtr frame =
            fuhgl::render::makeCube({win.width * 0.5f + 0.04f, win.height * 0.5f + 0.04f, t * 0.5f + 0.02f}) -
            fuhgl::render::makeCube({win.width * 0.5f - 0.045f, win.height * 0.5f - 0.045f, t * 0.5f + 0.06f});
        fuhgl::math::Mat4 fm = win.axis == 0
            ? fuhgl::math::translate({win.center, cy, win.fixed})
            : fuhgl::math::translate({win.fixed, cy, win.center});
        if (win.axis == 1) fm = fm * fuhgl::math::rotateY(fuhgl::math::kPi * 0.5f);
        appendSolid(details, frame, 6, frameCol, fm);
        // mullions on larger windows
        if (win.width >= 0.9f) {
            if (win.axis == 0) {
                appendBox(details, {0.025f, win.height * 0.5f, 0.02f}, {win.center, cy, win.fixed}, frameCol);
                appendBox(details, {win.width * 0.5f, 0.025f, 0.02f}, {win.center, cy, win.fixed}, frameCol);
            } else {
                appendBox(details, {0.02f, win.height * 0.5f, 0.025f}, {win.fixed, cy, win.center}, frameCol);
                appendBox(details, {0.02f, 0.025f, win.width * 0.5f}, {win.fixed, cy, win.center}, frameCol);
            }
        }
        // sill (Fensterbank), protruding on both sides of the wall
        if (win.axis == 0)
            appendBox(details, {win.width * 0.5f + 0.06f, 0.035f, t * 0.5f + 0.05f},
                      {win.center, y0 + win.sill - 0.02f, win.fixed + dirOut * 0.03f}, sillCol);
        else
            appendBox(details, {t * 0.5f + 0.05f, 0.035f, win.width * 0.5f + 0.06f},
                      {win.fixed + dirOut * 0.03f, y0 + win.sill - 0.02f, win.center}, sillCol);
        // glass pane in its own mesh (reflective material app-side)
        if (win.axis == 0)
            appendBox(glass, {win.width * 0.5f - 0.05f, win.height * 0.5f - 0.05f, 0.008f},
                      {win.center, cy, win.fixed}, glassCol);
        else
            appendBox(glass, {0.008f, win.height * 0.5f - 0.05f, win.width * 0.5f - 0.05f},
                      {win.fixed, cy, win.center}, glassCol);
        // shutters (Fensterläden) flanking the window on the outer face
        if (shutters) {
            const float zo = win.fixed + dirOut * (t * 0.5f + 0.02f);
            for (int s = -1; s <= 1; s += 2) {
                if (win.axis == 0)
                    appendBox(details, {0.09f * ws + 0.04f, win.height * 0.5f, 0.02f},
                              {win.center + s * (win.width * 0.5f + 0.13f), cy, zo}, shutterCol);
                else
                    appendBox(details, {0.02f, win.height * 0.5f, 0.09f * ws + 0.04f},
                              {zo, cy, win.center + s * (win.width * 0.5f + 0.13f)}, shutterCol);
            }
        }
    }
}

/// @brief Furniture prop set: every piece is a handful of flat-coloured boxes in local space (origin on the
/// floor, centred on its footprint, +z = front), instanced per room by appendTransformed. (Boxes, not
/// low-resolution CSG: a 5 cm tabletop or a bathtub wall vanishes in a marching-tetrahedra grid.)
struct FurnSet {
    fuhgl::render::MeshData table, chair, bed, wardrobe, tub, basin, shelf, sofa, nightstand, toilet;
    fuhgl::math::Vec3 wood{0.45f, 0.33f, 0.22f};
    fuhgl::math::Vec3 white{0.85f, 0.86f, 0.88f};
};

FurnSet makeFurniture() {
    using V = fuhgl::math::Vec3;
    FurnSet fs;
    const V wood = fs.wood, dark = wood * 0.7f, white = fs.white;
    const V cloth{0.42f, 0.30f, 0.30f}, linen{0.88f, 0.86f, 0.80f};
    auto box = [](fuhgl::render::MeshData& m, V half, V pos, V col) { appendBox(m, half, pos, col); };
    // table 1.1 x 1.1 m, top 5 cm, four legs
    box(fs.table, {0.55f, 0.025f, 0.55f}, {0.f, 0.72f, 0.f}, wood);
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sz = -1; sz <= 1; sz += 2) box(fs.table, {0.03f, 0.35f, 0.03f}, {sx * 0.5f, 0.35f, sz * 0.5f}, dark);
    // chair: seat, back (towards -z), four legs
    box(fs.chair, {0.2f, 0.02f, 0.2f}, {0.f, 0.45f, 0.f}, wood);
    box(fs.chair, {0.2f, 0.15f, 0.015f}, {0.f, 0.62f, -0.185f}, wood);
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sz = -1; sz <= 1; sz += 2) box(fs.chair, {0.02f, 0.22f, 0.02f}, {sx * 0.17f, 0.22f, sz * 0.17f}, dark);
    // bed 0.92 x 2.1 m: frame, mattress, headboard (-z), pillow, blanket
    box(fs.bed, {0.46f, 0.1f, 1.02f}, {0.f, 0.2f, 0.f}, wood);
    box(fs.bed, {0.43f, 0.09f, 0.97f}, {0.f, 0.39f, 0.f}, linen);
    box(fs.bed, {0.43f, 0.025f, 0.55f}, {0.f, 0.485f, 0.38f}, cloth);
    box(fs.bed, {0.46f, 0.32f, 0.03f}, {0.f, 0.52f, -1.02f}, dark);
    box(fs.bed, {0.3f, 0.05f, 0.14f}, {0.f, 0.51f, -0.72f}, white);
    // wardrobe 1.0 x 0.6 x 1.8 m: carcass, two door panels with handles
    box(fs.wardrobe, {0.5f, 0.9f, 0.3f}, {0.f, 0.9f, 0.f}, wood);
    for (int sx = -1; sx <= 1; sx += 2) {
        box(fs.wardrobe, {0.235f, 0.84f, 0.012f}, {sx * 0.245f, 0.9f, 0.306f}, wood * 1.12f);
        box(fs.wardrobe, {0.012f, 0.1f, 0.02f}, {sx * 0.04f, 0.9f, 0.33f}, dark);
    }
    // bathtub 1.3 x 0.7 m with a real hollow (four walls + bottom)
    box(fs.tub, {0.65f, 0.28f, 0.06f}, {0.f, 0.28f, -0.29f}, white);
    box(fs.tub, {0.65f, 0.28f, 0.06f}, {0.f, 0.28f, 0.29f}, white);
    box(fs.tub, {0.06f, 0.28f, 0.23f}, {-0.59f, 0.28f, 0.f}, white);
    box(fs.tub, {0.06f, 0.28f, 0.23f}, {0.59f, 0.28f, 0.f}, white);
    box(fs.tub, {0.59f, 0.06f, 0.23f}, {0.f, 0.1f, 0.f}, white * 0.92f);
    // wash basin on a pedestal with a tap
    box(fs.basin, {0.07f, 0.38f, 0.07f}, {0.f, 0.38f, 0.f}, white);
    box(fs.basin, {0.22f, 0.05f, 0.17f}, {0.f, 0.83f, 0.f}, white);
    box(fs.basin, {0.02f, 0.06f, 0.02f}, {0.f, 0.94f, -0.12f}, dark * 1.4f);
    // shelf 0.9 x 0.32 x 1.1 m: three boards + two sides
    for (float y : {0.2f, 0.55f, 0.9f}) box(fs.shelf, {0.45f, 0.015f, 0.16f}, {0.f, y, 0.f}, wood);
    for (int sx = -1; sx <= 1; sx += 2) box(fs.shelf, {0.015f, 0.55f, 0.16f}, {sx * 0.435f, 0.55f, 0.f}, wood);
    // sofa 1.9 x 0.85 m: seat, back (towards -z), two arms
    box(fs.sofa, {0.95f, 0.2f, 0.42f}, {0.f, 0.2f, 0.f}, cloth);
    box(fs.sofa, {0.95f, 0.22f, 0.09f}, {0.f, 0.55f, -0.33f}, cloth * 0.9f);
    for (int sx = -1; sx <= 1; sx += 2) box(fs.sofa, {0.1f, 0.15f, 0.42f}, {sx * 0.85f, 0.5f, 0.f}, cloth * 0.85f);
    // bedside table 0.4 x 0.4 m
    box(fs.nightstand, {0.2f, 0.25f, 0.2f}, {0.f, 0.25f, 0.f}, wood);
    box(fs.nightstand, {0.17f, 0.04f, 0.012f}, {0.f, 0.36f, 0.205f}, dark);
    // toilet 0.4 x 0.7 m: bowl, seat, cistern (towards -z)
    box(fs.toilet, {0.18f, 0.2f, 0.28f}, {0.f, 0.2f, 0.05f}, white);
    box(fs.toilet, {0.17f, 0.02f, 0.25f}, {0.f, 0.42f, 0.06f}, white * 0.95f);
    box(fs.toilet, {0.18f, 0.2f, 0.09f}, {0.f, 0.6f, -0.25f}, white);
    return fs;
}

fuhgl::math::Vec2 furnHalf(FurnitureKind k) {
    switch (k) {
        case FurnitureKind::Table: return {0.55f, 0.55f};
        case FurnitureKind::Chair: return {0.2f, 0.2f};
        case FurnitureKind::Bed: return {0.46f, 1.05f};
        case FurnitureKind::Wardrobe: return {0.5f, 0.35f};
        case FurnitureKind::Tub: return {0.65f, 0.35f};
        case FurnitureKind::Basin: return {0.22f, 0.22f};
        case FurnitureKind::Shelf: return {0.45f, 0.16f};
        case FurnitureKind::Sofa: return {0.95f, 0.42f};
        case FurnitureKind::Nightstand: return {0.2f, 0.22f};
        case FurnitureKind::Toilet: return {0.18f, 0.34f};
    }
    return {0.3f, 0.3f};
}

const fuhgl::render::MeshData& furnMesh(const FurnSet& fs, FurnitureKind k) {
    switch (k) {
        case FurnitureKind::Table: return fs.table;
        case FurnitureKind::Chair: return fs.chair;
        case FurnitureKind::Bed: return fs.bed;
        case FurnitureKind::Wardrobe: return fs.wardrobe;
        case FurnitureKind::Tub: return fs.tub;
        case FurnitureKind::Basin: return fs.basin;
        case FurnitureKind::Shelf: return fs.shelf;
        case FurnitureKind::Sofa: return fs.sofa;
        case FurnitureKind::Nightstand: return fs.nightstand;
        case FurnitureKind::Toilet: return fs.toilet;
    }
    return fs.table;
}

/// @brief True if the room has a window on side `side` (0 = +z front, 1 = -z back, 2 = +x, 3 = -x).
bool roomSideHasWindow(const Floorplan& plan, int room, int side) {
    for (const PlanWindow& win : plan.windows) {
        if (win.room != room) continue;
        const int wside = win.axis == 0 ? (win.fixed > 0.f ? 0 : 1) : (win.fixed > 0.f ? 2 : 3);
        if (wside == side) return true;
    }
    return false;
}

/// @brief Step 5: furnishes one room on floor base `y` — furniture stands at wall anchors
/// (bed headboard / wardrobe / shelves on a wall without a window), living room gets a table.
void furnishRoom(fuhgl::render::MeshData& interior, Floorplan& plan, int ri, int floorIdx, float y,
                 const FurnSet& fs, Rng& rng, int& count, bool emit) {
    const PlanRoom& r = plan.rooms[ri];
    const float cx = (r.x0 + r.x1) * 0.5f, cz = (r.z0 + r.z1) * 0.5f;
    const float span[4] = {r.x1 - r.x0, r.x1 - r.x0, r.z1 - r.z0, r.z1 - r.z0};
    auto freeSide = [&](float need, int not1 = -1, int not2 = -1) {
        for (int s = 0; s < 4; ++s)
            if (s != not1 && s != not2 && !roomSideHasWindow(plan, ri, s) && span[s] >= need) return s;
        return -1;
    };
    // every piece is recorded as a slot; it only goes into the mesh when `emit` (empty rooms otherwise)
    // A piece is only placed when its (rotated) footprint lies inside the room and clears the pieces already
    // there, so nothing pokes through a wall or sits inside another piece.
    auto place = [&](FurnitureKind kind, float px, float pz, float rotY) -> bool {
        const fuhgl::math::Vec2 he = furnHalf(kind);
        const float cr = std::fabs(dmath::cos(rotY)), sr = std::fabs(dmath::sin(rotY));
        const float ex = he.x * cr + he.y * sr, ez = he.x * sr + he.y * cr;
        if (px - ex < r.x0 - 0.03f || px + ex > r.x1 + 0.03f || pz - ez < r.z0 - 0.03f || pz + ez > r.z1 + 0.03f)
            return false;
        for (const FurnitureSlot& o : plan.furniture) {
            if (o.room != ri || o.floor != floorIdx) continue;
            const float oc = std::fabs(dmath::cos(o.rotY)), os = std::fabs(dmath::sin(o.rotY));
            const float ox = o.halfX * oc + o.halfZ * os, oz = o.halfX * os + o.halfZ * oc;
            if (std::fabs(px - o.x) < ex + ox - 0.03f && std::fabs(pz - o.z) < ez + oz - 0.03f) return false;
        }
        plan.furniture.push_back({kind, ri, floorIdx, px, y, pz, rotY, he.x, he.y, emit});
        if (emit)
            appendTransformed(interior, furnMesh(fs, kind),
                              fuhgl::math::translate({px, y, pz}) * fuhgl::math::rotateY(rotY));
        return true;
    };
    // a spot against wall `side` (0 = +z, 1 = -z, 2 = +x, 3 = -x), `back` = distance of the piece centre
    // from the wall, `along` = offset along the wall from the room centre; the piece faces into the room
    struct Spot { float x, z, rot; };
    auto wallSpot = [&](int side, float back, float along) {
        const float kPi = fuhgl::math::kPi;
        const float lim = std::max(0.f, span[side] * 0.5f - 0.1f);
        along = std::min(std::max(along, -lim), lim);
        switch (side) {
            case 0: return Spot{cx + along, r.z1 - back, 0.f};
            case 1: return Spot{cx + along, r.z0 + back, kPi};
            case 2: return Spot{r.x1 - back, cz + along, kPi * 0.5f};
            default: return Spot{r.x0 + back, cz + along, -kPi * 0.5f};
        }
    };
    switch (r.type) {
        case RoomType::Living: {
            place(FurnitureKind::Table, cx, cz, 0.f);
            // four chairs at the table sides, facing it
            const float d = 0.82f, kPi = fuhgl::math::kPi;
            place(FurnitureKind::Chair, cx + d, cz, -kPi * 0.5f);
            place(FurnitureKind::Chair, cx - d, cz, kPi * 0.5f);
            place(FurnitureKind::Chair, cx, cz + d, kPi);
            place(FurnitureKind::Chair, cx, cz - d, 0.f);
            // sofa against a free wall when the room is deep enough to keep the table set clear of it
            for (int s = 0; s < 4; ++s) {
                const float depthAcross = s < 2 ? r.z1 - r.z0 : r.x1 - r.x0;
                if (!roomSideHasWindow(plan, ri, s) && span[s] >= 2.6f && depthAcross >= 3.8f) {
                    const Spot sp = wallSpot(s, 0.5f, (rng.nextf() - 0.5f) * (span[s] - 2.4f));
                    place(FurnitureKind::Sofa, sp.x, sp.z, sp.rot);
                    break;
                }
            }
            if (emit) ++count;
            break;
        }
        case RoomType::Bedroom: {
            const int bs = freeSide(2.1f); // bed length along the wall; headboard on a free wall
            if (bs >= 0) {
                float rot = 0.f, px = cx, pz = cz;
                if (bs == 0) { rot = fuhgl::math::kPi; pz = r.z1 - 1.05f; }
                else if (bs == 1) { rot = 0.f; pz = r.z0 + 1.05f; }
                else if (bs == 2) { rot = -fuhgl::math::kPi * 0.5f; px = r.x1 - 1.05f; }
                else { rot = fuhgl::math::kPi * 0.5f; px = r.x0 + 1.05f; }
                if (bs < 2) px = std::min(std::max(px, r.x0 + 0.6f), r.x1 - 0.6f);
                else pz = std::min(std::max(pz, r.z0 + 0.6f), r.z1 - 0.6f);
                const bool bedPlaced = place(FurnitureKind::Bed, px, pz, rot);
                // bedside table at the head end, beside the bed (kept inside the room)
                const fuhgl::math::Vec4 o = fuhgl::math::rotateY(rot) * fuhgl::math::Vec4{0.72f, 0.f, -0.78f, 1.f};
                const float nx = px + o.x, nz = pz + o.z;
                if (bedPlaced) place(FurnitureKind::Nightstand, nx, nz, rot);
                if (emit) ++count;
            }
            const int ws2 = freeSide(1.1f, bs);
            if (ws2 >= 0) {
                const Spot sp = wallSpot(ws2, 0.35f, (rng.nextf() - 0.5f) * std::max(0.f, span[ws2] - 1.4f));
                place(FurnitureKind::Wardrobe, sp.x, sp.z, sp.rot);
                if (emit) ++count;
            }
            break;
        }
        case RoomType::Bath: {
            const int ts = freeSide(1.5f); // the tub lies along a free wall, the basin beside it
            if (ts >= 0) {
                const Spot tub = wallSpot(ts, 0.4f, 0.f);
                if (place(FurnitureKind::Tub, tub.x, tub.z, tub.rot)) {
                    const Spot ba = wallSpot(ts, 0.3f, 0.9f);
                    place(FurnitureKind::Basin, ba.x, ba.z, ba.rot);
                    if (emit) ++count;
                }
            }
            const int cs = freeSide(0.9f, ts);
            if (cs >= 0) { // toilet on another free wall
                const Spot sp = wallSpot(cs, 0.36f, (rng.nextf() - 0.5f) * std::max(0.f, span[cs] - 1.0f));
                place(FurnitureKind::Toilet, sp.x, sp.z, sp.rot);
            }
            break;
        }
        case RoomType::Storage: {
            const int ss = freeSide(1.0f);
            if (ss >= 0) {
                const Spot sp = wallSpot(ss, 0.2f, (rng.nextf() - 0.5f) * std::max(0.f, span[ss] - 1.2f));
                place(FurnitureKind::Shelf, sp.x, sp.z, sp.rot);
                if (emit) ++count;
            }
            break;
        }
        default:
            break; // Hall / Stairwell stay open (stairs are emitted separately)
    }
}

} // namespace

void HouseGenerator::buildDoor(const PlanDoor& d, float wallThickness, float floorHeight,
                               fuhgl::render::MeshData& details, fuhgl::render::MeshData& doors,
                               float openAngle) {
    Rng rng(1u);
    emitDoorProps(details, doors, d, wallThickness, floorHeight, {0.88f, 0.87f, 0.84f}, {0.45f, 0.30f, 0.18f}, rng,
                  &openAngle);
}

void HouseGenerator::buildWindow(const PlanWindow& w, float wallThickness, float floorHeight,
                                 fuhgl::render::MeshData& details, fuhgl::render::MeshData& glass, bool shutters) {
    emitWindowProps(details, glass, w, wallThickness, floorHeight, shutters, 1.f, {0.88f, 0.87f, 0.84f},
                    {0.75f, 0.74f, 0.72f}, {0.35f, 0.42f, 0.33f}, {0.45f, 0.62f, 0.75f});
}

fuhgl::render::MeshData HouseGenerator::buildFurniture(FurnitureKind kind) {
    return furnMesh(makeFurniture(), kind);
}

fuhgl::math::Vec2 HouseGenerator::furnitureHalfExtents(FurnitureKind kind) { return furnHalf(kind); }

FacadeMaterial HouseGenerator::resolveFacadeMaterial(const BuildingContext& ctx, unsigned seed) {
    // "build with what is around" + "fit the place": the climate of the site matters as much as
    // the biome. A warm, humid, green ("paradise") site gets light timber / painted plaster
    // houses — never massive stone; stone is the material of cold, rocky, alpine sites.
    Rng rng(seed ^ 0x3A7Eu);
    const float roll = rng.nextf();
    const bool paradise = ctx.temperature > 0.6f && ctx.humidity > 0.5f;
    const bool cold = ctx.temperature < 0.35f;
    LocalMaterial m = ctx.localMaterial;
    if (m == LocalMaterial::Auto) {
        if (ctx.density > 0.85f && ctx.wealth > 0.6f) {
            m = LocalMaterial::Concrete; // metropole: concrete/steel/glass, not local stone
        } else if (paradise) {
            m = roll < 0.7f ? LocalMaterial::Wood : LocalMaterial::Auto; // Auto -> painted plaster below
            if (m == LocalMaterial::Auto) return FacadeMaterial::Plaster;
        } else {
            switch (ctx.biome) { // worldgen Biome cast
                case 2: m = LocalMaterial::Adobe; break;                       // desert: earth
                case 5: m = LocalMaterial::Wood; break;                        // jungle: timber
                case 4: m = roll < 0.65f ? LocalMaterial::Wood : LocalMaterial::Auto; break; // forest
                case 6: m = roll < 0.8f ? LocalMaterial::Wood : LocalMaterial::Stone; break; // taiga
                case 7: case 8: case 9: m = LocalMaterial::Stone; break;       // tundra/rock/snow
                case 1:                                                        // shore
                    m = ctx.temperature > 0.5f ? (roll < 0.55f ? LocalMaterial::Wood : LocalMaterial::Auto)
                                               : (roll < 0.6f ? LocalMaterial::Brick : LocalMaterial::Auto);
                    break;
                default: // grassland / unknown: clay country -> brick or plaster, some timber
                    m = roll < 0.45f ? LocalMaterial::Brick : roll < 0.85f ? LocalMaterial::Auto : LocalMaterial::Wood;
                    if (cold && m == LocalMaterial::Auto) m = LocalMaterial::Stone;
                    break;
            }
            if (m == LocalMaterial::Auto) return FacadeMaterial::Plaster;
        }
    }
    switch (m) {
        case LocalMaterial::Wood: return FacadeMaterial::Wood;
        case LocalMaterial::Stone: return FacadeMaterial::Stone;
        case LocalMaterial::Adobe: return FacadeMaterial::Adobe;
        case LocalMaterial::Concrete: return FacadeMaterial::Concrete;
        case LocalMaterial::Brick: return FacadeMaterial::Brick;
        default: return FacadeMaterial::Plaster;
    }
}

RoofMaterial HouseGenerator::resolveRoofMaterial(FacadeMaterial facade, RoofType roof,
                                                 const BuildingContext& ctx, unsigned seed) {
    if (roof == RoofType::Flat) return RoofMaterial::Membrane;
    Rng rng(seed ^ 0x500Fu);
    const float roll = rng.nextf();
    const bool paradise = ctx.temperature > 0.6f && ctx.humidity > 0.5f;
    if (paradise && (facade == FacadeMaterial::Wood || facade == FacadeMaterial::Plaster) && roll < 0.6f)
        return RoofMaterial::Thatch;                       // palm/reed thatch in the tropics
    if (ctx.wealth < 0.25f && roll < 0.35f) return RoofMaterial::Metal; // cheap corrugated sheet
    switch (facade) {
        case FacadeMaterial::Wood: return ctx.temperature < 0.4f && roll < 0.4f ? RoofMaterial::Metal
                                                                                : RoofMaterial::WoodShingles;
        case FacadeMaterial::Stone: return RoofMaterial::Slate;
        case FacadeMaterial::Concrete: return RoofMaterial::Metal;
        case FacadeMaterial::Plaster: return ctx.temperature < 0.4f ? RoofMaterial::Slate : RoofMaterial::ClayTiles;
        case FacadeMaterial::Adobe:
        case FacadeMaterial::Brick:
        default: return RoofMaterial::ClayTiles;
    }
}

const char* eraName(Era e) {
    switch (e) {
        case Era::Medieval: return "medieval";
        case Era::Antique: return "antique";
        case Era::Modern: default: return "modern";
    }
}

bool eraFromName(const char* name, Era& out) {
    if (!name) return false;
    for (Era e : {Era::Modern, Era::Medieval, Era::Antique})
        if (std::strcmp(name, eraName(e)) == 0) { out = e; return true; }
    return false;
}

namespace {
/// @brief Era rule layer on the input params: pre-modern eras have no high-rises and cap
/// the storeys (medieval 3, rich 4; antique 2, rich 3).
HouseGenerator::Params eraAdjusted(const HouseGenerator::Params& in) {
    HouseGenerator::Params p = in;
    if (p.context.era == Era::Modern) return p;
    if (p.style == HouseStyle::Highrise) p.style = HouseStyle::Town;
    const bool rich = p.context.wealth > 0.65f;
    const int cap = p.context.era == Era::Medieval ? (rich ? 4 : 3) : (rich ? 3 : 2);
    p.floors = std::max(1, std::min(p.floors, cap));
    return p;
}

/// @brief Era facade: medieval = timber/stone/plaster (brick only for the rich — brick gothic),
/// antique = whitewashed plaster, stone for the rich, adobe in hot dry land.
FacadeMaterial eraFacade(FacadeMaterial f, const BuildingContext& c, unsigned seed) {
    if (c.era == Era::Modern) return f;
    const bool rich = c.wealth > 0.65f;
    if (c.era == Era::Medieval) {
        if (f == FacadeMaterial::Concrete) return FacadeMaterial::Stone;
        // clay walls outside hot dry land are half-timbered: the clay sits in the frame
        if (f == FacadeMaterial::Adobe && !(c.temperature > 0.7f && c.humidity < 0.45f)) return FacadeMaterial::Plaster;
        if (f == FacadeMaterial::Brick && !rich) return (seed % 4u) ? FacadeMaterial::Plaster : FacadeMaterial::Wood;
        // half-timbered towns: three of four timber houses are framed + plastered (Fachwerk)
        if (f == FacadeMaterial::Wood && (seed % 4u) != 0u) return FacadeMaterial::Plaster;
        return f;
    }
    // adobe only in hot dry land; everywhere else lime-washed plaster (stone for the rich)
    if (f == FacadeMaterial::Adobe && c.temperature > 0.7f && c.humidity < 0.45f) return f;
    return rich ? FacadeMaterial::Stone : FacadeMaterial::Plaster;
}

/// @brief Era roof covering: no metal / membrane before the modern era; antique = clay tiles.
RoofMaterial eraRoof(RoofMaterial r, const BuildingContext& c) {
    if (c.era == Era::Modern) return r;
    if (c.era == Era::Antique) return RoofMaterial::ClayTiles;
    if (r == RoofMaterial::Metal || r == RoofMaterial::Membrane)
        return c.wealth > 0.5f ? RoofMaterial::Slate : RoofMaterial::Thatch;
    return r;
}
} // namespace

HouseGenerator::Params HouseGenerator::randomParams(HouseStyle style, float cellSize, unsigned seed) {
    Rng rng(seed);
    Params p;
    p.style = style;
    p.seed = seed;
    {
        const FacadeMaterial pick[3] = {FacadeMaterial::Brick, FacadeMaterial::Plaster, FacadeMaterial::Wood};
        p.facade = pick[rng.next() % 3u]; // brick / plaster / timber (stone only where the site says so)
    }
    const float foot = cellSize * 0.62f;
    p.width = foot * rng.range(0.75f, 1.0f);
    p.depth = foot * rng.range(0.75f, 1.0f);
    if (style == HouseStyle::Village) {
        p.floors = 1 + static_cast<int>(rng.next() % 2u); // 1-2 storeys
        p.floorHeight = rng.range(2.5f, 2.9f);
    } else if (style == HouseStyle::Highrise) {
        p.floors = 6 + static_cast<int>(rng.next() % 7u); // 6-12 storeys
        p.floorHeight = rng.range(2.6f, 3.0f);
    } else {
        p.floors = 2 + static_cast<int>(rng.next() % 2u); // 2-3 storeys
        p.floorHeight = rng.range(2.7f, 3.0f);
    }
    return p;
}

HouseGenerator::Params HouseGenerator::randomParams(HouseStyle style, float cellSize, unsigned seed,
                                                    const BuildingContext& ctx) {
    Params p = randomParams(style, cellSize, seed);
    p.context = ctx;
    p.facade = resolveFacadeMaterial(ctx, seed); // local resources -> material
    Rng rng(seed ^ 0xC7C0u);
    // density -> storeys: suburb 1-2, town 2-4, city 4-6, center 8+ (highrise style keeps its range)
    if (style != HouseStyle::Highrise) {
        if (ctx.density < 0.35f) p.floors = 1 + static_cast<int>(rng.next() % 2u);
        else if (ctx.density < 0.65f) p.floors = 2 + static_cast<int>(rng.next() % 3u);
        else if (ctx.density < 0.85f) p.floors = 4 + static_cast<int>(rng.next() % 3u);
        else p.floors = 8 + static_cast<int>(rng.next() % 5u);
    } else {
        p.floors = 6 + static_cast<int>(ctx.density * 10.f) + static_cast<int>(rng.next() % 3u);
    }
    if (ctx.density > 0.7f) {
        // block-edge construction: the house fills the lot (shared side walls)
        p.width = cellSize * rng.range(0.80f, 0.92f);
        p.depth = cellSize * rng.range(0.80f, 0.92f);
    }
    return p;
}

namespace {
/// @brief Final surface pass of a house: roof covering from facade + climate, metric UVs on
/// walls (facade tile) and roof (covering tile), and the vertex colors turned into texture
/// tints — paint color on plaster/adobe (neutral textures), a subtle per-house variation on
/// brick/stone/wood/concrete (the texture carries the color).
void finishSurfaces(HouseMesh& hm, FacadeMaterial facade, const Palette& pal, const HouseGenerator::Params& p) {
    hm.spec.roofMaterial =
        eraRoof(HouseGenerator::resolveRoofMaterial(facade, hm.spec.roofType, p.context, p.seed), p.context);
    metricUV(hm.walls, facadeTileMeters(facade));
    metricUV(hm.roof, roofTileMeters(hm.spec.roofMaterial));
    Rng rng(p.seed ^ 0x7177u);
    const float var = 0.9f + 0.16f * rng.nextf();
    if ((facade == FacadeMaterial::Plaster || facade == FacadeMaterial::Adobe) && p.context.era != Era::Modern) {
        // period lime wash: antique = whitewash / pale ochre / terracotta pink (Pompeii),
        // medieval = lime cream / pale yellow ochre; adobe keeps an earthy tone
        static const fuhgl::math::Vec3 antique[4] = {
            {0.93f, 0.91f, 0.86f}, {0.90f, 0.84f, 0.70f}, {0.88f, 0.76f, 0.66f}, {0.95f, 0.93f, 0.89f}};
        static const fuhgl::math::Vec3 medieval[3] = {
            {0.88f, 0.84f, 0.74f}, {0.86f, 0.80f, 0.62f}, {0.84f, 0.82f, 0.78f}};
        const std::uint32_t k = p.seed * 2654435761u;
        fuhgl::math::Vec3 c = p.context.era == Era::Antique ? antique[(k >> 7) % 4u] : medieval[(k >> 7) % 3u];
        if (facade == FacadeMaterial::Adobe) c = c * fuhgl::math::Vec3{0.92f, 0.82f, 0.68f};
        setColor(hm.walls, c * (0.96f + 0.06f * rng.nextf()));
    } else if (facade == FacadeMaterial::Plaster || facade == FacadeMaterial::Adobe) {
        // paint: the palette color, lifted towards white (plaster texture is light neutral)
        setColor(hm.walls, (pal.wall * 0.75f + fuhgl::math::Vec3{0.25f, 0.25f, 0.25f}) * (0.97f + 0.06f * rng.nextf()));
    } else {
        const fuhgl::math::Vec3 warm{1.f, 0.97f + 0.03f * rng.nextf(), 0.93f + 0.05f * rng.nextf()};
        setColor(hm.walls, warm * var);
    }
    setColor(hm.roof, fuhgl::math::Vec3{1.f, 1.f, 1.f} * (0.88f + 0.2f * rng.nextf()));
}
} // namespace

namespace {
/// @brief Medieval half-timbering (Fachwerk) on all four walls: sill + storey beams + top
/// plate, posts about every metre, a breast rail (Brüstungsriegel) and a lintel rail per
/// storey, and K-braces (Streben, "Mann" figure) in the corner panels. Posts, rails and
/// braces stay clear of the real window / door openings of the floorplan (when `plan` is
/// given); without a plan the braces stay in the corner panels only.
void addFachwerk(fuhgl::render::MeshData& md, float w, float d, int floors, float floorH, const Floorplan* plan,
                 const fuhgl::math::Vec3& beam, unsigned seed) {
    const float t = 0.025f; // standoff in front of the plaster
    struct Open { float a, b, y0, y1; };
    for (int wall = 0; wall < 4; ++wall) {
        const int axis = wall < 2 ? 0 : 1;            // 0: front/back (along x), 1: sides (along z)
        const float sign = (wall % 2 == 0) ? 1.f : -1.f;
        const float L = axis == 0 ? w : d;
        const float fixed = sign * ((axis == 0 ? d : w) * 0.5f + t);
        const float rotY = axis == 0 ? 0.f : -fuhgl::math::kPi * 0.5f;
        // openings on this wall (absolute y)
        std::vector<Open> open;
        if (plan) {
            for (const PlanWindow& win : plan->windows)
                if (win.axis == axis && win.fixed * sign > 0.f)
                    open.push_back({win.center - win.width * 0.5f, win.center + win.width * 0.5f,
                                    win.floor0 * floorH + win.sill, win.floor0 * floorH + win.sill + win.height});
            for (const PlanDoor& dr : plan->doors)
                if (dr.exterior && dr.axis == axis && dr.fixed * sign > 0.f)
                    open.push_back({dr.center - dr.width * 0.5f, dr.center + dr.width * 0.5f, dr.floor0 * floorH,
                                    dr.floor0 * floorH + dr.height});
        }
        auto blocked = [&](float a, float b, float y0, float y1) {
            for (const Open& o : open)
                if (a < o.b + 0.06f && b > o.a - 0.06f && y0 < o.y1 && y1 > o.y0) return true;
            return false;
        };
        // wall-local (u along the wall, y) -> world box
        auto beamBox = [&](float u0, float u1, float y0, float y1, float thick) {
            const float um = 0.5f * (u0 + u1), ym = 0.5f * (y0 + y1);
            fuhgl::render::MeshData b = fuhgl::render::shapes::boxData(
                {std::max(0.04f, 0.5f * (u1 - u0)), std::max(0.04f, 0.5f * (y1 - y0)), thick}, beam);
            const fuhgl::math::Mat4 m = axis == 0
                ? fuhgl::math::translate({um, ym, fixed})
                : fuhgl::math::translate({fixed, ym, um}) * fuhgl::math::rotateY(rotY);
            appendTransformed(md, b, m);
        };
        auto brace = [&](float u0, float y0, float u1, float y1) {
            const float len = dmath::hypot(u1 - u0, y1 - y0);
            fuhgl::render::MeshData b = fuhgl::render::shapes::boxData({len * 0.5f, 0.055f, 0.022f}, beam * 0.95f);
            const float a = dmath::atan2(y1 - y0, u1 - u0);
            const float um = 0.5f * (u0 + u1), ym = 0.5f * (y0 + y1);
            const fuhgl::math::Mat4 m = axis == 0
                ? fuhgl::math::translate({um, ym, fixed}) * fuhgl::math::rotateZ(a)
                : fuhgl::math::translate({fixed, ym, um}) * fuhgl::math::rotateY(rotY) * fuhgl::math::rotateZ(a);
            appendTransformed(md, b, m);
        };
        const float h = floors * floorH;
        // horizontal: sill, storey beams, top plate
        for (int f = 0; f <= floors; ++f) beamBox(-L * 0.5f, L * 0.5f, f * floorH - 0.07f + (f == 0 ? 0.1f : 0.f),
                                                  f * floorH + 0.07f + (f == 0 ? 0.1f : 0.f), 0.03f);
        // posts: corners + about every metre (shifted per wall so walls do not look stamped)
        const int n = std::max(2, static_cast<int>(std::round(L / 1.05f)));
        const float jitter = 0.08f * static_cast<float>((seed >> (wall * 3)) % 3u);
        for (int f = 0; f < floors; ++f) {
            const float y0 = f * floorH + 0.07f, y1 = (f + 1) * floorH - 0.07f;
            std::vector<float> posts;
            for (int i = 0; i <= n; ++i) {
                float u = -L * 0.5f + L * static_cast<float>(i) / n;
                if (i > 0 && i < n) u += jitter;
                if (i > 0 && i < n && blocked(u - 0.07f, u + 0.07f, y0, y1)) continue;
                posts.push_back(u);
                beamBox(u - 0.07f, u + 0.07f, y0, y1, 0.028f);
            }
            // breast rail + lintel rail between posts (not across openings)
            for (std::size_t k = 0; k + 1 < posts.size(); ++k) {
                const float a = posts[k] + 0.07f, b = posts[k + 1] - 0.07f;
                const float rb = f * floorH + 0.85f, rl = f * floorH + floorH * 0.78f;
                if (!blocked(a, b, rb - 0.06f, rb + 0.06f)) beamBox(a, b, rb - 0.06f, rb + 0.06f, 0.026f);
                if (!blocked(a, b, rl - 0.06f, rl + 0.06f)) beamBox(a, b, rl - 0.06f, rl + 0.06f, 0.026f);
            }
            // K-braces in both corner panels (from the corner post foot up to the next post)
            if (posts.size() >= 2) {
                const float c0 = posts.front(), c1 = posts[1];
                if (!blocked(c0, c1, y0, y1)) brace(c0 + 0.06f, y0, c1 - 0.06f, y1 - floorH * 0.25f);
                const float e0 = posts.back(), e1 = posts[posts.size() - 2];
                if (!blocked(e1, e0, y0, y1)) brace(e0 - 0.06f, y0, e1 + 0.06f, y1 - floorH * 0.25f);
            }
        }
        (void)h;
    }
}
} // namespace

HouseMesh HouseGenerator::generate(const Params& pIn) const {
    const Params p = eraAdjusted(pIn); // era rule layer (no-op for Era::Modern)
    const bool modern = p.context.era == Era::Modern;
    Rng rng(p.seed);
    HouseMesh hm;
    hm.spec.width = p.width;
    hm.spec.depth = p.depth;
    hm.spec.floors = p.floors;
    hm.spec.context = p.context;
    const float w = p.width, d = p.depth;
    const float wallH = p.floors * p.floorHeight;
    hm.spec.wallHeight = wallH;
    // environment/socio-economy rules: context wins over an explicit facade when it carries
    // a resource/biome hint (localMaterial != Auto or biome >= 0)
    const Derived der = derive(p.context, p.seed);
    FacadeMaterial facade =
        (p.context.localMaterial != LocalMaterial::Auto || p.context.biome >= 0) ? der.facade : p.facade;
    // statics: timber cladding / earth plaster only up to 3 storeys — taller buildings are
    // masonry or concrete (no wooden 12-storey towers)
    if (p.floors >= 4 && (facade == FacadeMaterial::Wood || facade == FacadeMaterial::Adobe))
        facade = p.style == HouseStyle::Highrise || p.context.wealth > 0.6f ? FacadeMaterial::Concrete
                                                                            : FacadeMaterial::Plaster;
    facade = eraFacade(facade, p.context, p.seed);
    hm.spec.facade = facade;
    hm.spec.windowScale = der.windowScale;
    hm.spec.roofOverhang = der.overhang;
    const Palette pal0 = pickPalette(p.style, rng);
    Palette pal = pal0;
    applyMaterialPalette(pal, facade, p.context);
    const float irr = p.wallIrregularity * der.irregularMul;
    // real rooms for every style (Village, Town, Highrise), down to a single 1.9 m room: 2D floorplan -> wall shell with true
    // openings + interior mesh; only footprints below 1.9 m (no walkable room) fall back to a
    // closed box with facade windows
    const bool interior = p.interior && p.width >= 1.9f && p.depth >= 1.9f;
    hm.spec.hasInterior = interior;
    hm.spec.wallThickness = p.wallThickness;
    const float t = p.wallThickness;

    if (!interior) {
        // --- walls: chamfered edges (bevel) + low-freq vertex warp (bowed walls) + slight
        //     per-vertex jitter = bump-like relief on the facade ---
        hm.walls = p.bevelEdges
                       ? bevelBox({w * 0.5f, wallH * 0.5f, d * 0.5f}, 0.035f, pal.wall)
                       : fuhgl::render::shapes::boxData({w * 0.5f, wallH * 0.5f, d * 0.5f}, pal.wall);
        shiftY(hm.walls, wallH * 0.5f);
        hm.spec.beveled = p.bevelEdges;
        if (p.warpAmount > 0.f) {
            Noise warpN(p.seed ^ 0xA17u);
            warpMesh(hm.walls, warpN, p.warpAmount, p.seed, true); // horizontalOnly: floor stays flat
            hm.spec.warped = true;
        }
        if (irr > 0.f) {
            hm.spec.wallIrregular = true;
            for (std::size_t i = 0; i < hm.walls.vertexCount(); ++i) {
                float* v = &hm.walls.vertices[i * 11];
                v[0] += (rng.nextf() - 0.5f) * 2.f * irr;
                v[2] += (rng.nextf() - 0.5f) * 2.f * irr;
            }
        }
    } else if (irr > 0.f) {
        // the shell must stay watertight -> the jitter goes to the interior mesh (applied below)
        hm.spec.wallIrregular = true;
    }
    // facade material detail lives in the texture set now (metric UVs + POM): no relief
    // boxes stuck onto the wall (they made stone houses look clunky)
    // massive protruding plinth (Sockel) around the whole base in the local soil/stone color —
    // carries the walls and levels small terrain unevenness
    {
        const fuhgl::math::Vec3 plinthCol =
            p.context.soilColor * 0.8f + fuhgl::math::Vec3{0.07f, 0.065f, 0.06f};
        appendBox(hm.details, {w * 0.5f + 0.035f, 0.19f, d * 0.5f + 0.035f}, {0.f, 0.19f, 0.f},
                  plinthCol);
        hm.spec.hasPlinth = true;
        // corner pilasters (Lisenen) on richer houses / stone facades
        if (p.context.wealth > 0.4f || facade == FacadeMaterial::Stone)
            for (int sx = -1; sx <= 1; sx += 2)
                for (int sz = -1; sz <= 1; sz += 2)
                    appendBox(hm.details, {0.06f, wallH * 0.5f, 0.06f},
                              {sx * (w * 0.5f + 0.02f), wallH * 0.5f, sz * (d * 0.5f + 0.02f)},
                              plinthCol * 1.15f + fuhgl::math::Vec3{0.04f, 0.04f, 0.04f});
    }

    // --- door (front = +z) with load-bearing lintel (Sturz) above it; with interiors the door
    //     is a real opening in the shell (frame + hinged leaf are emitted with the plan below) ---
    if (!interior) {
        appendBox(hm.details, {0.45f, 0.95f, 0.04f}, {0.f, 0.95f, d * 0.5f + 0.03f}, pal.door);
        const fuhgl::math::Vec3 lintelCol =
            facade == FacadeMaterial::Wood ? pal.beam : fuhgl::math::Vec3{0.62f, 0.60f, 0.57f};
        appendBox(hm.details, {0.56f, 0.09f, 0.05f}, {0.f, 1.94f, d * 0.5f + 0.035f}, lintelCol);
        hm.spec.hasLintels = true;
    }

    // the real-rooms pipeline (every style: Village, Town and Highrise): 2D BSP floorplan ->
    // wall shell with true openings -> FuhGLCore CSG slabs (stair hole), frames, door leaves,
    // furniture
    auto emitInterior = [&](bool shuttersArg, float wsArg, bool balconyArg, float bxArg) {
            // --- interior pipeline (steps 1-5): 2D floorplan -> shell with real openings -> props ---
            PlanBuild pb =
                buildPlan(w, d, t, p.floorHeight, p.floors, der.shopFront && modern, balconyArg, bxArg, wsArg, rng);
            hm.spec.roomCount = static_cast<int>(pb.plan.rooms.size());
            hm.spec.doorCount = static_cast<int>(pb.plan.doors.size());
            hm.spec.windowCount = static_cast<int>(pb.plan.windows.size());
            const fuhgl::math::Vec3 colIn{0.93f, 0.90f, 0.84f}; // interior plaster
            const fuhgl::math::Vec3 colReveal = pal.wall * 0.72f;
            const float ix0 = -w * 0.5f + t, ix1 = w * 0.5f - t;
            const float iz0 = -d * 0.5f + t, iz1 = d * 0.5f - t;
            for (int f = 0; f < p.floors; ++f)
                for (const FpWall& wl : pb.walls)
                    emitWallShell(hm.walls, hm.interior, wl, t, f * p.floorHeight, (f + 1) * p.floorHeight,
                                  f, ix0, ix1, iz0, iz1, pal.wall, colIn, colReveal);
            if (irr > 0.f) // jitter goes to the interior mesh — the shell stays watertight
                for (std::size_t i = 0; i < hm.interior.vertexCount(); ++i) {
                    float* v = &hm.interior.vertices[i * 11];
                    v[0] += (rng.nextf() - 0.5f) * 2.f * irr;
                    v[2] += (rng.nextf() - 0.5f) * 2.f * irr;
                }
            // floor slabs with the stairwell hole + ceiling (FuhGLCore CSG difference)
            emitSlabs(hm.interior, pb, w, d, t, p.floorHeight, p.floors, wallH,
                      {0.62f, 0.62f, 0.64f}, {0.55f, 0.42f, 0.30f});
            if (pb.plan.stairRoom >= 0) {
                const PlanRoom& sr = pb.plan.rooms[pb.plan.stairRoom];
                for (int f = 0; f < p.floors; ++f)
                    emitStairs(hm.interior, sr, f * p.floorHeight, p.floorHeight, {0.60f, 0.60f, 0.62f});
            }
            // props in the openings: CSG frames + hinged door leaves + glass panes
            const fuhgl::math::Vec3 frameCol =
                facade == FacadeMaterial::Wood ? pal.beam : fuhgl::math::Vec3{0.88f, 0.87f, 0.84f};
            const fuhgl::math::Vec3 shutterCol = pal.beam * 1.15f + fuhgl::math::Vec3{0.1f, 0.12f, 0.1f};
            if (p.fitDoors) {
                for (const PlanDoor& dr : pb.plan.doors)
                    emitDoorProps(hm.details, hm.doors, dr, t, p.floorHeight, frameCol, pal.door, rng);
            } else { // bare openings: burn the leaf-angle draws so furniture and the rest stay identical
                for (const PlanDoor& dr : pb.plan.doors)
                    for (int f = dr.floor0; f <= dr.floor1; ++f) { (void)rng.nextf(); (void)rng.range(0.06f, 0.55f); }
            }
            if (p.fitWindows)
              for (const PlanWindow& win : pb.plan.windows)
                emitWindowProps(hm.details, hm.glass, win, t, p.floorHeight, shuttersArg, wsArg, frameCol,
                                pal.wall * 0.9f, shutterCol, pal.window);
            hm.spec.hasLintels = true; // the wall lintel segments above every opening
            // furniture: CSG sub-meshes instanced at wall anchors per room
            const FurnSet fs = makeFurniture();
            // (highrise: lobby + first floor only — the upper storeys are seen through glass from
            // afar, furnishing 16 floors would multiply the mesh for nothing)
            const int furnFloors = p.style == HouseStyle::Highrise ? std::min(2, p.floors) : p.floors;
            for (int f = 0; f < furnFloors; ++f)
                for (int ri = 0; ri < static_cast<int>(pb.plan.rooms.size()); ++ri)
                    if (pb.plan.rooms[ri].type != RoomType::Stairwell)
                        furnishRoom(hm.interior, pb.plan, ri, f, f * p.floorHeight, fs, rng, hm.spec.furniture, p.furnish);
            hm.floorplan = pb.plan; // after furnishing: the plan carries the furniture slots
    };

    if (p.style == HouseStyle::Highrise) {
        // real storeys: floorplan + openings + slabs on every floor (the facade rhythm comes
        // from the plan's windows); setback + flat roof below
        if (interior) emitInterior(false, std::max(1.f, der.windowScale), false, 0.f);
        // legacy window grid only for houses too small for a floorplan
        const int cols = std::max(2, static_cast<int>(w / 1.1f));
        const int rows = interior ? 0 : std::max(2, p.floors);
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c) {
                const float x = (static_cast<float>(c) - (cols - 1) * 0.5f) * (w / cols) * 0.8f;
                const float y = 1.4f + static_cast<float>(r) * p.floorHeight * 0.72f;
                appendBox(hm.details, {0.42f, 0.62f, 0.03f}, {x, y, d * 0.5f + 0.02f}, pal.window);
                appendBox(hm.details, {0.42f, 0.62f, 0.03f}, {x, y, -d * 0.5f - 0.02f}, pal.window);
                // glass panes in their own mesh -> the app attaches a reflective material
                appendBox(hm.glass, {0.36f, 0.56f, 0.015f}, {x, y, d * 0.5f + 0.035f}, pal.window);
                appendBox(hm.glass, {0.36f, 0.56f, 0.015f}, {x, y, -d * 0.5f - 0.035f}, pal.window);
            }
        float top = wallH;
        if (rng.nextf() < 0.5f) { // setback: smaller upper box
            const float uh = wallH * rng.range(0.2f, 0.35f);
            fuhgl::render::MeshData upper =
                fuhgl::render::shapes::boxData({w * 0.3f, uh * 0.5f, d * 0.3f}, pal.wall);
            shiftY(upper, wallH + uh * 0.5f);
            appendTransformed(hm.walls, upper, fuhgl::math::translate({0.f, 0.f, 0.f}));
            top += uh;
        }
        hm.roof = flatRoof(w, d, 0.25f, pal.roof);
        shiftY(hm.roof, top);
        hm.spec.roofType = RoofType::Flat;
        if (rng.nextf() < 0.5f) { // rooftop box (elevator shaft)
            appendBox(hm.details, {0.5f, 0.7f, 0.5f}, {w * 0.25f, top + 0.7f, -d * 0.2f}, pal.wall);
        }
        finishSurfaces(hm, facade, pal, p);
        return hm;
    }

    const bool shutters =
        p.style != HouseStyle::Highrise && (der.forceShutters || rng.nextf() < 0.5f);
    hm.spec.hasShutters = shutters;
    const float ws = der.windowScale;
    // balcony decision is hoisted: with interiors the balcony door is a real opening in the plan
    bool balcony = false;
    float bx = 0.f, by = p.floorHeight * 1.05f;
    if (p.floors >= 2 && p.style != HouseStyle::Highrise) {
        balcony = rng.nextf() < 0.4f;
        bx = rng.range(-w * 0.15f, w * 0.15f);
    }

    if (interior) {
        emitInterior(shutters, ws, balcony, bx);
    } else {
        // --- windows per floor, front + back: frame in details, glass pane in hm.glass,
        //     optional shutters (Fensterläden) flanking each window. Window size follows the
        //     climate (small when hot, large when cold); the ground floor of a shop-front house
        //     gets display windows instead (added below). ---
        const fuhgl::math::Vec3 lintelCol =
            facade == FacadeMaterial::Wood ? pal.beam : fuhgl::math::Vec3{0.62f, 0.60f, 0.57f};
        const fuhgl::math::Vec3 revealCol = pal.wall * 0.72f;
        for (int f = 0; f < p.floors; ++f) {
            if (der.shopFront && f == 0) continue; // ground floor = shop front
            const float y = p.floorHeight * (0.45f + f * 1.0f);
            if (y > wallH - 0.7f) break;
            for (int s = -1; s <= 1; s += 2) {
                const float wx = s * w * 0.24f;
                // recessed reveal (Laibung) on the front: frame rim around the opening -> real depth
                for (int side = -1; side <= 1; side += 2) {
                    appendBox(hm.details, {0.035f, 0.42f * ws + 0.07f, 0.025f},
                              {wx + side * (0.15f * ws + 0.035f), y, d * 0.5f + 0.012f}, revealCol);
                    appendBox(hm.details, {0.30f * ws + 0.07f, 0.035f, 0.025f},
                              {wx, y + (0.21f * ws + 0.035f), d * 0.5f + 0.012f}, revealCol);
                }
                appendBox(hm.details, {0.30f * ws + 0.07f, 0.035f, 0.025f},
                          {wx, y - (0.21f * ws + 0.035f), d * 0.5f + 0.012f}, revealCol);
                appendBox(hm.details, {0.30f * ws, 0.42f * ws, 0.03f}, {wx, y, d * 0.5f + 0.02f}, pal.window);
                appendBox(hm.details, {0.30f * ws, 0.42f * ws, 0.03f}, {wx, y, -d * 0.5f - 0.02f}, pal.window);
                appendBox(hm.glass, {0.25f * ws, 0.36f * ws, 0.015f}, {wx, y, d * 0.5f + 0.045f}, pal.window);
                appendBox(hm.glass, {0.25f * ws, 0.36f * ws, 0.015f}, {wx, y, -d * 0.5f - 0.045f}, pal.window);
                // lintel (Sturz) above each window (front)
                appendBox(hm.details, {0.30f * ws + 0.1f, 0.08f, 0.04f},
                          {wx, y + 0.21f * ws + 0.08f, d * 0.5f + 0.03f}, lintelCol);
                hm.spec.hasLintels = true;
                if (shutters) {
                    const fuhgl::math::Vec3 shutterCol = pal.beam * 1.15f + fuhgl::math::Vec3{0.1f, 0.12f, 0.1f};
                    for (int side = -1; side <= 1; side += 2) {
                        // micro-jitter: each shutter hangs at a slightly different angle/offset
                        for (int fz = -1; fz <= 1; fz += 2) {
                            fuhgl::render::MeshData sh =
                                fuhgl::render::shapes::boxData({0.09f * ws, 0.21f * ws, 0.02f}, shutterCol);
                            const float jr = (rng.nextf() - 0.5f) * 0.14f;  // ~±4°
                            const float jo = (rng.nextf() - 0.5f) * 0.025f;
                            appendTransformed(hm.details, sh,
                                fuhgl::math::translate({wx + side * 0.42f * ws, y,
                                                        fz * (d * 0.5f + 0.03f) + jo}) *
                                fuhgl::math::rotateY(jr * fz));
                        }
                    }
                }
            }
        }
    }

    // --- shop front (high density): ground floor = Ladenlokal; with interiors the big display
    //     windows are real openings from the plan, without interiors they are facade boxes ---
    if (der.shopFront && modern && p.style != HouseStyle::Highrise) {
        hm.spec.hasShopFront = true;
        if (!interior) {
            const float y = p.floorHeight * 0.5f;
            for (int s = -1; s <= 1; s += 2) {
                const float wx = s * w * 0.27f;
                appendBox(hm.details, {0.55f, 0.75f, 0.03f}, {wx, y, d * 0.5f + 0.02f}, pal.window);
                appendBox(hm.glass, {0.50f, 0.70f, 0.015f}, {wx, y, d * 0.5f + 0.045f}, pal.window);
            }
        }
        // sign band above the shop front (the front door stays between the display windows)
        appendBox(hm.details, {w * 0.5f + 0.02f, 0.14f, 0.03f},
                  {0.f, p.floorHeight + 0.12f, d * 0.5f + 0.03f}, {0.65f, 0.18f, 0.14f});
    }

    // --- roof: arid climate -> flat roof with parapet (rooftop terrace); much rain/snow ->
    //     only steep gable/hipped (sheds water); otherwise gable / lean-to / hipped ---
    const float roofRoll = rng.nextf();
    // tropical thatch wants a steep pitch + deep eaves (sun + monsoon rain)
    const bool paradise = p.context.temperature > 0.6f && p.context.humidity > 0.5f;
    float roofH = std::max(1.1f, wallH * (p.style == HouseStyle::Village ? 0.5f : 0.38f)) *
                  der.roofPitchMul * (paradise ? 1.25f : 1.f);
    // antique: low-pitch clay-tile roofs (~20 deg, Roman tegula/imbrex), mostly hipped
    const bool antique = p.context.era == Era::Antique;
    if (antique) roofH = std::max(0.7f, std::min(roofH, d * 0.5f * 0.36f + 0.2f));
    const float oh = std::max(der.overhang, paradise ? 0.55f : (facade == FacadeMaterial::Wood ? 0.35f : 0.22f));
    hm.spec.roofOverhang = oh;
    // eave fascia / verge boards / soffit: dark timber on wood houses, painted boards otherwise
    const fuhgl::math::Vec3 trimCol = facade == FacadeMaterial::Wood || paradise
                                          ? pal.beam * 1.2f
                                          : fuhgl::math::Vec3{0.86f, 0.84f, 0.79f};
    hm.spec.roofHeight = roofH;
    if (der.forceFlat) {
        hm.roof = flatRoof(w, d, 0.25f, pal.roof, oh);
        hm.spec.roofType = RoofType::Flat;
        shiftY(hm.roof, wallH);
        // parapet (Brüstung) around the flat roof edge
        hm.spec.hasParapet = true;
        const fuhgl::math::Vec3 pc = pal.wall * 0.9f;
        const float hw = w * 0.5f + oh, hd = d * 0.5f + oh, ph = 0.45f;
        appendBox(hm.roof, {hw, ph * 0.5f, 0.05f}, {0.f, wallH + ph * 0.5f, hd - 0.05f}, pc);
        appendBox(hm.roof, {hw, ph * 0.5f, 0.05f}, {0.f, wallH + ph * 0.5f, -hd + 0.05f}, pc);
        appendBox(hm.roof, {0.05f, ph * 0.5f, hd}, {hw - 0.05f, wallH + ph * 0.5f, 0.f}, pc);
        appendBox(hm.roof, {0.05f, ph * 0.5f, hd}, {-hw + 0.05f, wallH + ph * 0.5f, 0.f}, pc);
    } else if (!antique && (roofRoll < 0.45f || (der.roofPitchMul > 1.2f && roofRoll < 0.75f))) {
        fuhgl::render::MeshData trim, ends;
        hm.roof = gableRoof(w, d, roofH, pal.roof, oh, &trim, &ends, trimCol, pal.wall);
        hm.spec.roofType = RoofType::Gable;
        shiftY(hm.roof, wallH);
        shiftY(trim, wallH);
        shiftY(ends, wallH);
        appendTransformed(hm.details, trim, fuhgl::math::translate({0.f, 0.f, 0.f}));
        appendTransformed(hm.walls, ends, fuhgl::math::translate({0.f, 0.f, 0.f}));
    } else if (!antique && roofRoll < 0.7f && der.roofPitchMul <= 1.2f) {
        fuhgl::render::MeshData trim, ends;
        hm.roof = shedRoof(w, d, roofH, pal.roof, oh, &trim, &ends, trimCol, pal.wall);
        hm.spec.roofType = RoofType::Shed;
        shiftY(hm.roof, wallH);
        shiftY(trim, wallH);
        shiftY(ends, wallH);
        appendTransformed(hm.details, trim, fuhgl::math::translate({0.f, 0.f, 0.f}));
        appendTransformed(hm.walls, ends, fuhgl::math::translate({0.f, 0.f, 0.f}));
    } else if (!antique && roofRoll < 0.84f && der.roofPitchMul <= 1.2f && p.style == HouseStyle::Town &&
               p.context.wealth >= 0.3f) {
        fuhgl::render::MeshData trim, ends;
        hm.roof = gambrelRoof(w, d, roofH * 1.2f, pal.roof, oh, &trim, &ends, trimCol, pal.wall);
        hm.spec.roofType = RoofType::Gambrel;
        hm.spec.roofHeight = roofH * 1.2f;
        shiftY(hm.roof, wallH);
        shiftY(trim, wallH);
        shiftY(ends, wallH);
        appendTransformed(hm.details, trim, fuhgl::math::translate({0.f, 0.f, 0.f}));
        appendTransformed(hm.walls, ends, fuhgl::math::translate({0.f, 0.f, 0.f}));
    } else {
        fuhgl::render::MeshData trim;
        hm.roof = hippedRoof(w, d, roofH, pal.roof, oh, &trim, trimCol);
        hm.spec.roofType = RoofType::Hipped;
        shiftY(hm.roof, wallH);
        shiftY(trim, wallH);
        appendTransformed(hm.details, trim, fuhgl::math::translate({0.f, 0.f, 0.f}));
    }
    // controlled imperfection on the roof: sagging ridge (gravity) + uneven slopes
    if (hm.spec.roofType != RoofType::Flat && p.warpAmount > 0.f) {
        sagRoof(hm.roof, w * 0.5f + oh, p.warpAmount * 1.8f);
        Noise warpN(p.seed ^ 0xA18u);
        warpMesh(hm.roof, warpN, p.warpAmount * 0.6f, p.seed + 7u, false);
        hm.spec.warped = true;
    }
    // roof penetrations per "structural rules": solar panels + flush roof windows on the slopes
    if ((hm.spec.roofType == RoofType::Gable || hm.spec.roofType == RoofType::Hipped)) {
        const float hd = d * 0.5f + oh;
        const float slope = dmath::atan2(roofH, hd);
        if (rng.nextf() < 0.15f + 0.4f * p.clutter && modern) { // solar panels (dark blue, tilted on the slope)
            hm.spec.hasSolar = true;
            for (int k = 0; k < 2; ++k) {
                const float f = 0.35f + 0.25f * k; // fraction ridge->eave
                fuhgl::render::MeshData panel =
                    fuhgl::render::shapes::boxData({0.55f, 0.02f, 0.4f}, {0.07f, 0.11f, 0.24f});
                appendTransformed(hm.roof, panel,
                    fuhgl::math::translate({(k - 0.5f) * 1.25f, wallH + roofH * f, hd * (1.f - f)}) *
                    fuhgl::math::rotateX(slope));
            }
        }
        if (rng.nextf() < 0.35f && modern) { // flush roof window (Dachfenster) in the front slope
            hm.spec.hasRoofWindow = true;
            fuhgl::render::MeshData rw =
                fuhgl::render::shapes::boxData({0.16f, 0.015f, 0.24f}, pal.window);
            appendTransformed(hm.glass, rw,
                fuhgl::math::translate({w * 0.18f, wallH + roofH * 0.55f, hd * 0.45f}) *
                fuhgl::math::rotateX(slope));
        }
    }

    // --- Dachrinne: gutter along the eaves + one downpipe at the front-right corner
    //     (forced in wet climates) ---
    if ((der.forceGutter || (!der.forceFlat && rng.nextf() < 0.85f)) && modern) {
        hm.spec.hasGutter = true;
        const fuhgl::math::Vec3 metal{0.55f, 0.57f, 0.60f};
        const float eaveZ = d * 0.5f + oh;
        if (hm.spec.roofType == RoofType::Shed) {
            appendBox(hm.details, {w * 0.5f + oh + 0.04f, 0.06f, 0.07f}, {0.f, wallH + 0.02f, eaveZ}, metal);
        } else if (hm.spec.roofType != RoofType::Flat) {
            appendBox(hm.details, {w * 0.5f + oh + 0.04f, 0.06f, 0.07f}, {0.f, wallH - 0.04f, eaveZ}, metal);
            appendBox(hm.details, {w * 0.5f + oh + 0.04f, 0.06f, 0.07f}, {0.f, wallH - 0.04f, -eaveZ}, metal);
        }
        if (hm.spec.roofType != RoofType::Flat)
            appendBox(hm.details, {0.06f, wallH * 0.5f, 0.06f}, {w * 0.5f + oh - 0.02f, wallH * 0.5f, eaveZ}, metal);
    }

    // --- Garage: side box with its own lean-to roof and a roller door ---
    if (p.style != HouseStyle::Highrise && rng.nextf() < 0.35f && modern) {
        hm.spec.hasGarage = true;
        // hollow and walkable: back wall, outer wall and a lintel over the open front (+z, the street side);
        // the roller door is rolled up under the lintel
        const float gw2 = std::min(3.4f, w * 0.6f), gd = d * 0.9f, gh = 2.5f, tw = 0.15f;
        const float gx = w * 0.5f + gw2 * 0.5f - 0.05f;
        appendBox(hm.walls, {gw2 * 0.5f, gh * 0.5f, tw * 0.5f}, {gx, gh * 0.5f, -gd * 0.5f + tw * 0.5f}, pal.wall);
        appendBox(hm.walls, {tw * 0.5f, gh * 0.5f, gd * 0.5f}, {gx + gw2 * 0.5f - tw * 0.5f, gh * 0.5f, 0.f}, pal.wall);
        appendBox(hm.walls, {gw2 * 0.5f, (gh - 2.2f) * 0.5f, tw * 0.5f},
                  {gx, 2.2f + (gh - 2.2f) * 0.5f, gd * 0.5f - tw * 0.5f}, pal.wall);
        if (interior) appendBox(hm.interior, {gw2 * 0.5f - 0.05f, 0.02f, gd * 0.5f - 0.05f}, {gx, 0.02f, 0.f}, {0.55f, 0.55f, 0.56f});
        appendBox(hm.details, {gw2 * 0.45f, 0.1f, 0.1f}, {gx, 2.08f, gd * 0.5f - tw - 0.06f}, pal.door); // rolled-up door
        fuhgl::render::MeshData gr = shedRoof(gw2, gd, 0.7f, pal.roof);
        shiftY(gr, gh);
        appendTransformed(hm.roof, gr, fuhgl::math::translate({gx, 0.f, 0.f}));
        for (int l = 0; l < 3; ++l) // door guide rails on the lintel face
            appendBox(hm.details, {0.03f, 0.05f, 0.03f}, {gx - gw2 * 0.4f + l * gw2 * 0.4f, 2.25f, gd * 0.5f + 0.02f}, pal.beam);
    }

    // --- balcony with balcony door on an upper floor (front = +z) ---
    if (balcony) { // decision hoisted above (with interiors the door is a real plan opening)
        hm.spec.hasBalcony = true;
        const float bw2 = std::min(1.7f, w * 0.4f), bd2 = 0.85f;
        appendBox(hm.details, {bw2 * 0.5f, 0.05f, bd2 * 0.5f}, {bx, by, d * 0.5f + bd2 * 0.5f},
                  pal.wall * 0.9f); // slab
        // railing: bars + top rail on the three open sides
        const fuhgl::math::Vec3 railCol = pal.beam;
        for (int i = 0; i <= 4; ++i) {
            const float rx = bx - bw2 * 0.5f + (bw2 * i / 4.f);
            appendBox(hm.details, {0.015f, 0.45f, 0.015f}, {rx, by + 0.5f, d * 0.5f + bd2}, railCol);
        }
        appendBox(hm.details, {bw2 * 0.5f, 0.03f, 0.02f}, {bx, by + 0.95f, d * 0.5f + bd2}, railCol);
        for (int i = 0; i <= 2; ++i) {
            const float rz = d * 0.5f + bd2 * i / 2.f;
            appendBox(hm.details, {0.015f, 0.45f, 0.015f}, {bx - bw2 * 0.5f, by + 0.5f, rz}, railCol);
            appendBox(hm.details, {0.015f, 0.45f, 0.015f}, {bx + bw2 * 0.5f, by + 0.5f, rz}, railCol);
        }
        appendBox(hm.details, {0.02f, 0.03f, bd2 * 0.5f}, {bx - bw2 * 0.5f, by + 0.95f, d * 0.5f + bd2 * 0.5f}, railCol);
        appendBox(hm.details, {0.02f, 0.03f, bd2 * 0.5f}, {bx + bw2 * 0.5f, by + 0.95f, d * 0.5f + bd2 * 0.5f}, railCol);
        // balcony door (taller than a window) + its glass; with interiors the opening + leaf
        // already exist from the plan, only the facade boxes are skipped
        if (!interior) {
            appendBox(hm.details, {0.22f, 0.52f, 0.03f}, {bx, by + 0.42f, d * 0.5f + 0.02f}, pal.door);
            appendBox(hm.glass, {0.18f, 0.46f, 0.015f}, {bx, by + 0.46f, d * 0.5f + 0.045f}, pal.window);
        }
    }

    // --- features ---
    if (!interior && p.style == HouseStyle::Village && rng.nextf() < 0.45f) { // Erker skipped with interiors (the shell has real openings)
        // Erker (bay window) with its own little gable roof
        hm.spec.hasBay = true;
        const float bw = w * 0.36f, bd = 0.55f, bh = wallH * 0.62f;
        appendBox(hm.details, {bw * 0.5f, bh * 0.5f, bd * 0.5f}, {0.f, 0.3f + bh * 0.5f, d * 0.5f + bd * 0.5f}, pal.wall);
        appendBox(hm.details, {0.22f, 0.3f, 0.03f}, {-bw * 0.22f, 0.3f + bh * 0.55f, d * 0.5f + bd + 0.02f}, pal.window);
        appendBox(hm.details, {0.22f, 0.3f, 0.03f}, {bw * 0.22f, 0.3f + bh * 0.55f, d * 0.5f + bd + 0.02f}, pal.window);
        fuhgl::render::MeshData bayRoof = gableRoof(bw, bd, bh * 0.45f, pal.roof);
        shiftY(bayRoof, 0.3f + bh);
        appendTransformed(hm.roof, bayRoof, fuhgl::math::translate({0.f, 0.f, d * 0.5f + bd * 0.5f}));
    }
    if (rng.nextf() < 0.3f && hm.spec.roofType != RoofType::Shed && hm.spec.roofType != RoofType::Gambrel) {
        // Dachgaube (dormer) on the front slope
        hm.spec.hasDormers = true;
        const float dw = 0.8f, dh = 1.0f, dd = 0.5f;
        const float dx = rng.range(-w * 0.2f, w * 0.2f);
        const float dz = d * 0.5f * 0.55f, dy = wallH + roofH * 0.45f;
        appendBox(hm.details, {dw * 0.5f, dh * 0.5f, dd * 0.5f}, {dx, dy, dz + dd * 0.5f}, pal.wall);
        appendBox(hm.details, {0.3f, 0.4f, 0.03f}, {dx, dy, dz + dd + 0.02f}, pal.window);
        fuhgl::render::MeshData dr = gableRoof(dw, dd, 0.55f, pal.roof);
        shiftY(dr, dy + dh);
        appendTransformed(hm.roof, dr, fuhgl::math::translate({dx, 0.f, dz + dd * 0.5f}));
    }
    if (p.style != HouseStyle::Highrise && rng.nextf() < 0.35f) {
        // Anbau (side annex) with a lean-to roof
        hm.spec.hasAnnex = true;
        // an open-fronted shed you can walk into: back wall, outer wall, lintel over the front opening (+z)
        const float aw = w * 0.45f, ad = d * 0.7f, ah = std::max(2.4f, wallH * 0.65f), tw = 0.15f;
        const float ax = w * 0.5f + aw * 0.5f - 0.05f;
        appendBox(hm.walls, {aw * 0.5f, ah * 0.5f, tw * 0.5f}, {ax, ah * 0.5f, -ad * 0.5f + tw * 0.5f}, pal.wall);
        appendBox(hm.walls, {tw * 0.5f, ah * 0.5f, ad * 0.5f}, {ax + aw * 0.5f - tw * 0.5f, ah * 0.5f, 0.f}, pal.wall);
        appendBox(hm.walls, {aw * 0.5f, (ah - 2.0f) * 0.5f, tw * 0.5f},
                  {ax, 2.0f + (ah - 2.0f) * 0.5f, ad * 0.5f - tw * 0.5f}, pal.wall);
        if (interior) appendBox(hm.interior, {aw * 0.5f - 0.05f, 0.02f, ad * 0.5f - 0.05f}, {ax, 0.02f, 0.f}, {0.5f, 0.45f, 0.4f});
        fuhgl::render::MeshData ar = shedRoof(aw, ad, ah * 0.3f, pal.roof);
        shiftY(ar, ah);
        appendTransformed(hm.roof, ar, fuhgl::math::translate({ax, 0.f, 0.f}));
    }
    if (rng.nextf() < 0.4f) {
        // Vordach: porch canopy over the door (front-door position from the plan when interior)
        hm.spec.hasPorch = true;
        const float px = interior && !hm.floorplan.doors.empty() ? hm.floorplan.doors[0].center : 0.f;
        appendBox(hm.roof, {0.9f, 0.05f, 0.55f}, {px, 2.35f, d * 0.5f + 0.55f}, pal.roof);
    }
    // --- additive building history: a later phase docks volumes onto the core ---
    if (p.floors >= 2 && p.style != HouseStyle::Highrise && rng.nextf() < 0.3f) {
        // overhanging upper floor (Fachwerk-Obergeschoss) carried by diagonal struts (Konsolen)
        hm.spec.hasOverhang = true;
        const float ow = w * 0.6f, oy0 = p.floorHeight, oh2 = wallH - oy0, pz = 0.22f;
        fuhgl::render::MeshData up =
            fuhgl::render::shapes::boxData({ow * 0.5f, oh2 * 0.5f, d * 0.5f + pz}, pal.wall * 0.96f);
        shiftY(up, oy0 + oh2 * 0.5f);
        appendTransformed(hm.walls, up, fuhgl::math::translate({0.f, 0.f, pz * 0.5f}));
        for (int k = -1; k <= 1; ++k) {
            fuhgl::render::MeshData strut =
                fuhgl::render::shapes::boxData({0.05f, 0.36f, 0.05f}, pal.beam);
            appendTransformed(hm.details, strut,
                fuhgl::math::translate({k * ow * 0.32f, oy0 + 0.18f, d * 0.5f + pz * 0.5f + 0.2f}) *
                fuhgl::math::rotateX(0.75f));
        }
        // window in the overhang (slightly different material = later construction phase)
        appendBox(hm.details, {0.30f, 0.40f, 0.03f}, {-ow * 0.18f, oy0 + oh2 * 0.5f,
                  d * 0.5f + pz + 0.02f}, pal.window);
        appendBox(hm.glass, {0.25f, 0.34f, 0.015f}, {-ow * 0.18f, oy0 + oh2 * 0.5f,
                  d * 0.5f + pz + 0.045f}, pal.window);
    }
    if (p.style != HouseStyle::Highrise && rng.nextf() < 0.18f) {
        // stair tower (Treppenturm) at the back corner with a cone roof (CSG cone)
        const float tx = -w * 0.5f - 0.25f, tz = -d * 0.5f - 0.25f, th = wallH + 0.7f;
        fuhgl::render::MeshData tower =
            fuhgl::render::shapes::boxData({0.45f, th * 0.5f, 0.45f}, pal.wall);
        shiftY(tower, th * 0.5f);
        appendTransformed(hm.walls, tower, fuhgl::math::translate({tx, 0.f, tz}));
        appendSolid(hm.roof, fuhgl::render::makeCone(0.62f, 0.9f), 10, pal.roof,
                    fuhgl::math::translate({tx, th + 0.45f, tz}));
    }
    if (der.forceChimney || rng.nextf() < 0.6f) {
        hm.spec.hasChimney = true;
        // slightly tilted chimney (micro-jitter, ~±2°)
        fuhgl::render::MeshData ch =
            fuhgl::render::shapes::boxData({0.16f, (roofH * 0.7f + 0.4f) * 0.5f, 0.16f},
                                           {0.55f, 0.53f, 0.50f});
        const float tilt = (rng.nextf() - 0.5f) * 0.07f;
        appendTransformed(hm.details, ch,
            fuhgl::math::translate({w * 0.28f, wallH + roofH * 0.5f, -d * 0.22f}) *
            fuhgl::math::rotateZ(tilt));
    }
    if ((p.style == HouseStyle::Village || p.context.era == Era::Medieval) && facade == FacadeMaterial::Plaster &&
        !paradise && (rng.nextf() < 0.45f || p.context.era == Era::Medieval)) {
        // Fachwerk: dark timber sill/storey beams + corner posts on a plastered facade (no
        // free braces — they would cross the real window openings; board-clad wood houses get
        // corner boards / log ends instead)
        hm.spec.timberFrame = true;
        if (p.context.era == Era::Medieval) {
            // medieval: full half-timbering on all four walls (posts, rails, K-braces around
            // the real openings), dark oak against lime plaster
            addFachwerk(hm.details, w, d, p.floors, p.floorHeight, interior ? &hm.floorplan : nullptr,
                        fuhgl::math::Vec3{0.20f, 0.13f, 0.08f}, p.seed);
        }
        const float zf = d * 0.5f + 0.015f;
        for (int f = 0; f <= p.floors; ++f)
            appendBox(hm.details, {w * 0.5f + 0.02f, 0.07f, 0.02f}, {0.f, f * p.floorHeight, zf}, pal.beam);
        for (int s2 = -1; s2 <= 1; s2 += 2)
            appendBox(hm.details, {0.07f, wallH * 0.5f, 0.02f}, {s2 * w * 0.5f, wallH * 0.5f, zf}, pal.beam);
    }
    if (facade == FacadeMaterial::Wood) {
        // timber house: cold sites -> log construction (Blockbau) with crossed log ends at the
        // corners; mild/warm sites -> board cladding with corner boards
        const fuhgl::math::Vec3 logCol = pal.beam * 1.5f + fuhgl::math::Vec3{0.05f, 0.03f, 0.01f};
        if (p.context.temperature < 0.45f) {
            hm.spec.logCorners = true;
            for (float y = 0.12f; y < wallH - 0.05f; y += 0.3f)
                for (int sx = -1; sx <= 1; sx += 2)
                    for (int sz = -1; sz <= 1; sz += 2) {
                        const bool alongX = static_cast<int>(y / 0.3f) % 2 == 0;
                        appendBox(hm.details,
                                  alongX ? fuhgl::math::Vec3{0.17f, 0.12f, 0.11f} : fuhgl::math::Vec3{0.11f, 0.12f, 0.17f},
                                  {sx * (w * 0.5f + (alongX ? 0.06f : 0.f)), y, sz * (d * 0.5f + (alongX ? 0.f : 0.06f))},
                                  logCol);
                    }
        } else {
            for (int sx = -1; sx <= 1; sx += 2)
                for (int sz = -1; sz <= 1; sz += 2)
                    appendBox(hm.details, {0.07f, wallH * 0.5f, 0.07f},
                              {sx * (w * 0.5f + 0.01f), wallH * 0.5f, sz * (d * 0.5f + 0.01f)}, logCol * 0.8f);
        }
    }

    // --- garden fence (low density / detached house): posts + rails around the front yard ---
    if (der.fence) {
        hm.spec.hasFence = true;
        const fuhgl::math::Vec3 fc = pal.beam;
        const float fx = w * 0.5f + 1.3f, fz = d * 0.5f + 1.3f;
        for (int i = 0; i <= 6; ++i) {
            const float t = static_cast<float>(i) / 6.f;
            appendBox(hm.details, {0.035f, 0.4f, 0.035f}, {-fx + 2.f * fx * t, 0.4f, fz}, fc);
            appendBox(hm.details, {0.035f, 0.4f, 0.035f}, {fx, 0.4f, -fz + 2.f * fz * t}, fc);
            appendBox(hm.details, {0.035f, 0.4f, 0.035f}, {-fx, 0.4f, -fz + 2.f * fz * t}, fc);
        }
        appendBox(hm.details, {fx, 0.03f, 0.03f}, {0.f, 0.62f, fz}, fc);   // front top rail
        appendBox(hm.details, {0.03f, 0.03f, fz}, {fx, 0.62f, 0.f}, fc);   // side top rails
        appendBox(hm.details, {0.03f, 0.03f, fz}, {-fx, 0.62f, 0.f}, fc);
        appendBox(hm.details, {fx, 0.025f, 0.025f}, {0.f, 0.3f, fz}, fc); // mid rails
        appendBox(hm.details, {0.025f, 0.025f, fz}, {fx, 0.3f, 0.f}, fc);
        appendBox(hm.details, {0.025f, 0.025f, fz}, {-fx, 0.3f, 0.f}, fc);
    }

    // --- wall patches (low wealth): corrugated-sheet / mixed-material patches on the facade ---
    if (der.patches) {
        hm.spec.hasPatches = true;
        const fuhgl::math::Vec3 patchCol = (rng.nextf() < 0.5f) ? fuhgl::math::Vec3{0.52f, 0.54f, 0.57f}
                                                              : pal.beam;
        const int n = 2 + static_cast<int>(rng.next() % 3u);
        for (int i = 0; i < n; ++i) {
            const float pw = rng.range(0.5f, 1.2f), ph2 = rng.range(0.4f, 0.9f);
            const float px = rng.range(-w * 0.35f, w * 0.35f);
            const float py = rng.range(0.5f, std::max(0.6f, wallH - 0.6f));
            const int side = (rng.nextf() < 0.7f) ? 1 : -1; // mostly front
            appendBox(hm.details, {pw * 0.5f, ph2 * 0.5f, 0.02f},
                      {px, py, side * (d * 0.5f + 0.025f)}, patchCol);
        }
    }

    // --- cornice bands per floor (high wealth): ornamental Simse on front + back ---
    if (der.cornice) {
        hm.spec.hasCornice = true;
        const fuhgl::math::Vec3 cc = pal.wall * 1.18f + fuhgl::math::Vec3{0.03f, 0.03f, 0.03f};
        for (int f = 1; f <= p.floors; ++f)
            for (int s = -1; s <= 1; s += 2)
                appendBox(hm.details, {w * 0.5f + 0.035f, 0.06f, 0.035f},
                          {0.f, f * p.floorHeight + 0.08f, s * (d * 0.5f + 0.035f)}, cc);
    }

    // --- human traces / clutter (props anchored at facade points; CSG solids where organic) ---
    if (p.clutter > 0.f && p.style != HouseStyle::Highrise) {
        const float cl = p.clutter;
        // flower boxes under the ground-floor front windows: hollow CSG box + flower spheres
        // (with interiors: under the real front-wall window openings of the floorplan)
        if (rng.nextf() < 0.55f * cl) {
            std::vector<std::pair<float, float>> boxAt; // (x, sill y) of each front window
            if (interior) {
                for (const PlanWindow& win : hm.floorplan.windows)
                    if (win.axis == 0 && win.fixed > 0.f && win.floor0 == 0)
                        boxAt.push_back({win.center, win.sill * p.floorHeight - 0.18f});
            } else {
                boxAt.push_back({-w * 0.24f, p.floorHeight * 0.45f - 0.26f * ws});
                boxAt.push_back({w * 0.24f, p.floorHeight * 0.45f - 0.26f * ws});
            }
            for (const auto& ba : boxAt) {
                const float wx = ba.first, wy = ba.second;
                fuhgl::render::SolidPtr box =
                    fuhgl::render::translated(fuhgl::render::makeCube({0.17f, 0.08f, 0.055f}),
                                               {0.f, 0.08f, 0.f}) -
                    fuhgl::render::translated(fuhgl::render::makeCube({0.14f, 0.07f, 0.05f}),
                                               {0.f, 0.10f, 0.f});
                appendSolid(hm.details, box, 8, pal.beam * 1.2f,
                            fuhgl::math::translate({wx, wy, d * 0.5f + 0.075f}));
                for (int k = 0; k < 2; ++k)
                    appendSolid(hm.details, fuhgl::render::makeSphere(0.05f), 5,
                                {0.75f, 0.25f + 0.25f * rng.nextf(), 0.3f},
                                fuhgl::math::translate({wx + (rng.nextf() - 0.5f) * 0.22f, wy + 0.17f,
                                                        d * 0.5f + 0.09f}));
            }
            ++hm.spec.props;
        }
        // AC unit on a side wall
        if (rng.nextf() < 0.3f * cl && modern) {
            const float az = rng.range(-d * 0.2f, d * 0.2f), ay = p.floorHeight * 0.8f;
            appendBox(hm.details, {0.05f, 0.22f, 0.35f}, {w * 0.5f + 0.05f, ay, az},
                      {0.80f, 0.82f, 0.85f});
            appendBox(hm.details, {0.055f, 0.15f, 0.28f}, {w * 0.5f + 0.055f, ay, az},
                      {0.25f, 0.27f, 0.30f});
            ++hm.spec.props;
        }
        // satellite dish on the front wall (CSG sphere cap), tilted toward the sky
        if (rng.nextf() < 0.35f * cl && modern) {
            fuhgl::render::SolidPtr dish =
                fuhgl::render::makeSphere(0.17f) &
                fuhgl::render::translated(fuhgl::render::makeCube({1.f, 0.1f, 1.f}), {0.f, 0.07f, 0.f});
            const float dx = w * 0.35f, dy = wallH * 0.55f;
            appendBox(hm.details, {0.03f, 0.26f, 0.03f}, {dx, dy, d * 0.5f + 0.02f},
                      {0.60f, 0.60f, 0.62f});
            appendSolid(hm.details, dish, 8, {0.85f, 0.87f, 0.90f},
                        fuhgl::math::translate({dx, dy + 0.29f, d * 0.5f + 0.05f}) *
                        fuhgl::math::rotateX(-0.7f));
            ++hm.spec.props;
        }
        // stacked firewood under the front eave (CSG union of lying cylinders)
        if (rng.nextf() < 0.45f * cl) {
            fuhgl::render::SolidPtr wood = fuhgl::render::makeCylinder(0.055f, 0.6f);
            for (int l = 0; l < 3; ++l)
                wood = wood | fuhgl::render::translated(fuhgl::render::makeCylinder(0.055f, 0.6f),
                                                        {-0.14f + l * 0.14f, 0.06f, 0.f});
            wood = wood | fuhgl::render::translated(fuhgl::render::makeCylinder(0.055f, 0.6f),
                                                    {0.f, 0.17f, 0.f});
            appendSolid(hm.details, wood, 8, pal.beam * 1.35f,
                        fuhgl::math::translate({-w * 0.32f, 0.06f, d * 0.5f + 0.45f}) *
                        fuhgl::math::rotateZ(fuhgl::math::kPi * 0.5f));
            ++hm.spec.props;
        }
        // clothesline in the front garden (only when there is a fence)
        if (der.fence && rng.nextf() < 0.6f * cl) {
            const float lx = (w * 0.5f + 1.3f) * 0.7f, lz = d * 0.5f + 0.9f;
            for (int s = -1; s <= 1; s += 2)
                appendBox(hm.details, {0.03f, 0.75f, 0.03f}, {s * lx, 0.75f, lz}, pal.beam);
            appendBox(hm.details, {lx, 0.012f, 0.012f}, {0.f, 1.48f, lz}, {0.8f, 0.8f, 0.78f});
            for (int c2 = 0; c2 < 2; ++c2) {
                fuhgl::render::MeshData cloth =
                    fuhgl::render::shapes::boxData({0.16f, 0.22f, 0.008f}, {0.9f, 0.9f, 0.92f});
                appendTransformed(hm.details, cloth,
                    fuhgl::math::translate({(c2 - 0.5f) * lx * 1.2f, 1.27f, lz}) *
                    fuhgl::math::rotateY((rng.nextf() - 0.5f) * 0.3f));
            }
            ++hm.spec.props;
        }
    }

    // --- ivy/vines climbing the front wall from the ground (humidity-driven growth) ---
    if (p.ivy && p.context.humidity > 0.55f && p.style != HouseStyle::Highrise) {
        Noise ivyN(p.seed ^ 0x1B7u);
        addIvy(hm.details, w, d, wallH, rng, ivyN, p.context.humidity, p.seed);
        hm.spec.hasIvy = true;
    }

    // --- flood zone / coast: lift the whole house onto posts over a high stone foundation ---
    if (der.stiltLift > 0.f && p.style != HouseStyle::Highrise) {
        const float lift = der.stiltLift;
        const float foundH = lift * 0.55f;
        shiftY(hm.walls, lift);
        shiftY(hm.details, lift);
        shiftY(hm.roof, lift);
        shiftY(hm.glass, lift);
        shiftY(hm.interior, lift);
        shiftY(hm.doors, lift);
        const bool timberStilts = paradise || facade == FacadeMaterial::Wood || p.context.temperature > 0.55f;
        const fuhgl::math::Vec3 postCol = pal.beam * 0.9f;
        if (timberStilts) {
            // pile dwelling: a grid of timber piles carrying a plank deck that runs round the
            // house (veranda) + steps down to the ground — no stone block in the tropics
            const int nx = std::max(2, static_cast<int>(w / 1.6f) + 1), nz = std::max(2, static_cast<int>(d / 1.6f) + 1);
            for (int ix = 0; ix < nx; ++ix)
                for (int iz = 0; iz < nz; ++iz) {
                    const float px = -w * 0.5f - 0.3f + (w + 0.6f) * ix / (nx - 1);
                    const float pz = -d * 0.5f - 0.3f + (d + 0.6f) * iz / (nz - 1);
                    appendBox(hm.details, {0.09f, lift * 0.5f + 0.05f, 0.09f}, {px, lift * 0.5f - 0.05f, pz}, postCol);
                }
            appendBox(hm.details, {w * 0.5f + 0.75f, 0.06f, d * 0.5f + 0.75f}, {0.f, lift - 0.06f, 0.f},
                      pal.beam * 1.35f + fuhgl::math::Vec3{0.06f, 0.04f, 0.02f});
            for (int k = 0; k < 4; ++k) // steps in front of the door
                appendBox(hm.details, {0.5f, 0.04f, 0.16f},
                          {0.f, lift * (1.f - (k + 1) / 5.f), d * 0.5f + 0.75f + 0.3f * (k + 0.5f)},
                          pal.beam * 1.3f);
            // deck railing
            for (int s2 = -1; s2 <= 1; s2 += 2)
                appendBox(hm.details, {0.03f, 0.03f, d * 0.5f + 0.75f}, {s2 * (w * 0.5f + 0.72f), lift + 0.85f, 0.f}, postCol);
            appendBox(hm.details, {w * 0.5f + 0.75f, 0.03f, 0.03f}, {0.f, lift + 0.85f, -d * 0.5f - 0.72f}, postCol);
        } else {
            const fuhgl::math::Vec3 stoneCol = p.context.soilColor * 0.8f + fuhgl::math::Vec3{0.05f, 0.05f, 0.05f};
            fuhgl::render::MeshData found =
                fuhgl::render::shapes::boxData({w * 0.5f + 0.1f, foundH * 0.5f, d * 0.5f + 0.1f}, stoneCol);
            shiftY(found, foundH * 0.5f);
            appendTransformed(hm.details, found, fuhgl::math::translate({0.f, 0.f, 0.f}));
            for (int sx = -1; sx <= 1; sx += 2)
                for (int sz = -1; sz <= 1; sz += 2)
                    appendBox(hm.details, {0.12f, (lift - foundH) * 0.5f, 0.12f},
                              {sx * (w * 0.5f - 0.18f), foundH + (lift - foundH) * 0.5f,
                               sz * (d * 0.5f - 0.18f)}, postCol);
        }
        hm.spec.onStilts = true;
        hm.spec.stiltHeight = lift;
    }
    finishSurfaces(hm, facade, pal, p);
    return hm;
}

} // namespace fuhglgraphics::procedural
