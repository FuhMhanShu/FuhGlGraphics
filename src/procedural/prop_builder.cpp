// Shared assembly of the period prop generators (PA-2): material table, LOD
// assembly, bounds, auto colliders, content hash and baking.
#include "prop_builder_internal.hpp"

#include <cstring>

namespace fuhglgraphics::procedural {
namespace propgen {
namespace {
struct Fnv {
    std::uint64_t h = 1469598103934665603ULL;
    void bytes(const void* data, std::size_t n) {
        const auto* c = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < n; ++i) { h ^= c[i]; h *= 1099511628211ULL; }
    }
    void f(float v) { const auto u = dm::bitsOf(v); bytes(&u, sizeof u); }
    void v3(Vec3 v) { f(v.x); f(v.y); f(v.z); }
    void u(std::uint32_t v) { bytes(&v, sizeof v); }
    void s(const std::string& str) { u(static_cast<std::uint32_t>(str.size())); bytes(str.data(), str.size()); }
};

void grow(AssetBounds& b, bool& first, Vec3 v) {
    if (first) { b = {v, v}; first = false; return; }
    b.minimum = {std::min(b.minimum.x, v.x), std::min(b.minimum.y, v.y), std::min(b.minimum.z, v.z)};
    b.maximum = {std::max(b.maximum.x, v.x), std::max(b.maximum.y, v.y), std::max(b.maximum.z, v.z)};
}
} // namespace

bool validBuildParams(const PropBuildParams& p) {
    const int tone = static_cast<int>(p.wood);
    return inRange(p.scale, .25f, 4.f) && inRange(p.variation, 0.f, 1.f) && inRange(p.wear, 0.f, 1.f) && tone >= 0 &&
           tone <= 2 && p.radialSegments >= 6 && p.radialSegments <= 48 && p.lodCount >= 1 && p.lodCount <= 3;
}

bool assembleProp(const PropBuildParams& p, const std::vector<Builder>& levels, PropAsset& out, std::string* error) {
    if (levels.empty()) return fail(error, "No LOD built");
    const Builder& top = levels.front();

    PropAsset& d = out;
    d.materials.clear(); d.parts.clear(); d.lods.clear(); d.sockets.clear(); d.colliders.clear(); d.lights.clear();
    // Compact material slots: only materials any part uses at any LOD.
    std::array<int, kPropMaterialCount> slotOf{};
    slotOf.fill(-1);
    for (int m = 0; m < kPropMaterialCount; ++m) {
        bool used = false;
        for (const auto& level : levels) for (const auto& part : level.parts)
            used = used || !part.meshes[static_cast<std::size_t>(m)].indices.empty();
        if (!used) continue;
        slotOf[static_cast<std::size_t>(m)] = static_cast<int>(d.materials.size());
        d.materials.push_back(slotFor(p, static_cast<M>(m)));
    }
    const float s = p.scale;
    for (std::size_t pi = 0; pi < top.parts.size(); ++pi) {
        const auto& src = top.parts[pi];
        PropPart part;
        part.name = src.name; part.joint = src.joint; part.pivot = src.pivot * s; part.axis = src.axis;
        part.minLimit = src.joint == PropJoint::Slide ? src.lo * s : src.lo;
        part.maxLimit = src.joint == PropJoint::Slide ? src.hi * s : src.hi;
        for (const auto& level : levels) {
            if (level.parts.size() != top.parts.size()) return fail(error, "Internal LOD part mismatch");
            PropPartLod lod;
            lod.slots.resize(d.materials.size());
            for (int m = 0; m < kPropMaterialCount; ++m) {
                const int slot = slotOf[static_cast<std::size_t>(m)];
                if (slot < 0) continue;
                MeshData mesh = level.parts[pi].meshes[static_cast<std::size_t>(m)];
                for (std::size_t i = 0; i < mesh.vertices.size(); i += MeshData::kFloatsPerVertex)
                    for (std::size_t axis = 0; axis < 3; ++axis) mesh.vertices[i + axis] *= s;
                lod.slots[static_cast<std::size_t>(slot)] = std::move(mesh);
            }
            part.lods.push_back(std::move(lod));
        }
        d.parts.push_back(std::move(part));
    }
    static const float kFractions[3] = {.25f, .08f, 0.f};
    for (int lod = 0; lod < p.lodCount; ++lod) {
        PropLodInfo info;
        info.screenFraction = lod + 1 < p.lodCount ? kFractions[lod] : 0.f;
        for (const auto& part : d.parts) for (const auto& mesh : part.lods[static_cast<std::size_t>(lod)].slots)
            info.triangles += static_cast<unsigned>(mesh.indices.size() / 3);
        d.lods.push_back(info);
    }
    // Bounds (rest pose, LOD 0) and auto colliders for parts without explicit ones.
    bool first = true;
    for (const auto& part : d.parts) {
        bool partFirst = true;
        AssetBounds pb;
        for (const auto& mesh : part.lods.front().slots)
            for (std::size_t i = 0; i < mesh.vertices.size(); i += MeshData::kFloatsPerVertex) {
                const Vec3 v = Vec3{mesh.vertices[i], mesh.vertices[i + 1], mesh.vertices[i + 2]} + part.pivot;
                grow(d.bounds, first, v);
                grow(pb, partFirst, v);
            }
        const bool explicitCollider = std::any_of(top.colliders.begin(), top.colliders.end(),
                                                  [&](const PropCollider& c) { return c.part == part.name; });
        if (!explicitCollider && !partFirst) {
            PropCollider c;
            c.part = part.name;
            c.center = (pb.minimum + pb.maximum) * .5f;
            c.halfExtents = (pb.maximum - pb.minimum) * .5f;
            if (top.cylindrical && &part == &d.parts.front()) {
                c.shape = PropCollider::Shape::Cylinder;
                c.halfExtents.x = c.halfExtents.z = std::max(c.halfExtents.x, c.halfExtents.z);
            }
            d.colliders.push_back(c);
        }
    }
    for (auto c : top.colliders) {
        c.center = c.center * s; c.halfExtents = c.halfExtents * s;
        d.colliders.push_back(c);
    }
    for (auto socket : top.sockets) { socket.position = socket.position * s; d.sockets.push_back(socket); }
    for (auto light : top.lights) {
        light.position = light.position * s; light.radius *= s;
        d.lights.push_back(light);
    }

    Fnv h;
    h.u(d.generatorVersion); h.s(d.id);
    for (const auto& slot : d.materials) { h.s(slot.name); h.v3(slot.baseColor); }
    for (const auto& part : d.parts) {
        h.s(part.name); h.u(static_cast<std::uint32_t>(part.joint)); h.v3(part.pivot); h.v3(part.axis);
        for (const auto& mesh : part.lods.front().slots) {
            for (float f : mesh.vertices) h.f(f);
            for (auto i : mesh.indices) h.u(i);
            h.u(0xFFFFFFFFU);
        }
    }
    for (const auto& socket : d.sockets) { h.s(socket.name); h.v3(socket.position); }
    d.contentHash = h.h;
    if (error) error->clear();
    return true;
}

} // namespace propgen

using namespace propgen;

const char* propFamilyName(PropFamily family) {
    switch (family) {
    case PropFamily::Furniture: return "furniture";
    case PropFamily::Door: return "door";
    case PropFamily::Tool: return "tool";
    case PropFamily::Container: return "container";
    case PropFamily::Lighting: return "lighting";
    }
    return nullptr;
}

const char* propMaterialName(PropMaterial material) {
    const int i = static_cast<int>(material);
    return i >= 0 && i < kPropMaterialCount ? kMaterials[i].name : nullptr;
}

bool propMaterialAllowed(Era era, PropMaterial material) {
    const int i = static_cast<int>(material);
    if (i < 0 || i >= kPropMaterialCount) return false;
    using M = PropMaterial;
    switch (era) {
    case Era::Medieval: return i <= static_cast<int>(M::Flame);
    case Era::Antique: return i <= static_cast<int>(M::Gold);
    case Era::Modern:
        return material != M::Flame && material != M::Straw && material != M::Horn && material != M::Wax &&
               material != M::Terracotta && material != M::Gold;
    }
    return false;
}

bool bakeProp(const PropAsset& prop, int lod, MeshData& out, int slot) {
    if (lod < 0 || lod >= static_cast<int>(prop.lods.size())) return false;
    if (slot >= static_cast<int>(prop.materials.size())) return false;
    MeshData merged;
    for (const auto& part : prop.parts) {
        const auto& slots = part.lods[static_cast<std::size_t>(lod)].slots;
        for (std::size_t si = 0; si < slots.size(); ++si) {
            if (slot >= 0 && static_cast<int>(si) != slot) continue;
            const auto& mesh = slots[si];
            const auto offset = static_cast<unsigned>(merged.vertexCount());
            const std::size_t start = merged.vertices.size();
            merged.vertices.insert(merged.vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
            for (std::size_t i = start; i < merged.vertices.size(); i += MeshData::kFloatsPerVertex) {
                merged.vertices[i] += part.pivot.x;
                merged.vertices[i + 1] += part.pivot.y;
                merged.vertices[i + 2] += part.pivot.z;
            }
            for (auto index : mesh.indices) merged.indices.push_back(offset + index);
        }
    }
    out = std::move(merged);
    return true;
}

} // namespace fuhglgraphics::procedural
