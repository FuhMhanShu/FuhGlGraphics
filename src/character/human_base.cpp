#include "fuhglgraphics/character/human_base.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace fuhglgraphics::character {
namespace {
using namespace fuhgl::math;

bool fail(std::string* err, const std::string& text) {
    if (err) *err = "base human: " + text;
    return false;
}

int indexOf(const std::vector<std::string>& names, const std::string& name) {
    const auto at = std::find(names.begin(), names.end(), name);
    return at == names.end() ? -1 : static_cast<int>(at - names.begin());
}

bool readVec3(const io::Json& j, Vec3& out) {
    if (!j.isArray() || j.arr.size() != 3) return false;
    out = {static_cast<float>(j.arr[0].asNumber()), static_cast<float>(j.arr[1].asNumber()), static_cast<float>(j.arr[2].asNumber())};
    return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
}

/// Area-weighted normals from the finest level. Strands of hair keep theirs: they are shaded like the head below.
void computeNormals(const HumanBase& base, fuhgl::render::MeshData& mesh) {
    constexpr std::size_t stride = fuhgl::render::MeshData::kFloatsPerVertex;
    const std::size_t n = mesh.vertexCount();
    std::vector<Vec3> sum(n);
    const auto point = [&](std::uint32_t v) { const float* p = &mesh.vertices[v * stride]; return Vec3{p[0], p[1], p[2]}; };
    for (const HumanPart& part : base.levels.front().parts) {
        if (base.materials[static_cast<std::size_t>(part.material)].alphaCutoff > 0.f) continue;
        for (int i = part.first; i + 2 < part.first + part.count; i += 3) {
            const std::uint32_t* t = &base.mesh.indices[static_cast<std::size_t>(i)];
            const Vec3 a = point(t[0]), area = cross(point(t[1]) - a, point(t[2]) - a);
            for (int k = 0; k < 3; ++k) { Vec3& s = sum[base.sharedPoint[t[k]]]; s = s + area; }
        }
    }
    for (std::size_t v = 0; v < n; ++v) {
        const Vec3 s = sum[base.sharedPoint[v]];
        const float length = std::sqrt(dot(s, s));
        if (length > 1e-12f) { float* at = &mesh.vertices[v * stride + 3]; at[0] = s.x / length; at[1] = s.y / length; at[2] = s.z / length; }
    }
}
} // namespace

int HumanBase::joint(const std::string& name) const { return indexOf(jointNames, name); }
int HumanBase::shape(const std::string& name) const { return indexOf(shapeNames, name); }
bool HumanBase::hasPiece(const std::string& name) const {
    for (const HumanLevel& level : levels)
        for (const HumanPart& part : level.parts) if (part.piece == name) return true;
    return false;
}
const io::GltfImage* HumanBase::image(const std::string& name) const {
    for (const io::GltfImage& i : images) if (i.name == name && i.decoded) return &i;
    return nullptr;
}

bool loadHumanBase(const std::string& path, HumanBase& out, std::string* err) {
    io::GltfAsset asset;
    if (!io::loadGltf(path, asset, err)) return false;
    if (asset.meshes.empty() || asset.skins.size() != 1) return fail(err, "needs meshes and exactly one skin");
    HumanBase next;

    // --- skeleton ---
    const io::GltfSkin& skin = asset.skins[0];
    const std::size_t jointCount = skin.joints.size();
    if (jointCount == 0 || jointCount > 256) return fail(err, "needs 1 to 256 joints");
    std::vector<int> jointOfNode(asset.nodes.size(), -1);
    for (std::size_t j = 0; j < jointCount; ++j) {
        const int node = skin.joints[j];
        if (node < 0 || node >= static_cast<int>(asset.nodes.size())) return fail(err, "joint without node");
        jointOfNode[static_cast<std::size_t>(node)] = static_cast<int>(j);
        next.jointNames.push_back(asset.nodes[static_cast<std::size_t>(node)].name);
    }
    next.parents.assign(jointCount, -1);
    for (std::size_t n = 0; n < asset.nodes.size(); ++n)
        for (const int child : asset.nodes[n].children)
            if (jointOfNode[n] >= 0 && child >= 0 && child < static_cast<int>(asset.nodes.size()) && jointOfNode[static_cast<std::size_t>(child)] >= 0)
                next.parents[static_cast<std::size_t>(jointOfNode[static_cast<std::size_t>(child)])] = jointOfNode[n];
    for (std::size_t j = 0; j < jointCount; ++j) {
        const int parent = next.parents[j];
        if (parent >= static_cast<int>(j)) return fail(err, "parents must come before their children");
        const io::GltfNode& node = asset.nodes[static_cast<std::size_t>(skin.joints[j])];
        if (std::fabs(node.rotation.w) < 0.9999f) return fail(err, "bind rotations must be identity");
        next.joints.push_back(node.translation + (parent >= 0 ? next.joints[static_cast<std::size_t>(parent)] : Vec3{}));
    }

    // --- one primitive with the vertices of everything; `extras.levels` names the index ranges ---
    io::GltfMesh& source = asset.meshes[0];
    if (source.primitives.size() != 1) return fail(err, "needs one mesh with one primitive");
    next.mesh = std::move(source.primitives[0]);
    next.skin.joints = std::move(source.primitiveJoints[0]);
    next.skin.weights = std::move(source.primitiveWeights[0]);
    next.shapes = std::move(source.primitiveTargets[0]);
    next.shapeNames = source.targetNames;
    const std::size_t n = next.mesh.vertexCount();
    if (n == 0 || next.skin.joints.size() != n * 4 || next.skin.weights.size() != n * 4) return fail(err, "vertices without skin weights");
    for (const std::uint8_t j : next.skin.joints)
        if (j >= jointCount) return fail(err, "weight for a joint that does not exist");
    for (std::size_t v = 0; v < n; ++v) {
        float sum = 0.f;
        for (std::size_t k = 0; k < 4; ++k) sum += next.skin.weights[v * 4 + k];
        if (!(std::fabs(sum - 1.f) < 0.01f)) return fail(err, "skin weights must add up to 1");
    }
    const io::Json& levels = source.extras.at("levels");
    if (!levels.isArray() || levels.arr.empty()) return fail(err, "no levels of detail");
    for (const io::Json& l : levels.arr) {
        HumanLevel level;
        level.name = l.at("name").asString();
        if (l.at("parts").isArray())
            for (const io::Json& p : l.at("parts").arr) {
                HumanPart part;
                part.piece = p.at("piece").asString();
                part.material = p.at("material").asInt(-1);
                part.first = p.at("first").asInt(-1);
                part.count = p.at("count").asInt(-1);
                if (p.at("hiddenBy").isArray())
                    for (const io::Json& by : p.at("hiddenBy").arr) part.hiddenBy.push_back(by.asString());
                if (part.piece.empty() || part.material < 0 || part.material >= static_cast<int>(asset.materials.size()) || part.first < 0 || part.count <= 0 ||
                    part.first % 3 != 0 || part.count % 3 != 0 ||
                    static_cast<std::size_t>(part.first) + static_cast<std::size_t>(part.count) > next.mesh.indices.size())
                    return fail(err, "level \"" + level.name + "\" has an invalid part");
                level.triangles += part.count / 3;
                level.parts.push_back(std::move(part));
            }
        if (level.parts.empty()) return fail(err, "level \"" + level.name + "\" is empty");
        if (!next.levels.empty() && level.triangles > next.levels.back().triangles) return fail(err, "levels must be sorted from fine to coarse");
        next.levels.push_back(std::move(level));
    }
    for (const io::GltfMaterial& m : asset.materials) {
        HumanMaterial material{m.name, {m.baseColorFactor.x, m.baseColorFactor.y, m.baseColorFactor.z}, m.roughnessFactor, -1, m.alphaMode == 1 ? m.alphaCutoff : 0.f};
        if (m.baseColorTexture >= 0 && m.baseColorTexture < static_cast<int>(asset.textures.size())) {
            const int image = asset.textures[static_cast<std::size_t>(m.baseColorTexture)].source;
            if (image < 0 || image >= static_cast<int>(asset.images.size()) || !asset.images[static_cast<std::size_t>(image)].decoded)
                return fail(err, "picture of material \"" + m.name + "\" cannot be read");
            material.image = image;
        }
        next.materials.push_back(std::move(material));
    }
    next.images = std::move(asset.images);

    // --- vertices that differ only in their UVs share one normal ---
    std::map<std::array<float, 3>, std::uint32_t> at;
    next.sharedPoint.resize(n);
    for (std::size_t v = 0; v < n; ++v) {
        const float* p = &next.mesh.vertices[v * fuhgl::render::MeshData::kFloatsPerVertex];
        next.sharedPoint[v] = at.emplace(std::array<float, 3>{p[0], p[1], p[2]}, static_cast<std::uint32_t>(v)).first->second;
    }

    // --- what the body shapes do to the joints ---
    const int bodyShapes = asset.extras.at("bodyShapes").asInt(0);
    if (bodyShapes < 0 || bodyShapes > static_cast<int>(next.shapes.size())) return fail(err, "invalid number of body shapes");
    next.bodyShapes = static_cast<std::size_t>(bodyShapes);
    for (std::size_t s = 0; s < next.bodyShapes; ++s) {
        const io::Json& moved = asset.extras.at("jointShapes").at(next.shapeNames[s]);
        if (!moved.isArray() || moved.arr.size() != jointCount) return fail(err, "shape \"" + next.shapeNames[s] + "\" has no joints");
        std::vector<Vec3> deltas(jointCount);
        for (std::size_t j = 0; j < jointCount; ++j)
            if (!readVec3(moved.arr[j], deltas[j])) return fail(err, "shape \"" + next.shapeNames[s] + "\" has an invalid joint");
        next.jointShapes.push_back(std::move(deltas));
    }
    out = std::move(next);
    return true;
}

bool shapeHuman(const HumanBase& base, const std::map<std::string, float>& weights, HumanShape& out, std::string* err) {
    std::vector<float> list(base.shapes.size(), 0.f);
    for (const auto& [name, weight] : weights) {
        const int at = base.shape(name);
        if (at < 0) return fail(err, "unknown shape \"" + name + "\"");
        if (!(weight >= -1.f && weight <= 2.f)) return fail(err, "weight of \"" + name + "\" must be in -1..2");
        list[static_cast<std::size_t>(at)] = weight;
    }
    HumanShape next{base.mesh, base.joints};
    if (!io::applyMorphTargets(next.mesh, base.shapes, list)) return fail(err, "shapes do not fit the mesh");
    bool moved = false, given = true;
    for (std::size_t s = 0; s < list.size(); ++s)
        if (list[s] != 0.f) { moved = true; given = given && !base.shapes[s].normals.empty(); }
    if (moved && !given && !base.levels.empty()) computeNormals(base, next.mesh);
    for (std::size_t s = 0; s < base.bodyShapes; ++s)
        if (list[s] != 0.f)
            for (std::size_t j = 0; j < next.joints.size(); ++j) next.joints[j] = next.joints[j] + base.jointShapes[s][j] * list[s];
    out = std::move(next);
    return true;
}

bool buildHumanFigure(const HumanBase& base, const std::map<std::string, float>& weights, const std::vector<std::string>& pieces,
                      int finest, HumanFigure& out, std::string* err) {
    if (finest < 0 || finest >= static_cast<int>(base.levels.size())) return fail(err, "no such level of detail");
    for (const std::string& piece : pieces) if (!base.hasPiece(piece)) return fail(err, "unknown piece \"" + piece + "\"");
    HumanShape shaped;
    if (!shapeHuman(base, weights, shaped, err)) return false;
    const auto worn = [&](const std::string& piece) { return std::find(pieces.begin(), pieces.end(), piece) != pieces.end(); };
    HumanFigure next;
    next.joints = std::move(shaped.joints);
    constexpr std::size_t stride = fuhgl::render::MeshData::kFloatsPerVertex;
    constexpr std::uint32_t none = 0xffffffffu;
    std::vector<std::uint32_t> place(base.mesh.vertexCount(), none), source;
    for (std::size_t l = static_cast<std::size_t>(finest); l < base.levels.size(); ++l) {
        HumanLevel level;
        level.name = base.levels[l].name;
        for (const HumanPart& part : base.levels[l].parts) {
            if (part.piece != "skin" && part.piece != "eyes" && part.piece != "mouth" && !worn(part.piece)) continue;
            if (std::any_of(part.hiddenBy.begin(), part.hiddenBy.end(), worn)) continue;
            const int first = static_cast<int>(next.mesh.indices.size());
            for (int i = part.first; i < part.first + part.count; ++i) {
                const std::uint32_t v = base.mesh.indices[static_cast<std::size_t>(i)];
                if (place[v] == none) { place[v] = static_cast<std::uint32_t>(source.size()); source.push_back(v); }
                next.mesh.indices.push_back(place[v]);
            }
            level.triangles += part.count / 3;
            // the skin comes in many patches: those left become one draw call
            if (!level.parts.empty() && level.parts.back().piece == part.piece && level.parts.back().material == part.material)
                level.parts.back().count += part.count;
            else
                level.parts.push_back({part.material, first, part.count, part.piece, {}});
        }
        next.levels.push_back(std::move(level));
    }
    for (const std::uint32_t v : source) {
        next.mesh.vertices.insert(next.mesh.vertices.end(), shaped.mesh.vertices.begin() + static_cast<std::ptrdiff_t>(v * stride),
                                  shaped.mesh.vertices.begin() + static_cast<std::ptrdiff_t>((v + 1) * stride));
        for (std::size_t k = 0; k < 4; ++k) {
            next.skin.joints.push_back(base.skin.joints[v * 4 + k]);
            next.skin.weights.push_back(base.skin.weights[v * 4 + k]);
        }
    }
    for (std::size_t s = base.bodyShapes; s < base.shapes.size(); ++s) {
        next.expressionNames.push_back(base.shapeNames[s]);
        io::GltfMorphTarget target;
        for (const std::uint32_t v : source)
            for (std::size_t c = 0; c < 3; ++c) target.positions.push_back(base.shapes[s].positions.empty() ? 0.f : base.shapes[s].positions[v * 3 + c]);
        next.expressions.push_back(std::move(target));
    }
    out = std::move(next);
    return true;
}

void humanPalette(const HumanBase& base, const std::vector<Vec3>& joints, const std::vector<Quat>& rotations,
                  std::vector<Mat4>& palette, const Vec3& offset) {
    const std::size_t n = std::min(joints.size(), base.parents.size());
    palette.resize(n);
    std::vector<Mat4> world(n);
    for (std::size_t j = 0; j < n; ++j) {
        const int parent = base.parents[j];
        const Vec3 at = parent >= 0 ? joints[j] - joints[static_cast<std::size_t>(parent)] : joints[j] + offset;
        const Mat4 local = translate(at) * toMat4(j < rotations.size() ? rotations[j] : Quat{});
        world[j] = parent >= 0 ? world[static_cast<std::size_t>(parent)] * local : local;
        palette[j] = world[j] * translate(joints[j] * -1.f);
    }
}

int selectHumanLevel(const HumanBase& base, HumanQuality quality, float distance) {
    static constexpr std::array<float, 4> limits{3.f, 10.f, 25.f, 60.f}; // metres up to which a level is used
    int level = quality == HumanQuality::High ? 0 : quality == HumanQuality::Medium ? 1 : 2;
    for (std::size_t i = 0; i < limits.size(); ++i)
        if (!(distance <= limits[i])) level = std::max(level, static_cast<int>(i) + 1);
    return std::clamp(level, 0, std::max(0, static_cast<int>(base.levels.size()) - 1));
}

} // namespace fuhglgraphics::character
