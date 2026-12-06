// Character pipeline, step 2: dual quaternion skinning + pose-space deformation. GLSL
// shaders (driver compute pass, skinning vertex shader) and their exact CPU models.

#include "fuhglgraphics/shader/embedded_shaders.hpp"
#include <fuhglgraphics/character/character_skinning.hpp>

#include "character_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fuhglgraphics::character {

using fuhgl::math::Quat;
using fuhgl::math::Vec3;
using fuhgl::math::Vec4;

namespace {

// --- shader-identical dual quaternion math ----------------------------------------------

Vec3 qv(const Quat& q) { return {q.x, q.y, q.z}; }

/// @brief Rotates v by unit quaternion r: v + 2 r.xyz x (r.xyz x v + r.w v).
Vec3 qRotate(const Quat& r, const Vec3& v) {
    const Vec3 u = qv(r);
    return v + fuhgl::math::cross(u, fuhgl::math::cross(u, v) + v * r.w) * 2.f;
}

/// @brief Applies a unit dual quaternion to a point.
Vec3 dqTransform(const Quat& r, const Quat& d, const Vec3& p) {
    const Vec3 u = qv(r), du = qv(d);
    return qRotate(r, p) + (du * r.w - u * d.w + fuhgl::math::cross(u, du)) * 2.f;
}

float smoothstepF(float e0, float e1, float x) { return fuhgl::math::smoothstep(e0, e1, x); }

Vec4 orthoTangent(const Vec3& t, float w, const Vec3& n) {
    Vec3 tv = t - n * fuhgl::math::dot(n, t);
    float l = fuhgl::math::length(tv);
    if (l < 1e-6f) {
        tv = fuhgl::math::cross(n, std::fabs(n.y) < 0.9f ? Vec3{0.f, 1.f, 0.f} : Vec3{1.f, 0.f, 0.f});
        l = fuhgl::math::length(tv);
    }
    tv = tv / l;
    return {tv.x, tv.y, tv.z, w < 0.f ? -1.f : 1.f};
}

Vec3 safeNormalize(const Vec3& v) {
    const float l = fuhgl::math::length(v);
    return l > 1e-10f ? v / l : Vec3{0.f, 1.f, 0.f};
}

float lo16(std::uint32_t u) { return halfToFloat(static_cast<std::uint16_t>(u & 0xFFFFu)); }
float hi16(std::uint32_t u) { return halfToFloat(static_cast<std::uint16_t>(u >> 16)); }

} // namespace

// --- pose drivers -----------------------------------------------------------------------

void evaluatePoseDrivers(const std::vector<PoseDriver>& drivers, const SkeletonData& sk,
                         const std::vector<DualQuat>& dq, std::vector<float>& weights) {
    weights.assign(drivers.size(), 0.f);
    for (std::size_t i = 0; i < drivers.size(); ++i) {
        const PoseDriver& d = drivers[i];
        if (d.joint < 0 || static_cast<std::size_t>(d.joint) >= sk.jointCount()) continue;
        const std::size_t j = static_cast<std::size_t>(d.joint);
        const int c = sk.primaryChild[j];
        if (c < 0 || j >= dq.size() || static_cast<std::size_t>(c) >= dq.size()) continue;
        const Vec3 pj = dqTransform(dq[j].real, dq[j].dual, sk.bindPos[j]);
        const Vec3 pc = dqTransform(dq[static_cast<std::size_t>(c)].real, dq[static_cast<std::size_t>(c)].dual,
                                    sk.bindPos[static_cast<std::size_t>(c)]);
        Vec3 bone = pc - pj;
        const int p = sk.parent[j];
        if (p >= 0) bone = qRotate(fuhgl::math::conjugate(dq[static_cast<std::size_t>(p)].real), bone);
        const float x = fuhgl::math::dot(safeNormalize(bone), d.poseDir);
        weights[i] = smoothstepF(d.dotStart, d.dotFull, x);
    }
}

void applyDriverWeights(const std::vector<PoseDriver>& drivers, const std::vector<float>& dw,
                        std::vector<float>& morphWeights) {
    for (std::size_t i = 0; i < drivers.size() && i < dw.size(); ++i)
        if (drivers[i].target < morphWeights.size()) morphWeights[drivers[i].target] = dw[i];
}

void driverPose(const SkeletonData& sk, const PoseDriver& d, float fraction, JointPose& out) {
    const std::size_t n = sk.jointCount();
    out.pos.assign(n, Vec3{0.f, 0.f, 0.f});
    out.rot.assign(n, Quat{});
    const Quat local = fuhgl::math::slerp(Quat{}, d.localRotation, fuhgl::math::clamp(fraction, 0.f, 1.f));
    for (std::size_t i = 0; i < n; ++i) {
        const int p = sk.parent[i];
        const Quat lr = static_cast<int>(i) == d.joint ? local : Quat{};
        if (p < 0) {
            out.pos[i] = sk.bindPos[i];
            out.rot[i] = lr;
        } else {
            const std::size_t pp = static_cast<std::size_t>(p);
            out.pos[i] = out.pos[pp] + out.rot[pp] * sk.bindLocal[i];
            out.rot[i] = fuhgl::math::normalize(out.rot[pp] * lr);
        }
    }
}

std::vector<std::uint32_t> packPoseDriversForGpu(const std::vector<PoseDriver>& drivers, const SkeletonData& sk) {
    std::vector<std::uint32_t> b(drivers.size() * 16u, 0u);
    const auto f = [](float v) {
        std::uint32_t u;
        std::memcpy(&u, &v, 4);
        return u;
    };
    for (std::size_t i = 0; i < drivers.size(); ++i) {
        const PoseDriver& d = drivers[i];
        std::uint32_t* o = &b[i * 16u];
        const bool ok = d.joint >= 0 && static_cast<std::size_t>(d.joint) < sk.jointCount();
        const std::size_t j = ok ? static_cast<std::size_t>(d.joint) : 0u;
        const int c = ok ? sk.primaryChild[j] : -1;
        const int p = ok ? sk.parent[j] : -1;
        o[0] = static_cast<std::uint32_t>(j);
        o[1] = c >= 0 ? static_cast<std::uint32_t>(c) : 0xFFFFFFFFu;
        o[2] = p >= 0 ? static_cast<std::uint32_t>(p) : 0xFFFFFFFFu;
        o[3] = static_cast<std::uint32_t>(i);
        const Vec3 bj = ok ? sk.bindPos[j] : Vec3{0.f, 0.f, 0.f};
        const Vec3 bc = c >= 0 ? sk.bindPos[static_cast<std::size_t>(c)] : bj;
        o[4] = f(bj.x); o[5] = f(bj.y); o[6] = f(bj.z); o[7] = f(d.dotFull);
        o[8] = f(bc.x); o[9] = f(bc.y); o[10] = f(bc.z); o[11] = 0u;
        o[12] = f(d.poseDir.x); o[13] = f(d.poseDir.y); o[14] = f(d.poseDir.z); o[15] = f(d.dotStart);
    }
    return b;
}

const char* poseDriverComputeShaderGlsl() {
    return shader::embeddedSource("character/pose_driver.comp");
}

// --- correctives ------------------------------------------------------------------------

GpuCorrectiveBuffers packCorrectivesForGpu(const CharacterAsset& a, std::size_t lod) {
    GpuCorrectiveBuffers b;
    if (lod >= a.lods.size()) return b;
    b.vertexCount = a.lods[lod].mesh.vertexCount;
    b.slotCount = static_cast<std::uint32_t>(a.poseDrivers.size());
    std::vector<int> slots(a.morphTargets.size(), -1);
    for (std::size_t i = 0; i < a.poseDrivers.size(); ++i)
        if (a.poseDrivers[i].target < slots.size()) slots[a.poseDrivers[i].target] = static_cast<int>(i);
    detail::packVertexMajor(a.lods[lod], slots, b.vertexRange, b.entries);
    return b;
}

GpuMorphBuffers packBodyMorphsForGpu(const CharacterAsset& a, std::size_t lod) {
    GpuMorphBuffers b;
    if (lod >= a.lods.size()) return b;
    b = packMorphsForGpu(a.lods[lod], 0u); // base vertex stream only
    b.targetCount = static_cast<std::uint32_t>(a.morphTargets.size());
    std::vector<int> slots(a.morphTargets.size(), -1);
    for (std::size_t t = 0; t < a.morphTargets.size(); ++t)
        if (a.morphTargets[t].category != MorphCategory::Corrective) slots[t] = static_cast<int>(t);
    detail::packVertexMajor(a.lods[lod], slots, b.vertexRange, b.entries);
    return b;
}

// --- skinning ---------------------------------------------------------------------------

std::vector<SkinVertex> packSkinVertices(const MeshStreams& m) {
    std::vector<SkinVertex> out(m.vertexCount);
    for (std::uint32_t v = 0; v < m.vertexCount; ++v) {
        SkinVertex& s = out[v];
        s.u = m.uv[v].x;
        s.v = m.uv[v].y;
        s.color = m.color[v];
        for (int k = 0; k < 4; ++k) {
            s.joints[k] = m.skin[v].joint[static_cast<std::size_t>(k)];
            s.weights[k] = m.skin[v].weight[static_cast<std::size_t>(k)];
        }
        s.region = static_cast<std::uint8_t>(m.region[v]);
        s.material = m.material[v];
    }
    return out;
}

DualQuat blendDualQuat(const SkinInfluence& s, const std::vector<DualQuat>& dq) {
    const std::size_t j0 = s.joint[0] < dq.size() ? s.joint[0] : 0u;
    const Quat r0 = dq.empty() ? Quat{} : dq[j0].real;
    float br[4] = {0.f, 0.f, 0.f, 0.f}, bd[4] = {0.f, 0.f, 0.f, 0.f};
    for (int k = 0; k < 4; ++k) {
        const std::size_t j = s.joint[static_cast<std::size_t>(k)];
        if (j >= dq.size()) continue;
        float w = s.weightF(k);
        if (w == 0.f) continue;
        const DualQuat& q = dq[j];
        if (fuhgl::math::dot(q.real, r0) < 0.f) w = -w; // shortest path (antipodality)
        br[0] += w * q.real.x; br[1] += w * q.real.y; br[2] += w * q.real.z; br[3] += w * q.real.w;
        bd[0] += w * q.dual.x; bd[1] += w * q.dual.y; bd[2] += w * q.dual.z; bd[3] += w * q.dual.w;
    }
    const float len = std::sqrt(br[0] * br[0] + br[1] * br[1] + br[2] * br[2] + br[3] * br[3]);
    DualQuat o;
    if (len < 1e-10f) return o;
    const float inv = 1.f / len;
    o.real = Quat{br[0] * inv, br[1] * inv, br[2] * inv, br[3] * inv};
    o.dual = Quat{bd[0] * inv, bd[1] * inv, bd[2] * inv, bd[3] * inv};
    return o;
}

void emulateSkinVertexShader(const MeshStreams& m, const MorphedMesh& in, const GpuCorrectiveBuffers* cb,
                             const std::vector<float>& cw, const std::vector<DualQuat>& dq, std::uint32_t flags,
                             MorphedMesh& out) {
    const std::uint32_t n = std::min(m.vertexCount, in.vertexCount);
    out.resize(n);
    for (std::uint32_t v = 0; v < n; ++v) {
        Vec3 p{in.px[v], in.py[v], in.pz[v]}, nn{in.nx[v], in.ny[v], in.nz[v]};
        const Vec4& t4 = in.tangent[v];
        Vec3 t{t4.x, t4.y, t4.z};
        if ((flags & SkinPsd) && cb && cb->vertexCount == n) {
            const std::uint32_t off = cb->vertexRange[v * 2u], cnt = cb->vertexRange[v * 2u + 1u];
            for (std::uint32_t k = off; k < off + cnt; ++k) {
                const std::uint32_t* e = &cb->entries[static_cast<std::size_t>(k) * 4u];
                const float w = e[3] < cw.size() ? cw[e[3]] : 0.f;
                if (w == 0.f) continue;
                p += Vec3{lo16(e[0]), hi16(e[0]), lo16(e[1])} * w;
                nn += Vec3{hi16(e[1]), lo16(e[2]), hi16(e[2])} * w;
            }
            nn = safeNormalize(nn);
            const Vec4 o = orthoTangent(t, t4.w, nn);
            t = {o.x, o.y, o.z};
        }
        const SkinInfluence& s = m.skin[v];
        if (flags & SkinDqs) {
            const DualQuat b = blendDualQuat(s, dq);
            p = dqTransform(b.real, b.dual, p);
            nn = qRotate(b.real, nn);
            t = qRotate(b.real, t);
        } else {
            Vec3 sp{0.f, 0.f, 0.f}, sn{0.f, 0.f, 0.f}, st{0.f, 0.f, 0.f};
            for (int k = 0; k < 4; ++k) {
                const std::size_t j = s.joint[static_cast<std::size_t>(k)];
                const float w = s.weightF(k);
                if (w == 0.f || j >= dq.size()) continue;
                sp += dqTransform(dq[j].real, dq[j].dual, p) * w;
                sn += qRotate(dq[j].real, nn) * w;
                st += qRotate(dq[j].real, t) * w;
            }
            p = sp;
            nn = sn;
            t = st;
        }
        nn = safeNormalize(nn);
        out.px[v] = p.x; out.py[v] = p.y; out.pz[v] = p.z;
        out.nx[v] = nn.x; out.ny[v] = nn.y; out.nz[v] = nn.z;
        out.tangent[v] = orthoTangent(t, t4.w, nn);
    }
}

void skinDqsCpu(const MeshStreams& m, const MorphedMesh& in, const std::vector<DualQuat>& dq, MorphedMesh& out) {
    emulateSkinVertexShader(m, in, nullptr, {}, dq, SkinDqs, out);
}

const char* skinVertexShaderGlsl() {
    return shader::embeddedSource("character/skin.vert");
}

} // namespace fuhglgraphics::character
