#include <fuhglgraphics/scene/solid_shapes.hpp>

#include <fuhgl/render/solid.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::scene {

namespace {

using fuhgl::math::Vec3;
using fuhgl::render::SolidPtr;
using fuhgl::render::SolidUv;

float clampf(float v, float lo, float hi) { return std::min(hi, std::max(lo, v)); }

Vec3 vec3Of(const io::Json& j, const Vec3& d) {
    if (!j.isArray() || j.arr.size() < 3) return d;
    return {static_cast<float>(j.arr[0].asNumber(d.x)), static_cast<float>(j.arr[1].asNumber(d.y)),
            static_cast<float>(j.arr[2].asNumber(d.z))};
}

/// Positive, bounded size parameter (a zero or negative size would give an empty solid).
float sizeOf(const io::Json& obj, const char* key, float dflt) {
    return clampf(static_cast<float>(obj.at(key).asNumber(dflt)), 0.001f, 1000.f);
}

bool uvOf(const std::string& name, SolidUv& out) {
    if (name.empty() || name == "planarXZ") out = SolidUv::PlanarXZ;
    else if (name == "planarXY") out = SolidUv::PlanarXY;
    else if (name == "planarYZ") out = SolidUv::PlanarYZ;
    else if (name == "spherical") out = SolidUv::Spherical;
    else if (name == "cylindrical") out = SolidUv::Cylindrical;
    else return false;
    return true;
}

/// One primitive from `p` (a part object, or the spec itself for the plain primitive shapes).
SolidPtr makePrimitive(const std::string& prim, const io::Json& p, std::string* err) {
    if (prim == "cube" || prim == "box") {
        const Vec3 he = vec3Of(p.at("halfExtents"), {0.5f, 0.5f, 0.5f});
        return fuhgl::render::makeCube({clampf(he.x, 0.001f, 1000.f), clampf(he.y, 0.001f, 1000.f),
                                        clampf(he.z, 0.001f, 1000.f)});
    }
    if (prim == "sphere") return fuhgl::render::makeSphere(sizeOf(p, "radius", 0.5f));
    if (prim == "cylinder") return fuhgl::render::makeCylinder(sizeOf(p, "radius", 0.5f), sizeOf(p, "height", 1.f));
    if (prim == "cone") return fuhgl::render::makeCone(sizeOf(p, "radius", 0.5f), sizeOf(p, "height", 1.f));
    if (prim == "torus") return fuhgl::render::makeTorus(sizeOf(p, "majorRadius", 0.5f), sizeOf(p, "minorRadius", 0.2f));
    if (err) *err = "unknown primitive: " + prim + " (cube|sphere|cylinder|cone|torus)";
    return nullptr;
}

SolidPtr withOffset(SolidPtr s, const io::Json& p) {
    const Vec3 off = vec3Of(p.at("offset"), {0.f, 0.f, 0.f});
    if (off.x == 0.f && off.y == 0.f && off.z == 0.f) return s;
    return fuhgl::render::translated(s, off);
}

} // namespace

bool isSolidShape(const std::string& shape) {
    return shape == "cylinder" || shape == "cone" || shape == "torus" || shape == "csg";
}

bool solidMeshDataFromSpec(const io::Json& spec, fuhgl::render::MeshData& out, std::string* err) {
    if (!spec.isObject()) {
        if (err) *err = "shape spec must be an object";
        return false;
    }
    const std::string shape = spec.at("shape").asString();
    if (!isSolidShape(shape)) {
        if (err) *err = "not a solid shape: " + shape + " (cylinder|cone|torus|csg)";
        return false;
    }
    const bool csg = shape == "csg";
    SolidUv uv = csg ? SolidUv::PlanarXZ : SolidUv::Cylindrical;
    if (spec.contains("uv") && !uvOf(spec.at("uv").asString(), uv)) {
        if (err) *err = "unknown uv mode: " + spec.at("uv").asString() +
                        " (planarXZ|planarXY|planarYZ|spherical|cylindrical)";
        return false;
    }
    const int resolution = static_cast<int>(clampf(static_cast<float>(spec.at("resolution").asNumber(csg ? 48 : 32)), 8.f, 96.f));
    const Vec3 color = vec3Of(spec.at("color"), {0.8f, 0.8f, 0.85f});

    SolidPtr solid;
    if (!csg) {
        solid = makePrimitive(shape, spec, err);
    } else {
        const io::Json& parts = spec.at("parts");
        if (!parts.isArray() || parts.arr.empty()) {
            if (err) *err = "csg needs a non-empty \"parts\" array";
            return false;
        }
        if (parts.arr.size() > static_cast<std::size_t>(kMaxCsgParts)) {
            if (err) *err = "csg has too many parts (max " + std::to_string(kMaxCsgParts) + ")";
            return false;
        }
        for (std::size_t i = 0; i < parts.arr.size(); ++i) {
            const io::Json& p = parts.arr[i];
            if (!p.isObject()) {
                if (err) *err = "csg part " + std::to_string(i) + " must be an object";
                return false;
            }
            SolidPtr s = makePrimitive(p.at("primitive").asString(), p, err);
            if (!s) {
                if (err && !err->empty()) *err = "part " + std::to_string(i) + ": " + *err;
                return false;
            }
            s = withOffset(std::move(s), p);
            if (i == 0) {
                solid = std::move(s);
                continue;
            }
            const std::string op = p.at("op").asString("union");
            if (op == "union") solid = solid | s;
            else if (op == "subtract") solid = solid - s;
            else if (op == "intersect") solid = solid & s;
            else {
                if (err) *err = "part " + std::to_string(i) + ": unknown op: " + op + " (union|subtract|intersect)";
                return false;
            }
        }
    }
    if (!solid) return false; // makePrimitive reported the reason
    fuhgl::render::MeshData md = solid->buildMeshData(resolution, color, uv);
    if (md.vertexCount() == 0 || md.indices.empty()) {
        if (err) *err = "the solid has no surface (empty intersection / everything subtracted, or too thin for the resolution)";
        return false;
    }
    out = std::move(md);
    return true;
}

} // namespace fuhglgraphics::scene
