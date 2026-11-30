// Character pipeline, step 2: dual quaternion skinning + pose-space deformation. GLSL
// shaders (driver compute pass, skinning vertex shader) and their exact CPU models.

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
    return R"GLSL(#version 430 core
// PSD driver pass: weight of each corrective from the angle of its driving bone.
// bone = (child - joint) in the parent joint's frame, both rebuilt from the skin dual
// quaternions; w = smoothstep(dotStart, dotFull, dot(normalize(bone), poseDir)).
layout(local_size_x = 64) in;

struct DQ { vec4 real; vec4 dual; };
struct Driver { uvec4 idx; vec4 bindJoint; vec4 bindChild; vec4 poseDir; };

layout(std430, binding = 5) readonly buffer SkinDQ { DQ dq[]; };
layout(std430, binding = 9) readonly buffer Drivers { Driver drivers[]; };
layout(std430, binding = 8) writeonly buffer CorrectiveWeights { float cWeights[]; };

layout(location = 0) uniform uint uDriverCount;

vec3 qRotate(vec4 r, vec3 v) { return v + 2.0 * cross(r.xyz, cross(r.xyz, v) + r.w * v); }
vec3 dqTransform(DQ q, vec3 p) {
    return qRotate(q.real, p) + 2.0 * (q.real.w * q.dual.xyz - q.dual.w * q.real.xyz + cross(q.real.xyz, q.dual.xyz));
}

void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= uDriverCount) return;
    Driver d = drivers[i];
    if (d.idx.y == 0xFFFFFFFFu) { cWeights[d.idx.w] = 0.0; return; }
    vec3 pj = dqTransform(dq[d.idx.x], d.bindJoint.xyz);
    vec3 pc = dqTransform(dq[d.idx.y], d.bindChild.xyz);
    vec3 bone = pc - pj;
    if (d.idx.z != 0xFFFFFFFFu) {
        vec4 rp = dq[d.idx.z].real;
        bone = qRotate(vec4(-rp.xyz, rp.w), bone);
    }
    float bl = length(bone);
    vec3 dir = bl > 1e-10 ? bone / bl : vec3(0.0, 1.0, 0.0);
    cWeights[d.idx.w] = smoothstep(d.poseDir.w, d.bindJoint.w, dot(dir, d.poseDir.xyz));
}
)GLSL";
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
    return R"GLSL(#version 430 core
// Character skinning VS: pose-space correctives (rest space) + dual quaternion skinning
// (Kavan et al.: sign-aligned linear blend of unit dual quaternions, renormalized -> rigid
// per vertex, no candy-wrapper collapse) or linear blend skinning on far LODs.

struct Vtx { vec4 pos; vec4 nrm; vec4 tan; };
struct DQ { vec4 real; vec4 dual; };

layout(std430, binding = 4) readonly buffer MorphedVertex { Vtx verts[]; };
layout(std430, binding = 5) readonly buffer SkinDQ { DQ dq[]; };
layout(std430, binding = 6) readonly buffer CorrectiveRange { uvec2 cRange[]; };
layout(std430, binding = 7) readonly buffer CorrectiveEntries { uvec4 cEntries[]; };
layout(std430, binding = 8) readonly buffer CorrectiveWeights { float cWeights[]; };

layout(location = 0) in vec2 aUv;
layout(location = 1) in vec4 aColor;    // unorm8 x4
layout(location = 2) in uvec4 aJoints;  // uint16 x4 (glVertexAttribIPointer)
layout(location = 3) in vec4 aWeights;  // unorm16 x4
layout(location = 4) in uvec4 aMeta;    // region, material
layout(location = 5) in vec4 aWrinkle0; // unorm8 x4: wrinkle zone masks 0-3
layout(location = 6) in vec4 aWrinkle1; // unorm8 x4: wrinkle zone masks 4-7
layout(location = 7) in vec4 aSurface;  // unorm8 x4: cavity, AO, translucency, roughness offset

layout(location = 0) uniform mat4 uModel;
layout(location = 1) uniform mat4 uViewProj;
layout(location = 2) uniform uint uFlags;  // 1 = DQS (else LBS), 2 = PSD correctives

out vec3 vWorldPos;
out vec3 vNormal;
out vec4 vTangent;
out vec2 vUv;
out vec4 vColor;
flat out uvec2 vMeta;
out vec3 vBindPos;     // morphed + corrected bind-space position (triplanar detail, wrinkles, eyes)
out vec3 vBindNormal;
out vec4 vSkinRot;     // blended skin rotation (bind -> model), quaternion
out vec4 vWrinkle0;
out vec4 vWrinkle1;
out vec4 vSurface;

vec3 qRotate(vec4 r, vec3 v) { return v + 2.0 * cross(r.xyz, cross(r.xyz, v) + r.w * v); }
vec3 dqTransform(vec4 r, vec4 d, vec3 p) {
    return qRotate(r, p) + 2.0 * (r.w * d.xyz - d.w * r.xyz + cross(r.xyz, d.xyz));
}
vec3 orthoTangent(vec3 t, vec3 n) {
    vec3 o = t - n * dot(n, t);
    float l = length(o);
    if (l < 1e-6) {
        o = cross(n, abs(n.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0));
        l = length(o);
    }
    return o / l;
}
vec3 safeNormalize(vec3 v) {
    float l = length(v);
    return l > 1e-10 ? v / l : vec3(0.0, 1.0, 0.0);
}

void main() {
    Vtx v = verts[gl_VertexID];
    vec3 p = v.pos.xyz;
    vec3 n = v.nrm.xyz;
    vec3 t = v.tan.xyz;

    // 1. pose-space deformation: correctives in rest space, before skinning
    if ((uFlags & 2u) != 0u) {
        uvec2 r = cRange[gl_VertexID];
        for (uint k = r.x; k < r.x + r.y; ++k) {
            uvec4 e = cEntries[k];
            float w = cWeights[e.w];
            if (w == 0.0) continue;
            vec2 a = unpackHalf2x16(e.x);
            vec2 c = unpackHalf2x16(e.y);
            vec2 d = unpackHalf2x16(e.z);
            p += w * vec3(a, c.x);
            n += w * vec3(c.y, d);
        }
        n = safeNormalize(n);
        t = orthoTangent(t, n);
    }

    vBindPos = p;
    vBindNormal = n;

    // 2. skinning (the blended rotation is needed by both paths for vSkinRot)
    vec4 r0 = dq[aJoints.x].real;
    vec4 br = vec4(0.0), bd = vec4(0.0);
    for (int k = 0; k < 4; ++k) {
        float w = aWeights[k];
        if (w == 0.0) continue;
        DQ q = dq[aJoints[k]];
        if (dot(q.real, r0) < 0.0) w = -w;
        br += w * q.real;
        bd += w * q.dual;
    }
    float len = length(br);
    br /= len;
    bd /= len;
    vSkinRot = br;
    if ((uFlags & 1u) != 0u) {
        p = dqTransform(br, bd, p);
        n = qRotate(br, n);
        t = qRotate(br, t);
    } else {
        vec3 sp = vec3(0.0), sn = vec3(0.0), st = vec3(0.0);
        for (int k = 0; k < 4; ++k) {
            float w = aWeights[k];
            if (w == 0.0) continue;
            DQ q = dq[aJoints[k]];
            sp += w * dqTransform(q.real, q.dual, p);
            sn += w * qRotate(q.real, n);
            st += w * qRotate(q.real, t);
        }
        p = sp;
        n = sn;
        t = st;
    }
    n = safeNormalize(n);
    t = orthoTangent(t, n);

    vec4 world = uModel * vec4(p, 1.0);
    mat3 nm = transpose(inverse(mat3(uModel)));
    vWorldPos = world.xyz;
    vNormal = normalize(nm * n);
    vTangent = vec4(normalize(mat3(uModel) * t), v.tan.w < 0.0 ? -1.0 : 1.0);
    vUv = aUv;
    vColor = aColor;
    vMeta = aMeta.xy;
    vWrinkle0 = aWrinkle0;
    vWrinkle1 = aWrinkle1;
    vSurface = aSurface;
    gl_Position = uViewProj * world;
}
)GLSL";
}

} // namespace fuhglgraphics::character
