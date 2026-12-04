// G32 rigging: skeleton graph -> joint hierarchy + inverse bind matrices, skin weights from
// the nearest primitives, joint rotations from positional poses (bone shortest-arc), baked
// gait clips and a skinned/animated glTF (.glb) writer. Pure CPU, deterministic.

#include <fuhglgraphics/procedural/creature_rig.hpp>

#include <fuhglgraphics/io/json.hpp>

#include "creature_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>

namespace fuhglgraphics::procedural {

using fuhgl::math::Mat4;
using fuhgl::math::Quat;
using fuhgl::math::Vec3;
using namespace detail;

namespace {

/// @brief Shortest-arc rotation mapping direction a onto direction b.
Quat shortestArc(const Vec3& a, const Vec3& b) {
    const float la = fuhgl::math::length(a), lb = fuhgl::math::length(b);
    if (la < 1e-9f || lb < 1e-9f) return Quat{};
    const Vec3 u = a / la, v = b / lb;
    const float d = fuhgl::math::dot(u, v);
    if (d > 0.999999f) return Quat{};
    if (d < -0.999999f) { // opposite: any perpendicular axis
        Vec3 ax = fuhgl::math::cross(u, Vec3{1.f, 0.f, 0.f});
        if (fuhgl::math::length(ax) < 1e-4f) ax = fuhgl::math::cross(u, Vec3{0.f, 1.f, 0.f});
        return fuhgl::math::fromAxisAngle(fuhgl::math::kPi, ax);
    }
    const Vec3 c = fuhgl::math::cross(u, v);
    return fuhgl::math::normalize(Quat{c.x, c.y, c.z, 1.f + d});
}

/// @brief Bone chains across body parts (the bone of `parent` points at a child of `child`).
bool chainsTo(BodyPart parent, BodyPart child) {
    switch (parent) {
        case BodyPart::LegUpper: return child == BodyPart::LegLower;
        case BodyPart::LegLower: return child == BodyPart::Foot;
        case BodyPart::ArmUpper: return child == BodyPart::ArmLower;
        case BodyPart::ArmLower: return child == BodyPart::Hand;
        case BodyPart::Neck: return child == BodyPart::Head;
        default: return false;
    }
}

Mat4 trs(const Vec3& t, const Quat& r) {
    return fuhgl::math::translate(t) * fuhgl::math::toMat4(r);
}

} // namespace

CreatureRig buildRig(const Skeleton& skel) {
    CreatureRig rig;
    const int n = skel.finalized() ? skel.jointCount() : static_cast<int>(skel.nodes.size());
    rig.names.resize(n);
    rig.parents.resize(n);
    rig.restPos.resize(n);
    rig.primaryChild.assign(n, -1);
    rig.inverseBind.resize(n);
    for (int i = 0; i < n; ++i) {
        rig.names[i] = skel.nodes[i].name;
        rig.parents[i] = skel.nodes[i].parent;
        rig.restPos[i] = skel.worldPos(i);
        rig.inverseBind[i] = fuhgl::math::translate(rig.restPos[i] * -1.f);
    }
    // primary child: the cross-part chain child (thigh -> shin -> foot, upper arm -> forearm
    // -> hand, neck -> head), else the longest same-part child (tail, spine, toes, horn tip);
    // the root and the head keep no bone (head features must not steer the skull)
    for (int i = 1; i < n; ++i) {
        const BodyPart pp = skel.nodes[i].part;
        if (pp == BodyPart::Head || pp == BodyPart::Eye || pp == BodyPart::Jaw) continue;
        float best = -1.f;
        int pick = -1;
        bool pickChain = false;
        for (int c = i + 1; c < n; ++c) {
            if (skel.nodes[c].parent != i) continue;
            const BodyPart cp = skel.nodes[c].part;
            const bool chain = chainsTo(pp, cp);
            if (!chain && cp != pp) continue;
            const float len = fuhgl::math::length(skel.nodes[c].offset);
            if ((chain && !pickChain) || ((chain == pickChain) && len > best)) {
                pick = c;
                best = len;
                pickChain = chain;
            }
        }
        rig.primaryChild[i] = pick;
    }
    return rig;
}

RigPose solveRigPose(const CreatureRig& rig, const std::vector<Vec3>& jp) {
    const int n = static_cast<int>(rig.jointCount());
    RigPose out;
    // poses may list every skeleton node (joints first): the joint prefix drives the rig
    out.pos = jp.size() >= static_cast<std::size_t>(n) ? std::vector<Vec3>(jp.begin(), jp.begin() + n) : rig.restPos;
    out.rot.assign(n, Quat{});
    for (int i = 0; i < n; ++i) {
        const int c = rig.primaryChild[i];
        const int p = rig.parents[i];
        if (c >= 0) out.rot[i] = shortestArc(rig.restPos[c] - rig.restPos[i], out.pos[c] - out.pos[i]);
        else if (p >= 0) out.rot[i] = out.rot[p];
    }
    return out;
}

std::vector<Mat4> rigPalette(const CreatureRig& rig, const RigPose& pose) {
    std::vector<Mat4> pal(rig.jointCount());
    for (std::size_t i = 0; i < pal.size(); ++i)
        pal[i] = trs(pose.pos[i], pose.rot[i]) * rig.inverseBind[i];
    return pal;
}

anim::SkinWeights computeSkinWeights(const fuhgl::render::MeshData& mesh, const Skeleton& skel,
                                     float blendWidth) {
    anim::SkinWeights sw;
    const std::size_t vc = mesh.vertices.size() / 11;
    sw.joints.assign(vc * 4, 0);
    sw.weights.assign(vc * 4, 0.f);
    const auto& prims = skel.prims();
    const int nj = skel.finalized() ? skel.jointCount() : static_cast<int>(skel.nodes.size());
    const float bw = std::fmax(1e-5f, blendWidth);
    std::vector<float> jd(static_cast<std::size_t>(nj));
    // joint-graph distances: only joints within 2 hops of the nearest joint may influence a
    // vertex — otherwise neighbouring limbs (left/right feet, arm vs. torso side) bleed into
    // each other and tear when the limbs separate
    std::vector<std::vector<int>> adj(static_cast<std::size_t>(nj));
    for (int j = 0; j < nj; ++j)
        if (skel.nodes[j].parent >= 0) {
            adj[j].push_back(skel.nodes[j].parent);
            adj[skel.nodes[j].parent].push_back(j);
        }
    std::vector<std::vector<char>> near2(static_cast<std::size_t>(nj), std::vector<char>(static_cast<std::size_t>(nj), 0));
    for (int j = 0; j < nj; ++j) {
        near2[j][j] = 1;
        for (int a : adj[j]) {
            near2[j][a] = 1;
            for (int b : adj[a]) near2[j][b] = 1;
        }
    }
    for (std::size_t v = 0; v < vc; ++v) {
        const Vec3 p{mesh.vertices[v * 11], mesh.vertices[v * 11 + 1], mesh.vertices[v * 11 + 2]};
        std::fill(jd.begin(), jd.end(), 1e9f);
        float dmin = 1e9f;
        for (const Skeleton::Prim& pr : prims) {
            if (pr.carve) continue;
            // ellipsoid -> its node; link capsule -> the parent's bone (the segment it rotates)
            const int j = pr.skinJoint >= 0 ? pr.skinJoint : (pr.capsule ? skel.nodes[pr.node].parent : pr.node);
            if (j < 0 || j >= nj) continue;
            const float d = primDistance(pr, p);
            jd[j] = std::fmin(jd[j], d);
            dmin = std::fmin(dmin, d);
        }
        // the 4 nearest joints (graph neighbourhood of the nearest), exponential falloff
        int jn = 0;
        for (int j = 1; j < nj; ++j)
            if (jd[j] < jd[jn]) jn = j;
        int best[4] = {-1, -1, -1, -1};
        for (int j = 0; j < nj; ++j) {
            if (jd[j] > dmin + 6.f * bw || !near2[jn][j]) continue;
            for (int k = 0; k < 4; ++k)
                if (best[k] < 0 || jd[j] < jd[best[k]]) {
                    for (int m = 3; m > k; --m) best[m] = best[m - 1];
                    best[k] = j;
                    break;
                }
        }
        float w[4] = {0.f, 0.f, 0.f, 0.f}, sum = 0.f;
        for (int k = 0; k < 4; ++k)
            if (best[k] >= 0) {
                w[k] = std::exp(-(jd[best[k]] - dmin) / bw);
                if (w[k] < 0.02f) w[k] = 0.f;
                sum += w[k];
            }
        for (int k = 0; k < 4; ++k) {
            sw.joints[v * 4 + k] = static_cast<std::uint8_t>(best[k] >= 0 && w[k] > 0.f ? best[k] : 0);
            sw.weights[v * 4 + k] = sum > 0.f ? w[k] / sum : (k == 0 ? 1.f : 0.f);
        }
    }
    return sw;
}

anim::AnimationClip bakeGaitClip(const Skeleton& skel, const CreatureRig& rig, const Gait& gait,
                                 int frames, const std::string& name, const TerrainFn& terrain) {
    anim::AnimationClip clip;
    clip.name = name;
    const int n = static_cast<int>(rig.jointCount());
    frames = std::max(2, frames);
    const float period = 1.f / std::fmax(1e-3f, gait.cycleHz);
    clip.duration = period;
    clip.channels.resize(n);
    for (int i = 0; i < n; ++i) clip.channels[i].nodeName = rig.names[i];
    for (int f = 0; f <= frames; ++f) {
        // the closing key repeats the first one so the loop is seamless
        const float t = period * static_cast<float>(f % frames) / frames;
        const RigPose rp = solveRigPose(rig, creatureGaitPose(skel, gait, t, terrain));
        for (int i = 0; i < n; ++i) {
            anim::TrsChannel& ch = clip.channels[i];
            const int p = rig.parents[i];
            Vec3 lt = rp.pos[i];
            Quat lr = rp.rot[i];
            if (p >= 0) {
                const Quat ip = fuhgl::math::inverse(rp.rot[p]);
                lt = ip * (rp.pos[i] - rp.pos[p]);
                lr = fuhgl::math::normalize(ip * rp.rot[i]);
            }
            // keep the quaternion hemisphere continuous for slerp
            if (!ch.rotations.empty() && fuhgl::math::dot(ch.rotations.back(), lr) < 0.f)
                lr = Quat{-lr.x, -lr.y, -lr.z, -lr.w};
            ch.times.push_back(period * static_cast<float>(f) / frames);
            ch.translations.push_back(lt);
            ch.rotations.push_back(lr);
        }
    }
    return clip;
}

RigPose sampleClipPose(const CreatureRig& rig, const anim::AnimationClip& clip, float time) {
    const int n = static_cast<int>(rig.jointCount());
    RigPose out;
    out.pos = rig.restPos;
    out.rot.assign(n, Quat{});
    std::map<std::string, const anim::TrsChannel*> byName;
    for (const anim::TrsChannel& ch : clip.channels) byName[ch.nodeName] = &ch;
    if (clip.duration > 0.f) time = std::fmod(std::fmax(0.f, time), clip.duration);
    for (int i = 0; i < n; ++i) {
        const int p = rig.parents[i];
        Vec3 lt = p >= 0 ? rig.restPos[i] - rig.restPos[p] : rig.restPos[i];
        Quat lr{};
        const auto it = byName.find(rig.names[i]);
        if (it != byName.end()) {
            Vec3 s{1.f, 1.f, 1.f};
            Vec3 t = lt;
            Quat r = lr;
            anim::sampleChannel(*it->second, time, t, r, s);
            if (!it->second->translations.empty()) lt = t;
            if (!it->second->rotations.empty()) lr = r;
        }
        if (p >= 0) {
            out.pos[i] = out.pos[p] + out.rot[p] * lt;
            out.rot[i] = fuhgl::math::normalize(out.rot[p] * lr);
        } else {
            out.pos[i] = lt;
            out.rot[i] = lr;
        }
    }
    return out;
}

// --- glTF export -------------------------------------------------------------------------

namespace {

using io::Json;

Json num(double d) { Json j; j.type = Json::Type::Number; j.number = d; return j; }
Json str(const std::string& s) { Json j; j.type = Json::Type::String; j.str = s; return j; }
Json arr(std::vector<Json> v) { Json j; j.type = Json::Type::Array; j.arr = std::move(v); return j; }
Json obj(std::map<std::string, Json> o) { Json j; j.type = Json::Type::Object; j.obj = std::move(o); return j; }

struct GlbWriter {
    std::vector<unsigned char> bin;
    std::vector<Json> views, accessors;

    int view(const void* data, std::size_t bytes, int target = 0) {
        while (bin.size() % 4 != 0) bin.push_back(0);
        const std::size_t off = bin.size();
        const auto* b = static_cast<const unsigned char*>(data);
        bin.insert(bin.end(), b, b + bytes);
        std::map<std::string, Json> v{{"buffer", num(0)}, {"byteOffset", num(static_cast<double>(off))},
                                      {"byteLength", num(static_cast<double>(bytes))}};
        if (target) v["target"] = num(target);
        views.push_back(obj(std::move(v)));
        return static_cast<int>(views.size()) - 1;
    }
    int accessor(int bv, int compType, std::size_t count, const char* type,
                 const std::vector<float>* mn = nullptr, const std::vector<float>* mx = nullptr) {
        std::map<std::string, Json> a{{"bufferView", num(bv)}, {"componentType", num(compType)},
                                      {"count", num(static_cast<double>(count))}, {"type", str(type)}};
        if (mn && mx) {
            std::vector<Json> a0, a1;
            for (float f : *mn) a0.push_back(num(f));
            for (float f : *mx) a1.push_back(num(f));
            a["min"] = arr(a0);
            a["max"] = arr(a1);
        }
        accessors.push_back(obj(std::move(a)));
        return static_cast<int>(accessors.size()) - 1;
    }
    int floats(const std::vector<float>& d, const char* type, int comps, int target = 0, bool minmax = false) {
        const int bv = view(d.data(), d.size() * sizeof(float), target);
        const std::size_t count = d.size() / comps;
        if (!minmax) return accessor(bv, 5126, count, type);
        std::vector<float> mn(comps, 1e30f), mx(comps, -1e30f);
        for (std::size_t i = 0; i < count; ++i)
            for (int c = 0; c < comps; ++c) {
                mn[c] = std::fmin(mn[c], d[i * comps + c]);
                mx[c] = std::fmax(mx[c], d[i * comps + c]);
            }
        return accessor(bv, 5126, count, type, &mn, &mx);
    }
};

} // namespace

bool exportRiggedGlb(const std::string& path, const fuhgl::render::MeshData& mesh,
                     const anim::SkinWeights& skin, const CreatureRig& rig,
                     const std::vector<anim::AnimationClip>& clips,
                     const RigExportMaterial& material, std::string* err) {
    const std::size_t vc = mesh.vertices.size() / 11;
    const int nj = static_cast<int>(rig.jointCount());
    if (vc == 0 || nj == 0 || nj > 256 || skin.joints.size() < vc * 4 || skin.weights.size() < vc * 4) {
        if (err) *err = "exportRiggedGlb: empty mesh/rig or skin weights do not match the mesh";
        return false;
    }
    GlbWriter w;
    // vertex attributes (de-interleaved, glTF-friendly)
    std::vector<float> pos(vc * 3), nrm(vc * 3), col(vc * 4), uv(vc * 2);
    for (std::size_t i = 0; i < vc; ++i) {
        const float* v = &mesh.vertices[i * 11];
        for (int k = 0; k < 3; ++k) {
            pos[i * 3 + k] = v[k];
            nrm[i * 3 + k] = v[3 + k];
            col[i * 4 + k] = clamp01(v[6 + k]);
        }
        col[i * 4 + 3] = 1.f;
        uv[i * 2] = v[9];
        uv[i * 2 + 1] = v[10];
    }
    const int aPos = w.floats(pos, "VEC3", 3, 34962, true);
    const int aNrm = w.floats(nrm, "VEC3", 3, 34962);
    const int aCol = w.floats(col, "VEC4", 4, 34962);
    const int aUv = w.floats(uv, "VEC2", 2, 34962);
    const int bvJ = w.view(skin.joints.data(), vc * 4, 34962);
    const int aJ = w.accessor(bvJ, 5121, vc, "VEC4");
    const int aW = w.floats(std::vector<float>(skin.weights.begin(), skin.weights.begin() + vc * 4), "VEC4", 4, 34962);
    std::vector<std::uint32_t> idx(mesh.indices.begin(), mesh.indices.end());
    const int bvI = w.view(idx.data(), idx.size() * sizeof(std::uint32_t), 34963);
    const int aI = w.accessor(bvI, 5125, idx.size(), "SCALAR");
    // inverse bind matrices (column-major mat4)
    std::vector<float> ibm(static_cast<std::size_t>(nj) * 16);
    for (int j = 0; j < nj; ++j) std::memcpy(&ibm[static_cast<std::size_t>(j) * 16], rig.inverseBind[j].m, 16 * sizeof(float));
    const int aIbm = w.floats(ibm, "MAT4", 16);

    // nodes: 0 = mesh node, 1 = rig root container, 2.. = joints (joint j -> node j + 2)
    std::vector<Json> nodes;
    nodes.push_back(obj({{"name", str("mesh")}, {"mesh", num(0)}, {"skin", num(0)}}));
    std::vector<Json> rootKids;
    for (int j = 0; j < nj; ++j)
        if (rig.parents[j] < 0) rootKids.push_back(num(j + 2));
    nodes.push_back(obj({{"name", str("rig")}, {"children", arr(rootKids)}}));
    for (int j = 0; j < nj; ++j) {
        const int p = rig.parents[j];
        const Vec3 t = p >= 0 ? rig.restPos[j] - rig.restPos[p] : rig.restPos[j];
        std::map<std::string, Json> nd{{"name", str(rig.names[j])},
                                       {"translation", arr({num(t.x), num(t.y), num(t.z)})}};
        std::vector<Json> kids;
        for (int c = 0; c < nj; ++c)
            if (rig.parents[c] == j) kids.push_back(num(c + 2));
        if (!kids.empty()) nd["children"] = arr(kids);
        nodes.push_back(obj(std::move(nd)));
    }
    std::vector<Json> jointList;
    for (int j = 0; j < nj; ++j) jointList.push_back(num(j + 2));

    // animations: one sampler per channel path
    std::vector<Json> anims;
    std::map<std::string, int> jointByName;
    for (int j = 0; j < nj; ++j) jointByName[rig.names[j]] = j;
    for (const anim::AnimationClip& clip : clips) {
        std::vector<Json> samplers, channels;
        for (const anim::TrsChannel& ch : clip.channels) {
            const auto it = jointByName.find(ch.nodeName);
            if (it == jointByName.end() || ch.times.empty()) continue;
            std::vector<float> times(ch.times);
            const int aT = w.floats(times, "SCALAR", 1, 0, true);
            const auto addPath = [&](const std::vector<float>& vals, const char* type, int comps, const char* pathName) {
                const int aV = w.floats(vals, type, comps);
                samplers.push_back(obj({{"input", num(aT)}, {"output", num(aV)}, {"interpolation", str("LINEAR")}}));
                channels.push_back(obj({{"sampler", num(static_cast<double>(samplers.size() - 1))},
                                        {"target", obj({{"node", num(it->second + 2)}, {"path", str(pathName)}})}}));
            };
            if (ch.translations.size() == ch.times.size()) {
                std::vector<float> v;
                for (const Vec3& t : ch.translations) { v.push_back(t.x); v.push_back(t.y); v.push_back(t.z); }
                addPath(v, "VEC3", 3, "translation");
            }
            if (ch.rotations.size() == ch.times.size()) {
                std::vector<float> v;
                for (const Quat& q : ch.rotations) { v.push_back(q.x); v.push_back(q.y); v.push_back(q.z); v.push_back(q.w); }
                addPath(v, "VEC4", 4, "rotation");
            }
        }
        if (!channels.empty())
            anims.push_back(obj({{"name", str(clip.name)}, {"samplers", arr(samplers)}, {"channels", arr(channels)}}));
    }

    const Vec3& bc = material.baseColor;
    std::map<std::string, Json> root{
        {"asset", obj({{"version", str("2.0")}, {"generator", str("fuhglgraphics procedural::exportRiggedGlb")}})},
        {"scene", num(0)},
        {"scenes", arr({obj({{"nodes", arr({num(0), num(1)})}})})},
        {"nodes", arr(nodes)},
        {"meshes", arr({obj({{"name", str("creature")},
                             {"primitives", arr({obj({{"attributes", obj({{"POSITION", num(aPos)}, {"NORMAL", num(aNrm)},
                                                                          {"COLOR_0", num(aCol)}, {"TEXCOORD_0", num(aUv)},
                                                                          {"JOINTS_0", num(aJ)}, {"WEIGHTS_0", num(aW)}})},
                                                      {"indices", num(aI)}, {"material", num(0)}})})}})})},
        {"materials", arr({obj({{"name", str("skin")},
                                {"pbrMetallicRoughness", obj({{"baseColorFactor", arr({num(bc.x), num(bc.y), num(bc.z), num(1.0)})},
                                                              {"metallicFactor", num(material.metallic)},
                                                              {"roughnessFactor", num(material.roughness)}})}})})},
        {"skins", arr({obj({{"name", str("rig")}, {"joints", arr(jointList)}, {"inverseBindMatrices", num(aIbm)},
                            {"skeleton", num(1)}})})},
        {"accessors", arr(w.accessors)},
        {"bufferViews", arr(w.views)},
    };
    if (!anims.empty()) root["animations"] = arr(anims);
    while (w.bin.size() % 4 != 0) w.bin.push_back(0);
    root["buffers"] = arr({obj({{"byteLength", num(static_cast<double>(w.bin.size()))}})});

    std::string js = io::writeJson(obj(std::move(root)), 0);
    while (js.size() % 4 != 0) js.push_back(' ');
    const std::uint32_t total = 12 + 8 + static_cast<std::uint32_t>(js.size()) + 8 + static_cast<std::uint32_t>(w.bin.size());
    std::vector<unsigned char> out;
    out.reserve(total);
    const auto put32 = [&out](std::uint32_t v) {
        unsigned char b[4];
        std::memcpy(b, &v, 4);
        out.insert(out.end(), b, b + 4);
    };
    put32(0x46546C67u); // "glTF"
    put32(2u);
    put32(total);
    put32(static_cast<std::uint32_t>(js.size()));
    put32(0x4E4F534Au); // "JSON"
    out.insert(out.end(), js.begin(), js.end());
    put32(static_cast<std::uint32_t>(w.bin.size()));
    put32(0x004E4942u); // "BIN\0"
    out.insert(out.end(), w.bin.begin(), w.bin.end());
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) {
        if (err) *err = "cannot write " + path;
        return false;
    }
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!f) {
        if (err) *err = "write failed " + path;
        return false;
    }
    return true;
}

} // namespace fuhglgraphics::procedural
