// PA-2b: standalone medieval props (CPU only, no GL).
#include "test_framework.hpp"
#include <fuhglgraphics/procedural/medieval_props.hpp>
#include <fuhglgraphics/scene/picking.hpp>

#include <algorithm>
#include <set>
#include <string>

using namespace fuhglgraphics::procedural;
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;

namespace {
namespace scene = fuhglgraphics::scene;
constexpr float kEps = 1e-4f;

Vec3 position(const MeshData& m, unsigned i) {
    const auto o = static_cast<std::size_t>(i) * MeshData::kFloatsPerVertex;
    return {m.vertices[o], m.vertices[o + 1], m.vertices[o + 2]};
}
Vec3 normal(const MeshData& m, unsigned i) {
    const auto o = static_cast<std::size_t>(i) * MeshData::kFloatsPerVertex + 3;
    return {m.vertices[o], m.vertices[o + 1], m.vertices[o + 2]};
}
bool finiteVec(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool inside(const AssetBounds& b, Vec3 v, float eps = kEps) {
    return v.x >= b.minimum.x - eps && v.x <= b.maximum.x + eps && v.y >= b.minimum.y - eps &&
           v.y <= b.maximum.y + eps && v.z >= b.minimum.z - eps && v.z <= b.maximum.z + eps;
}
/// Indexed, finite, unit normals, every index in range.
bool validMesh(const MeshData& m) {
    if (m.vertices.size() % MeshData::kFloatsPerVertex || m.indices.size() % 3) return false;
    if (m.vertices.empty() != m.indices.empty()) return false;
    for (float f : m.vertices) if (!std::isfinite(f)) return false;
    for (auto i : m.indices) if (i >= m.vertexCount()) return false;
    for (unsigned i = 0; i < m.vertexCount(); ++i)
        if (std::fabs(fuhgl::math::length(normal(m, i)) - 1.f) > 1e-3f) return false;
    return true;
}
/// Fraction of non-degenerate triangles whose winding agrees with the vertex normals.
float windingAgreement(const MeshData& m) {
    unsigned good = 0, total = 0;
    for (std::size_t t = 0; t < m.indices.size(); t += 3) {
        const Vec3 a = position(m, m.indices[t]), b = position(m, m.indices[t + 1]), c = position(m, m.indices[t + 2]);
        const Vec3 n = fuhgl::math::cross(b - a, c - a);
        if (fuhgl::math::length(n) < 1e-9f) continue;
        const Vec3 vn = normal(m, m.indices[t]) + normal(m, m.indices[t + 1]) + normal(m, m.indices[t + 2]);
        ++total;
        if (fuhgl::math::dot(n, vn) > 0) ++good;
    }
    return total ? static_cast<float>(good) / total : 1.f;
}
bool hits(const MeshData& mesh, Vec3 start, Vec3 dir, float distance) {
    const scene::Ray ray{start, dir};
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        float t, u, v;
        if (scene::rayIntersectTriangle(ray, position(mesh, mesh.indices[i]), position(mesh, mesh.indices[i + 1]),
                                        position(mesh, mesh.indices[i + 2]), t, u, v) && t <= distance)
            return true;
    }
    return false;
}
const PropPart* findPart(const MedievalPropData& d, const char* name) {
    for (const auto& p : d.parts) if (p.name == name) return &p;
    return nullptr;
}
const AssetSocket* findSocket(const MedievalPropData& d, const char* name) {
    for (const auto& s : d.sockets) if (s.name == name) return &s;
    return nullptr;
}
int slotOf(const MedievalPropData& d, PropMaterial m) {
    for (std::size_t i = 0; i < d.materials.size(); ++i) if (d.materials[i].material == m) return static_cast<int>(i);
    return -1;
}
bool isLighting(MedievalPropKind k) { return medievalPropFamilyOf(k) == MedievalPropFamily::Lighting; }

void namesAndFamilies() {
    std::set<std::string> names;
    int perFamily[5] = {};
    for (int i = 0; i < kMedievalPropKindCount; ++i) {
        const auto kind = static_cast<MedievalPropKind>(i);
        const char* name = medievalPropKindName(kind);
        CHECK(name != nullptr);
        if (!name) continue;
        CHECK(names.insert(name).second);
        MedievalPropKind back{};
        CHECK(medievalPropKindFromName(name, back) && back == kind);
        ++perFamily[static_cast<int>(medievalPropFamilyOf(kind))];
    }
    for (int f = 0; f < 5; ++f) CHECK(perFamily[f] >= 4);
    MedievalPropKind dummy{};
    CHECK(!medievalPropKindFromName("spaceship", dummy) && !medievalPropKindFromName(nullptr, dummy));
    CHECK(medievalPropKindName(static_cast<MedievalPropKind>(99)) == nullptr);
    for (int m = 0; m < kPropMaterialCount; ++m) CHECK(propMaterialName(static_cast<PropMaterial>(m)) != nullptr);
}

void everyKind() {
    std::set<std::string> ids;
    for (int i = 0; i < kMedievalPropKindCount; ++i) {
        const auto kind = static_cast<MedievalPropKind>(i);
        for (unsigned seed : {1u, 7u, 1234u}) {
            MedievalPropParams p;
            p.kind = kind; p.seed = seed; p.wood = static_cast<WoodTone>(seed % 3);
            MedievalPropData d;
            std::string error = "unset";
            CHECK(generateMedievalProp(p, d, &error) && error.empty());
            if (seed == 1) CHECK(ids.insert(d.id).second);
            CHECK(d.id == std::string("medieval/") + medievalPropFamilyName(d.family) + "/" + medievalPropKindName(kind));
            CHECK(d.kind == kind && d.generatorVersion == kMedievalPropGeneratorVersion);
            CHECK(!d.parts.empty() && !d.materials.empty() && d.lods.size() == 3u);
            CHECK(!d.sockets.empty() && !d.colliders.empty() && d.contentHash != 0);
            // Medieval admissibility: only the listed slots, each named and physically plausible.
            for (const auto& slot : d.materials) {
                CHECK(!slot.name.empty() && slot.metallic >= 0 && slot.metallic <= 1 && slot.roughness > 0 &&
                      slot.roughness <= 1 && finiteVec(slot.baseColor));
                CHECK(slot.material != PropMaterial::Flame || isLighting(kind));
                CHECK(propMaterialAllowed(Era::Medieval, slot.material));
            }
            // Meshes: valid, consistent winding, inside the bounds, LOD chain shrinking.
            for (const auto& part : d.parts) {
                CHECK(part.lods.size() == 3u && !part.name.empty());
                for (const auto& lod : part.lods) {
                    CHECK(lod.slots.size() == d.materials.size());
                    for (const auto& mesh : lod.slots) {
                        CHECK(validMesh(mesh));
                        CHECK(windingAgreement(mesh) > .97f);
                    }
                }
                for (const auto& mesh : part.lods.front().slots)
                    for (unsigned v = 0; v < mesh.vertexCount(); ++v) CHECK(inside(d.bounds, position(mesh, v) + part.pivot));
            }
            CHECK(d.lods[0].triangles > d.lods[1].triangles && d.lods[1].triangles > d.lods[2].triangles);
            CHECK(d.lods[0].screenFraction > d.lods[1].screenFraction && d.lods[2].screenFraction == 0.f);
            CHECK(d.lods[0].triangles < 30000u && d.lods[2].triangles >= 12u);
            // Base pivot: rests on y = 0 (wall-mounted torch: plate bottom at 0).
            CHECK_NEAR(d.bounds.minimum.y, 0.f, .002f);
            CHECK(d.bounds.maximum.y > .03f && d.bounds.maximum.y < 6.f);
            for (const auto& s : d.sockets) CHECK(finiteVec(s.position) && inside(d.bounds, s.position, .25f));
            for (const auto& c : d.colliders) {
                CHECK(findPart(d, c.part.c_str()) != nullptr);
                CHECK(c.halfExtents.x > 0 && c.halfExtents.y > 0 && c.halfExtents.z > 0);
                CHECK(inside(d.bounds, c.center, .05f));
            }
            // Baking merges every slot of every part.
            MeshData all;
            CHECK(bakeMedievalProp(d, 0, all) && validMesh(all));
            std::size_t triangles = 0;
            for (int s = 0; s < static_cast<int>(d.materials.size()); ++s) {
                MeshData one;
                CHECK(bakeMedievalProp(d, 0, one, s));
                triangles += one.indices.size() / 3;
            }
            CHECK(triangles == all.indices.size() / 3 && triangles == d.lods[0].triangles);
            MeshData bad;
            CHECK(!bakeMedievalProp(d, 3, bad) && !bakeMedievalProp(d, 0, bad, static_cast<int>(d.materials.size())));
            // Lighting: emissive flame and a light hint; none when unlit.
            if (isLighting(kind)) {
                const int flame = slotOf(d, PropMaterial::Flame);
                CHECK(flame >= 0 && !d.lights.empty());
                CHECK(findSocket(d, "light") != nullptr || findSocket(d, "light_0") != nullptr);
                if (flame >= 0) CHECK(d.materials[static_cast<std::size_t>(flame)].emissive.x > 1.f);
                MedievalPropParams dark = p;
                dark.lit = false;
                MedievalPropData off;
                CHECK(generateMedievalProp(dark, off) && off.lights.empty() && slotOf(off, PropMaterial::Flame) < 0);
            } else {
                CHECK(d.lights.empty());
            }
        }
    }
    CHECK(ids.size() == static_cast<std::size_t>(kMedievalPropKindCount));
}

void determinismAndVariation() {
    for (int i = 0; i < kMedievalPropKindCount; ++i) {
        MedievalPropParams p;
        p.kind = static_cast<MedievalPropKind>(i);
        p.seed = 99;
        MedievalPropData a, b;
        CHECK(generateMedievalProp(p, a) && generateMedievalProp(p, b));
        CHECK(a.contentHash == b.contentHash);
        MeshData ma, mb;
        CHECK(bakeMedievalProp(a, 0, ma) && bakeMedievalProp(b, 0, mb));
        CHECK(ma.vertices == mb.vertices && ma.indices == mb.indices);
        // The seed changes the silhouette (variation > 0) ...
        p.seed = 100;
        CHECK(generateMedievalProp(p, b) && b.contentHash != a.contentHash);
        CHECK(std::fabs(b.bounds.maximum.x - a.bounds.maximum.x) + std::fabs(b.bounds.maximum.y - a.bounds.maximum.y) +
              std::fabs(b.bounds.maximum.z - a.bounds.maximum.z) > 1e-4f);
        // ... but not with variation 0 (only per-part tint).
        p.variation = 0;
        MedievalPropData c, e;
        p.seed = 1; CHECK(generateMedievalProp(p, c));
        p.seed = 2; CHECK(generateMedievalProp(p, e));
        CHECK(std::fabs(c.bounds.maximum.y - e.bounds.maximum.y) < 1e-6f && c.lods[0].triangles == e.lods[0].triangles);
        // Uniform scale scales geometry and metadata around the base pivot.
        p.variation = .5f; p.seed = 99; p.scale = 2;
        CHECK(generateMedievalProp(p, b));
        CHECK_NEAR(b.bounds.maximum.y, 2 * a.bounds.maximum.y, 1e-4f);
        CHECK_NEAR(b.bounds.minimum.x, 2 * a.bounds.minimum.x, 1e-4f);
        CHECK_NEAR(b.sockets.front().position.y, 2 * a.sockets.front().position.y, 1e-4f);
        CHECK_NEAR(b.parts.back().pivot.x, 2 * a.parts.back().pivot.x, 1e-4f);
        // Wood tone and wear only change colors.
        p.scale = 1; p.wood = WoodTone::Walnut; p.wear = 1;
        CHECK(generateMedievalProp(p, b) && b.contentHash != a.contentHash && b.lods[0].triangles == a.lods[0].triangles);
        // Fewer LODs keep LOD 0 identical.
        p.wood = WoodTone::Oak; p.wear = .25f; p.lodCount = 1;
        CHECK(generateMedievalProp(p, b) && b.lods.size() == 1u && b.contentHash == a.contentHash);
        CHECK(b.parts.front().lods.size() == 1u && b.lods[0].screenFraction == 0.f);
        // Coarse round parts still yield a valid (non-increasing) chain.
        p.lodCount = 3; p.radialSegments = 6;
        CHECK(generateMedievalProp(p, b) && b.lods[0].triangles >= b.lods[1].triangles &&
              b.lods[1].triangles >= b.lods[2].triangles);
        p.radialSegments = 48;
        CHECK(generateMedievalProp(p, b) && b.lods[0].triangles >= a.lods[0].triangles);
    }
}

void invalidInputs() {
    MedievalPropParams good;
    MedievalPropData out;
    CHECK(generateMedievalProp(good, out));
    const std::string id = out.id;
    const auto hash = out.contentHash;
    auto rejected = [&](MedievalPropParams p) {
        std::string error;
        const bool ok = generateMedievalProp(p, out, &error);
        return !ok && !error.empty() && out.id == id && out.contentHash == hash;
    };
    MedievalPropParams p = good; p.kind = static_cast<MedievalPropKind>(kMedievalPropKindCount); CHECK(rejected(p));
    p = good; p.kind = static_cast<MedievalPropKind>(-1); CHECK(rejected(p));
    p = good; p.scale = .1f; CHECK(rejected(p));
    p = good; p.scale = 5.f; CHECK(rejected(p));
    p = good; p.scale = std::nanf(""); CHECK(rejected(p));
    p = good; p.variation = 1.5f; CHECK(rejected(p));
    p = good; p.wear = -.1f; CHECK(rejected(p));
    p = good; p.wood = static_cast<WoodTone>(3); CHECK(rejected(p));
    p = good; p.radialSegments = 5; CHECK(rejected(p));
    p = good; p.radialSegments = 49; CHECK(rejected(p));
    p = good; p.lodCount = 0; CHECK(rejected(p));
    p = good; p.lodCount = 4; CHECK(rejected(p));
}

void articulation() {
    struct Expect { MedievalPropKind kind; const char* part; PropJoint joint; };
    const Expect expects[] = {
        {MedievalPropKind::PlankDoor, "leaf", PropJoint::Hinge},
        {MedievalPropKind::ArchedDoor, "leaf", PropJoint::Hinge},
        {MedievalPropKind::Trapdoor, "lid", PropJoint::Hinge},
        {MedievalPropKind::Chest, "lid", PropJoint::Hinge},
        {MedievalPropKind::Portcullis, "grille", PropJoint::Slide},
    };
    for (const auto& e : expects) {
        MedievalPropParams p;
        p.kind = e.kind;
        MedievalPropData d;
        CHECK(generateMedievalProp(p, d));
        const PropPart* moving = findPart(d, e.part);
        CHECK(moving != nullptr && d.parts.size() == 2u && d.parts.front().joint == PropJoint::Fixed);
        if (!moving) continue;
        CHECK(moving->joint == e.joint && moving->maxLimit > moving->minLimit && moving->minLimit == 0.f);
        CHECK(std::fabs(fuhgl::math::length(moving->axis) - 1.f) < 1e-5f);
        // Every moving part owns a collider so the consumer can move it with the part.
        CHECK(std::any_of(d.colliders.begin(), d.colliders.end(), [&](const PropCollider& c) { return c.part == e.part; }));
    }
    // Doors: a closed leaf blocks the opening, the frame alone leaves it clear.
    for (auto kind : {MedievalPropKind::PlankDoor, MedievalPropKind::ArchedDoor, MedievalPropKind::Portcullis}) {
        MedievalPropParams p;
        p.kind = kind;
        MedievalPropData d;
        CHECK(generateMedievalProp(p, d));
        const AssetSocket* opening = findSocket(d, "opening");
        CHECK(opening != nullptr);
        if (!opening) continue;
        for (int lod = 0; lod < 3; ++lod) {
            MeshData frame, leaf;
            for (const auto& m : d.parts[0].lods[static_cast<std::size_t>(lod)].slots) {
                const auto offset = static_cast<unsigned>(frame.vertexCount());
                frame.vertices.insert(frame.vertices.end(), m.vertices.begin(), m.vertices.end());
                for (auto i : m.indices) frame.indices.push_back(offset + i);
            }
            CHECK(bakeMedievalProp(d, lod, leaf));
            const Vec3 start = opening->position + Vec3{0, 0, 2.f};
            CHECK(!hits(frame, start, {0, 0, -1}, 4.f));
            CHECK(hits(leaf, start, {0, 0, -1}, 4.f));
        }
    }
    // Hinge pivots lie on the leaf's hinge edge; the hinge axis is vertical.
    MedievalPropParams p;
    p.kind = MedievalPropKind::PlankDoor;
    MedievalPropData d;
    CHECK(generateMedievalProp(p, d));
    const PropPart* leaf = findPart(d, "leaf");
    if (leaf) {
        float minX = 1e9f;
        for (const auto& m : leaf->lods.front().slots)
            for (unsigned v = 0; v < m.vertexCount(); ++v) minX = std::min(minX, position(m, v).x);
        CHECK(std::fabs(minX) < .01f && leaf->axis.y == 1.f);
    }
}
} // namespace

int main() {
    namesAndFamilies();
    everyKind();
    determinismAndVariation();
    invalidInputs();
    articulation();
    std::printf("medieval_props: %d checks, %d failures\n", fuhglgraphicstest::checks(), fuhglgraphicstest::failures());
    return fuhglgraphicstest::failures() ? 1 : 0;
}
