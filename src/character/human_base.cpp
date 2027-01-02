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
} // namespace

int HumanBase::joint(const std::string& name) const { return indexOf(jointNames, name); }
int HumanBase::shape(const std::string& name) const { return indexOf(shapeNames, name); }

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

    // --- vertices (shared by all levels) and the index list of each level ---
    for (const io::GltfMesh& mesh : asset.meshes) {
        HumanLevel level;
        level.name = mesh.name.rfind("human_", 0) == 0 ? mesh.name.substr(6) : mesh.name;
        for (std::size_t p = 0; p < mesh.primitives.size(); ++p) {
            const fuhgl::render::MeshData& data = mesh.primitives[p];
            if (next.mesh.vertices.empty()) {
                const std::size_t n = data.vertexCount();
                next.mesh.vertices = data.vertices;
                next.skin.joints = mesh.primitiveJoints[p];
                next.skin.weights = mesh.primitiveWeights[p];
                if (n == 0 || next.skin.joints.size() != n * 4 || next.skin.weights.size() != n * 4) return fail(err, "vertices without skin weights");
                for (const std::uint8_t j : next.skin.joints)
                    if (j >= jointCount) return fail(err, "weight for a joint that does not exist");
                for (std::size_t v = 0; v < n; ++v) {
                    float sum = 0.f;
                    for (std::size_t k = 0; k < 4; ++k) sum += next.skin.weights[v * 4 + k];
                    if (!(std::fabs(sum - 1.f) < 0.01f)) return fail(err, "skin weights must add up to 1");
                }
                next.shapes = mesh.primitiveTargets[p];
                next.shapeNames = mesh.targetNames;
            } else if (data.vertices != next.mesh.vertices) {
                return fail(err, "level \"" + level.name + "\" has its own vertices; all levels must share them");
            }
            HumanPart part;
            part.material = mesh.primitiveMaterials[p];
            if (part.material < 0 || part.material >= static_cast<int>(asset.materials.size())) return fail(err, "part without material");
            part.first = static_cast<int>(next.mesh.indices.size());
            part.count = static_cast<int>(data.indices.size());
            next.mesh.indices.insert(next.mesh.indices.end(), data.indices.begin(), data.indices.end());
            level.triangles += part.count / 3;
            level.parts.push_back(part);
        }
        if (level.parts.empty()) return fail(err, "level \"" + level.name + "\" is empty");
        if (!next.levels.empty() && level.triangles > next.levels.back().triangles) return fail(err, "levels must be sorted from fine to coarse");
        next.levels.push_back(std::move(level));
    }
    for (const io::GltfMaterial& m : asset.materials) {
        HumanMaterial material{m.name, {m.baseColorFactor.x, m.baseColorFactor.y, m.baseColorFactor.z}, m.roughnessFactor, -1};
        if (m.baseColorTexture >= 0 && m.baseColorTexture < static_cast<int>(asset.textures.size())) {
            const int image = asset.textures[static_cast<std::size_t>(m.baseColorTexture)].source;
            if (image < 0 || image >= static_cast<int>(asset.images.size()) || !asset.images[static_cast<std::size_t>(image)].decoded)
                return fail(err, "picture of material \"" + m.name + "\" cannot be read");
            material.image = image;
        }
        next.materials.push_back(std::move(material));
    }
    next.images = std::move(asset.images);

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
    for (std::size_t s = 0; s < base.bodyShapes; ++s)
        if (list[s] != 0.f)
            for (std::size_t j = 0; j < next.joints.size(); ++j) next.joints[j] = next.joints[j] + base.jointShapes[s][j] * list[s];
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
